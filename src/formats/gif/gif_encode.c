/* GIF89a encoder.
 *
 * Still and animation frames use a global 256-entry color table:
 * - Gray8 inputs use the identity gray palette, so the round-trip is exact.
 * - RGB24 inputs use a fixed 3:3:2 color cube (256 colors) with bin centers.
 *
 * Pixel indices are compressed with the standard GIF variable-width LZW
 * variant (clear code 256, end code 257, 9..12 bit codes) and emitted in
 * length-prefixed sub-blocks. No transparency, interlace or local color
 * tables are written. qwimage_pixels_encode_gif_animation() emits full-canvas
 * GRAY8/RGB24 frames with per-frame delays and a NETSCAPE2.0 loop count.
 */

#include "quirewise/image/pixels.h"

#include "encode_prototypes.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define GIF_MAX_DIMENSION ((size_t)65535u)
#define GIF_OUTPUT_LIMIT ((size_t)64u * 1024u * 1024u)
#define GIF_DICT_SIZE 4096
#define GIF_HASH_SIZE 5003
#define GIF_CLEAR_CODE 256
#define GIF_END_CODE 257

typedef struct GifBuffer {
    uint8_t *data;
    size_t size;
    size_t capacity;
    int failed;
    int limited;
} GifBuffer;

typedef struct GifBits {
    GifBuffer *buffer;
    uint32_t accumulator;
    int bits;
} GifBits;

static int gif_reserve(GifBuffer *buffer, size_t additional)
{
    size_t needed;
    size_t capacity;
    uint8_t *grown;

    if (buffer->failed) return 0;
    if (buffer->size > GIF_OUTPUT_LIMIT ||
        additional > GIF_OUTPUT_LIMIT - buffer->size) {
        buffer->failed = 1;
        buffer->limited = 1;
        return 0;
    }
    needed = buffer->size + additional;
    if (needed <= buffer->capacity) return 1;
    capacity = buffer->capacity ? buffer->capacity : 16384u;
    while (capacity < needed) {
        if (capacity > GIF_OUTPUT_LIMIT / 2u) {
            capacity = GIF_OUTPUT_LIMIT;
            break;
        }
        capacity *= 2u;
    }
    if (capacity < needed) {
        buffer->failed = 1;
        buffer->limited = 1;
        return 0;
    }
    grown = (uint8_t *)realloc(buffer->data, capacity);
    if (!grown) {
        buffer->failed = 1;
        return 0;
    }
    buffer->data = grown;
    buffer->capacity = capacity;
    return 1;
}

static int gif_put_byte(GifBuffer *buffer, uint8_t value)
{
    if (!gif_reserve(buffer, 1u)) return 0;
    buffer->data[buffer->size++] = value;
    return 1;
}

static int gif_put_u16(GifBuffer *buffer, uint32_t value)
{
    return gif_put_byte(buffer, (uint8_t)(value & 0xffu)) &&
           gif_put_byte(buffer, (uint8_t)((value >> 8) & 0xffu));
}

static int gif_put_bits(GifBits *writer, uint32_t code, int count)
{
    writer->accumulator |= code << writer->bits;
    writer->bits += count;
    while (writer->bits >= 8) {
        if (!gif_put_byte(writer->buffer,
                          (uint8_t)(writer->accumulator & 0xffu)))
            return 0;
        writer->accumulator >>= 8;
        writer->bits -= 8;
    }
    return 1;
}

static int gif_flush_bits(GifBits *writer)
{
    if (writer->bits > 0) {
        if (!gif_put_byte(writer->buffer,
                          (uint8_t)(writer->accumulator & 0xffu)))
            return 0;
        writer->accumulator = 0u;
        writer->bits = 0;
    }
    return 1;
}

static unsigned gif_hash(uint32_t key)
{
    return (unsigned)((key * 2654435761u) % GIF_HASH_SIZE);
}

static void gif_palette(const QwImagePixels *image, uint8_t palette[768])
{
    unsigned index;

    if (image->format == QWIMAGE_PIXEL_GRAY8) {
        for (index = 0u; index < 256u; ++index) {
            palette[index * 3u] = (uint8_t)index;
            palette[index * 3u + 1u] = (uint8_t)index;
            palette[index * 3u + 2u] = (uint8_t)index;
        }
        return;
    }
    for (index = 0u; index < 256u; ++index) {
        unsigned red = (index >> 5) & 0x07u;
        unsigned green = (index >> 2) & 0x07u;
        unsigned blue = index & 0x03u;

        palette[index * 3u] = (uint8_t)(red * 32u + 16u);
        palette[index * 3u + 1u] = (uint8_t)(green * 32u + 16u);
        palette[index * 3u + 2u] = (uint8_t)(blue * 64u + 32u);
    }
}

static unsigned gif_index(const QwImagePixels *image, size_t pixel)
{
    size_t x = pixel % (size_t)image->width;
    size_t y = pixel / (size_t)image->width;
    if (image->format == QWIMAGE_PIXEL_GRAY8)
        return image->pixels[y * image->stride + x];
    {
        const uint8_t *source =
            image->pixels + y * image->stride + x * 3u;
        return ((unsigned)(source[0] >> 5) << 5) |
               ((unsigned)(source[1] >> 5) << 2) |
               (unsigned)(source[2] >> 6);
    }
}

static int gif_lzw_compress(const uint8_t *indices, size_t count,
                            GifBuffer *out)
{
    static uint32_t keys[GIF_HASH_SIZE];
    static uint16_t codes[GIF_HASH_SIZE];
    GifBits writer;
    unsigned next = 258u;
    int code_size = 9;
    size_t position;
    unsigned prefix;

    memset(&writer, 0, sizeof(writer));
    writer.buffer = out;
    memset(keys, 0, sizeof(keys));
    if (!gif_put_bits(&writer, GIF_CLEAR_CODE, 9)) return 0;
    if (!count) return gif_put_bits(&writer, GIF_END_CODE, 9);
    prefix = indices[0];
    for (position = 1u; position < count; ++position) {
        unsigned suffix = indices[position];
        uint32_t key = (prefix << 8) | suffix;
        unsigned slot = gif_hash(key);

        for (;;) {
            if (keys[slot] == 0u) break;
            if (keys[slot] == key + 1u) {
                prefix = codes[slot];
                break;
            }
            slot = (slot + 1u) % GIF_HASH_SIZE;
        }
        if (keys[slot] != 0u) continue; /* dictionary hit: prefix updated */
        if (!gif_put_bits(&writer, prefix, code_size)) return 0;
        if (next < GIF_DICT_SIZE) {
            keys[slot] = key + 1u;
            codes[slot] = (uint16_t)next;
            ++next;
            if (next == (1u << (unsigned)code_size) + 1u &&
                code_size < 12)
                ++code_size;
        } else {
            if (!gif_put_bits(&writer, GIF_CLEAR_CODE, code_size)) return 0;
            memset(keys, 0, sizeof(keys));
            next = 258u;
            code_size = 9;
        }
        prefix = suffix;
    }
    if (!gif_put_bits(&writer, prefix, code_size)) return 0;
    if (!gif_put_bits(&writer, GIF_END_CODE, code_size)) return 0;
    return gif_flush_bits(&writer);
}

int qwimage_gif_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    uint8_t palette[768];
    uint8_t *indices;
    GifBuffer output;
    GifBuffer compressed;
    size_t pixel_count;
    size_t pixel;
    size_t offset;

    if (!image || !image->pixels || !image->width || !image->height ||
        (image->format != QWIMAGE_PIXEL_GRAY8 &&
         image->format != QWIMAGE_PIXEL_RGB24) ||
        !out_data || !out_size)
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    if (image->width > GIF_MAX_DIMENSION || image->height > GIF_MAX_DIMENSION)
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    if (image->width > SIZE_MAX / image->height)
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    pixel_count = (size_t)image->width * image->height;
    indices = (uint8_t *)malloc(pixel_count ? pixel_count : 1u);
    if (!indices) return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    for (pixel = 0u; pixel < pixel_count; ++pixel)
        indices[pixel] = (uint8_t)gif_index(image, pixel);
    gif_palette(image, palette);
    memset(&output, 0, sizeof(output));
    memset(&compressed, 0, sizeof(compressed));
    /* Header + logical screen descriptor + global color table. */
    if (!gif_put_byte(&output, 'G') || !gif_put_byte(&output, 'I') ||
        !gif_put_byte(&output, 'F') || !gif_put_byte(&output, '8') ||
        !gif_put_byte(&output, '9') || !gif_put_byte(&output, 'a') ||
        !gif_put_u16(&output, (uint32_t)image->width) ||
        !gif_put_u16(&output, (uint32_t)image->height) ||
        !gif_put_byte(&output, 0xf7u) /* GCT 256, 8-bit color */ ||
        !gif_put_byte(&output, 0u) || !gif_put_byte(&output, 0u))
        goto out_of_memory;
    if (!gif_reserve(&output, sizeof(palette))) goto out_of_memory;
    memcpy(output.data + output.size, palette, sizeof(palette));
    output.size += sizeof(palette);
    /* Image descriptor covering the whole canvas, no local table. */
    if (!gif_put_byte(&output, 0x2cu) || !gif_put_u16(&output, 0u) ||
        !gif_put_u16(&output, 0u) ||
        !gif_put_u16(&output, (uint32_t)image->width) ||
        !gif_put_u16(&output, (uint32_t)image->height) ||
        !gif_put_byte(&output, 0u))
        goto out_of_memory;
    if (!gif_put_byte(&output, 8u)) /* LZW minimum code size */
        goto out_of_memory;
    if (!gif_lzw_compress(indices, pixel_count, &compressed))
        goto out_of_memory;
    for (offset = 0u; offset < compressed.size; offset += 255u) {
        size_t block = compressed.size - offset;

        if (block > 255u) block = 255u;
        if (!gif_put_byte(&output, (uint8_t)block) ||
            !gif_reserve(&output, block))
            goto out_of_memory;
        memcpy(output.data + output.size, compressed.data + offset, block);
        output.size += block;
    }
    if (!gif_put_byte(&output, 0u) || !gif_put_byte(&output, 0x3bu))
        goto out_of_memory;
    free(indices);
    free(compressed.data);
    *out_data = output.data;
    *out_size = output.size;
    return (int)QW_STATUS_OK;

out_of_memory:
    free(indices);
    free(output.data);
    free(compressed.data);
    return (int)(output.limited || compressed.limited
                     ? QW_STATUS_ERR_RESOURCE_LIMIT
                     : QW_STATUS_ERR_OUT_OF_MEMORY);
}

static QwStatus gif_animation_frame_ok(const QwImagePixels *frame,
                                       uint32_t width, uint32_t height,
                                       QwImagePixelFormat format,
                                       size_t *out_pixel_count)
{
    size_t channels;
    size_t row_bytes;
    if (frame == NULL || frame->pixels == NULL || frame->width != width ||
        frame->height != height || frame->format != format)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    channels = format == QWIMAGE_PIXEL_GRAY8 ? 1u : 3u;
    if ((size_t)width > SIZE_MAX / channels)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    row_bytes = (size_t)width * channels;
    if (frame->stride < row_bytes ||
        frame->stride > SIZE_MAX / (size_t)height)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (frame->size != frame->stride * (size_t)height)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out_pixel_count != NULL)
        *out_pixel_count = (size_t)width * (size_t)height;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels_encode_gif_animation(
    const QwImagePixels *const *frames, const uint32_t *delay_ms,
    size_t frame_count, uint32_t loop_count, uint8_t **out_data,
    size_t *out_size)
{
    uint8_t palette[768];
    uint8_t *indices = NULL;
    GifBuffer output;
    GifBuffer compressed;
    size_t pixel_count = 0u;
    size_t frame_index;
    size_t pixel;
    size_t offset;
    QwStatus status;

    if (out_data == NULL || out_size == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    if (frames == NULL || delay_ms == NULL || frame_count == 0u ||
        frame_count > 65535u || loop_count > 65535u)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (frames[0] == NULL ||
        (frames[0]->format != QWIMAGE_PIXEL_GRAY8 &&
         frames[0]->format != QWIMAGE_PIXEL_RGB24) ||
        frames[0]->width == 0u || frames[0]->height == 0u)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (frames[0]->width > GIF_MAX_DIMENSION ||
        frames[0]->height > GIF_MAX_DIMENSION)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    for (frame_index = 0u; frame_index < frame_count; frame_index++) {
        status = gif_animation_frame_ok(
            frames[frame_index], frames[0]->width, frames[0]->height,
            frames[0]->format, &pixel_count);
        if (status != QW_STATUS_OK) return status;
    }
    if (pixel_count == 0u || pixel_count > GIF_OUTPUT_LIMIT)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    indices = (uint8_t *)malloc(pixel_count);
    if (indices == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    gif_palette(frames[0], palette);
    memset(&output, 0, sizeof(output));
    memset(&compressed, 0, sizeof(compressed));
    /* Header + logical screen descriptor + global color table. */
    if (!gif_put_byte(&output, 'G') || !gif_put_byte(&output, 'I') ||
        !gif_put_byte(&output, 'F') || !gif_put_byte(&output, '8') ||
        !gif_put_byte(&output, '9') || !gif_put_byte(&output, 'a') ||
        !gif_put_u16(&output, (uint32_t)frames[0]->width) ||
        !gif_put_u16(&output, (uint32_t)frames[0]->height) ||
        !gif_put_byte(&output, 0xf7u) /* GCT 256, 8-bit color */ ||
        !gif_put_byte(&output, 0u) || !gif_put_byte(&output, 0u))
        goto out_of_memory;
    if (!gif_reserve(&output, sizeof(palette))) goto out_of_memory;
    memcpy(output.data + output.size, palette, sizeof(palette));
    output.size += sizeof(palette);
    /* NETSCAPE2.0 loop count extension (0 = infinite). */
    if (!gif_put_byte(&output, 0x21u) ||
        !gif_put_byte(&output, 0xffu) || !gif_put_byte(&output, 0x0bu) ||
        !gif_put_byte(&output, 'N') || !gif_put_byte(&output, 'E') ||
        !gif_put_byte(&output, 'T') || !gif_put_byte(&output, 'S') ||
        !gif_put_byte(&output, 'C') || !gif_put_byte(&output, 'A') ||
        !gif_put_byte(&output, 'P') || !gif_put_byte(&output, 'E') ||
        !gif_put_byte(&output, '2') || !gif_put_byte(&output, '.') ||
        !gif_put_byte(&output, '0') || !gif_put_byte(&output, 3u) ||
        !gif_put_byte(&output, 1u) ||
        !gif_put_u16(&output, loop_count) ||
        !gif_put_byte(&output, 0u))
        goto out_of_memory;
    for (frame_index = 0u; frame_index < frame_count; frame_index++) {
        uint32_t delay_cs = delay_ms[frame_index] / 10u +
                            ((delay_ms[frame_index] % 10u) >= 5u ? 1u : 0u);
        const QwImagePixels *frame = frames[frame_index];
        if (delay_cs > 65535u) delay_cs = 65535u;
        for (pixel = 0u; pixel < pixel_count; pixel++)
            indices[pixel] = (uint8_t)gif_index(frame, pixel);
        /* Graphic Control Extension: disposal 1 (do not dispose), no
         * transparency, delay in centiseconds. */
        if (!gif_put_byte(&output, 0x21u) ||
            !gif_put_byte(&output, 0xf9u) || !gif_put_byte(&output, 4u) ||
            !gif_put_byte(&output, 0x04u) ||
            !gif_put_u16(&output, delay_cs) ||
            !gif_put_byte(&output, 0u) || !gif_put_byte(&output, 0u))
            goto out_of_memory;
        /* Image descriptor covering the whole canvas. */
        if (!gif_put_byte(&output, 0x2cu) ||
            !gif_put_u16(&output, 0u) || !gif_put_u16(&output, 0u) ||
            !gif_put_u16(&output, (uint32_t)frame->width) ||
            !gif_put_u16(&output, (uint32_t)frame->height) ||
            !gif_put_byte(&output, 0u) || !gif_put_byte(&output, 8u))
            goto out_of_memory;
        compressed.size = 0u;
        if (!gif_lzw_compress(indices, pixel_count, &compressed))
            goto out_of_memory;
        for (offset = 0u; offset < compressed.size; offset += 255u) {
            size_t block = compressed.size - offset;
            if (block > 255u) block = 255u;
            if (!gif_put_byte(&output, (uint8_t)block) ||
                !gif_reserve(&output, block))
                goto out_of_memory;
            memcpy(output.data + output.size, compressed.data + offset,
                   block);
            output.size += block;
        }
        if (!gif_put_byte(&output, 0u)) goto out_of_memory;
    }
    if (!gif_put_byte(&output, 0x3bu)) goto out_of_memory;
    free(indices);
    free(compressed.data);
    *out_data = output.data;
    *out_size = output.size;
    return QW_STATUS_OK;

out_of_memory:
    free(indices);
    free(output.data);
    free(compressed.data);
    return output.limited || compressed.limited
               ? QW_STATUS_ERR_RESOURCE_LIMIT
               : QW_STATUS_ERR_OUT_OF_MEMORY;
}
