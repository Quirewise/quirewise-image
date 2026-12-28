#include "image_internal.h"

#include "../../core/byte_utils.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    GIF_HEADER_SIZE = 13,
    GIF_IMAGE_SEPARATOR = 0x2c,
    GIF_EXTENSION_INTRODUCER = 0x21,
    GIF_TRAILER = 0x3b,
    GIF_EXT_GRAPHIC_CONTROL = 0xf9,
    GIF_EXT_COMMENT = 0xfe,
    GIF_EXT_APPLICATION = 0xff,
    GIF_EXT_PLAIN_TEXT = 0x01
};

typedef struct QwGifSubblocks {
    const uint8_t *bytes;
    size_t size;
    size_t position;
    size_t block_remaining;
    uint32_t bit_buffer;
    unsigned bit_count;
    int ended;
} QwGifSubblocks;

static int gif_signature(const uint8_t *bytes, size_t size)
{
    return bytes && size >= 6u &&
           (memcmp(bytes, "GIF87a", 6u) == 0 ||
            memcmp(bytes, "GIF89a", 6u) == 0);
}

static int gif_skip_subblocks(const uint8_t *bytes,
                              size_t size,
                              size_t *position)
{
    for (;;) {
        size_t block_size;
        if (*position >= size) return QW_STATUS_ERR_FORMAT;
        block_size = bytes[(*position)++];
        if (!block_size) return QW_STATUS_OK;
        if (block_size > size - *position) return QW_STATUS_ERR_FORMAT;
        *position += block_size;
    }
}

static int gif_read_extension(const uint8_t *bytes,
                              size_t size,
                              size_t *position,
                              int *control_seen,
                              int *transparent,
                              uint8_t *transparent_index,
                              uint8_t *disposal,
                              uint16_t *delay_centiseconds,
                              uint16_t *loop_count,
                              int *has_loop)
{
    uint8_t label;

    if (*position >= size) return QW_STATUS_ERR_FORMAT;
    label = bytes[(*position)++];
    if (label == GIF_EXT_GRAPHIC_CONTROL) {
        uint8_t block_size;
        uint8_t packed;
        if (*control_seen || *position >= size) return QW_STATUS_ERR_FORMAT;
        block_size = bytes[(*position)++];
        if (block_size != 4u || size - *position < 5u) {
            return QW_STATUS_ERR_FORMAT;
        }
        packed = bytes[*position];
        if ((packed & 0xe0u) != 0u) return QW_STATUS_ERR_FORMAT;
        *transparent = (packed & 0x01u) != 0u;
        if (disposal != NULL) {
            *disposal = (uint8_t)((packed >> 2) & 0x07u);
        }
        if (delay_centiseconds != NULL) {
            *delay_centiseconds =
                (uint16_t)((uint16_t)bytes[*position + 1u] |
                           ((uint16_t)bytes[*position + 2u] << 8));
        }
        *transparent_index = bytes[*position + 3u];
        *position += 4u;
        if (bytes[(*position)++] != 0u) return QW_STATUS_ERR_FORMAT;
        *control_seen = 1;
        return QW_STATUS_OK;
    }
    if (label == GIF_EXT_PLAIN_TEXT) return QW_STATUS_ERR_UNSUPPORTED;
    if (label == GIF_EXT_APPLICATION) {
        uint8_t block_size;
        if (*position >= size) return QW_STATUS_ERR_FORMAT;
        block_size = bytes[(*position)++];
        if (block_size != 11u || block_size > size - *position) {
            return QW_STATUS_ERR_FORMAT;
        }
        {
            int is_loop_identifier =
                memcmp(bytes + *position, "NETSCAPE2.0", 11u) == 0 ||
                memcmp(bytes + *position, "ANIMEXTS1.0", 11u) == 0;
            *position += block_size;
            if (is_loop_identifier) {
                while (*position < size) {
                    uint8_t sub_size = bytes[(*position)++];
                    if (sub_size == 0u) return QW_STATUS_OK;
                    if (sub_size > size - *position) {
                        return QW_STATUS_ERR_FORMAT;
                    }
                    if (sub_size >= 3u && bytes[*position] == 1u) {
                        if (loop_count != NULL) {
                            *loop_count =
                                (uint16_t)((uint16_t)bytes[*position + 1u] |
                                           ((uint16_t)bytes[*position + 2u]
                                            << 8));
                        }
                        if (has_loop != NULL) *has_loop = 1;
                    }
                    *position += sub_size;
                }
                return QW_STATUS_ERR_FORMAT;
            }
        }
    } else if (label != GIF_EXT_COMMENT) {
        /* Unknown extension labels still use the common data sub-block form. */
    }
    return gif_skip_subblocks(bytes, size, position);
}

static int gif_subblock_read_byte(QwGifSubblocks *reader, uint8_t *out_byte)
{
    if (!reader || !out_byte) return -1;
    while (!reader->block_remaining) {
        size_t block_size;
        if (reader->ended) return 0;
        if (reader->position >= reader->size) return -1;
        block_size = reader->bytes[reader->position++];
        if (!block_size) {
            reader->ended = 1;
            return 0;
        }
        if (block_size > reader->size - reader->position) return -1;
        reader->block_remaining = block_size;
    }
    if (reader->position >= reader->size) return -1;
    *out_byte = reader->bytes[reader->position++];
    --reader->block_remaining;
    return 1;
}

static int gif_subblock_read_code(QwGifSubblocks *reader,
                                  unsigned code_size,
                                  uint16_t *out_code)
{
    while (reader->bit_count < code_size) {
        uint8_t value;
        int rc = gif_subblock_read_byte(reader, &value);
        if (rc != 1) return 0;
        reader->bit_buffer |= (uint32_t)value << reader->bit_count;
        reader->bit_count += 8u;
    }
    *out_code = (uint16_t)(reader->bit_buffer &
                           ((1u << code_size) - 1u));
    reader->bit_buffer >>= code_size;
    reader->bit_count -= code_size;
    return 1;
}

static int gif_subblock_finish(QwGifSubblocks *reader)
{
    while (!reader->ended) {
        size_t block_size;
        if (reader->block_remaining) {
            if (reader->block_remaining > reader->size - reader->position) {
                return QW_STATUS_ERR_FORMAT;
            }
            reader->position += reader->block_remaining;
            reader->block_remaining = 0u;
            continue;
        }
        if (reader->position >= reader->size) return QW_STATUS_ERR_FORMAT;
        block_size = reader->bytes[reader->position++];
        if (!block_size) {
            reader->ended = 1;
            break;
        }
        if (block_size > reader->size - reader->position) {
            return QW_STATUS_ERR_FORMAT;
        }
        reader->position += block_size;
    }
    return QW_STATUS_OK;
}

static int gif_emit_index(uint8_t value,
                          uint8_t *indices,
                          size_t capacity,
                          size_t *written)
{
    if (*written >= capacity) return QW_STATUS_ERR_FORMAT;
    indices[(*written)++] = value;
    return QW_STATUS_OK;
}

static int gif_lzw_decode(QwGifSubblocks *reader,
                          uint8_t minimum_code_size,
                          uint8_t *indices,
                          size_t expected_count)
{
    uint16_t prefix[4096];
    uint8_t suffix[4096];
    uint8_t stack[4096];
    unsigned clear_code;
    unsigned end_code;
    unsigned next_code;
    unsigned code_size;
    int old_code = -1;
    uint8_t first_char = 0u;
    size_t written = 0u;
    size_t next_poll = 16384u;
    int saw_end = 0;

    if (minimum_code_size < 2u || minimum_code_size > 8u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    clear_code = 1u << minimum_code_size;
    end_code = clear_code + 1u;
    next_code = clear_code + 2u;
    code_size = (unsigned)minimum_code_size + 1u;

    for (;;) {
        uint16_t code;
        unsigned input_code;
        size_t stack_size = 0u;
        int rc;

        if (written >= next_poll) {
            if (qwimage_decode_cancel_poll()) {
                return QW_STATUS_ERR_CANCELLED;
            }
            next_poll += 16384u;
        }
        if (!gif_subblock_read_code(reader, code_size, &code)) {
            return QW_STATUS_ERR_FORMAT;
        }
        input_code = code;
        if (input_code == clear_code) {
            next_code = clear_code + 2u;
            code_size = (unsigned)minimum_code_size + 1u;
            old_code = -1;
            continue;
        }
        if (input_code == end_code) {
            saw_end = 1;
            break;
        }
        if (old_code < 0) {
            if (input_code >= clear_code) return QW_STATUS_ERR_FORMAT;
            first_char = (uint8_t)input_code;
            rc = gif_emit_index(first_char, indices, expected_count, &written);
            if (rc != QW_STATUS_OK) return rc;
            old_code = (int)input_code;
            continue;
        }

        if (input_code >= 4096u || input_code > next_code) {
            return QW_STATUS_ERR_FORMAT;
        }
        if (input_code == next_code) {
            stack[stack_size++] = first_char;
            input_code = (unsigned)old_code;
        }
        while (input_code >= clear_code) {
            if (input_code >= next_code || stack_size >= sizeof(stack)) {
                return QW_STATUS_ERR_FORMAT;
            }
            stack[stack_size++] = suffix[input_code];
            input_code = prefix[input_code];
        }
        if (input_code >= clear_code || stack_size >= sizeof(stack)) {
            return QW_STATUS_ERR_FORMAT;
        }
        first_char = (uint8_t)input_code;
        stack[stack_size++] = first_char;
        while (stack_size) {
            rc = gif_emit_index(stack[--stack_size], indices,
                                expected_count, &written);
            if (rc != QW_STATUS_OK) return rc;
        }

        if (next_code < 4096u) {
            prefix[next_code] = (uint16_t)old_code;
            suffix[next_code] = first_char;
            ++next_code;
            if (next_code == (1u << code_size) && code_size < 12u) {
                ++code_size;
            }
        }
        old_code = (int)code;
    }

    if (!saw_end || written != expected_count) return QW_STATUS_ERR_FORMAT;
    return gif_subblock_finish(reader);
}

static int gif_make_row_order(uint16_t height,
                              int interlaced,
                              uint16_t *row_order)
{
    size_t count = 0u;
    if (!row_order) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (!interlaced) {
        for (uint16_t y = 0u; y < height; ++y) row_order[count++] = y;
        return QW_STATUS_OK;
    }
    for (uint16_t y = 0u; y < height; y = (uint16_t)(y + 8u)) {
        row_order[count++] = y;
    }
    for (uint16_t y = 4u; y < height; y = (uint16_t)(y + 8u)) {
        row_order[count++] = y;
    }
    for (uint16_t y = 2u; y < height; y = (uint16_t)(y + 4u)) {
        row_order[count++] = y;
    }
    for (uint16_t y = 1u; y < height; y = (uint16_t)(y + 2u)) {
        row_order[count++] = y;
    }
    return count == height ? QW_STATUS_OK : QW_STATUS_ERR_FORMAT;
}

/* The working canvas is RGBA8 with the straight-alpha convention of the
 * reference decoder: the logical-screen background colour is the RGB under
 * alpha 0, a transparent palette index leaves the canvas untouched, and a
 * painted index sets alpha 255.  At the requested frame the result is the
 * canvas as RGBA32 when any pixel is non-opaque, else RGB24 (the historical
 * output for fully opaque GIFs). */
static void gif_fill_canvas(uint8_t *pixels, size_t pixel_count,
                            const uint8_t color[3])
{
    for (size_t i = 0u; i < pixel_count; ++i) {
        pixels[i * 4u] = color[0];
        pixels[i * 4u + 1u] = color[1];
        pixels[i * 4u + 2u] = color[2];
        pixels[i * 4u + 3u] = 0u;
    }
}

static void gif_clear_rectangle(uint8_t *pixels, uint32_t screen_width,
                                uint32_t left, uint32_t top, uint32_t width,
                                uint32_t height, const uint8_t color[3],
                                uint8_t alpha) {
    uint32_t y;
    for (y = 0u; y < height; y++) {
        size_t offset = ((size_t)(top + y) * screen_width + left) * 4u;
        size_t x;
        for (x = 0u; x < width; x++) {
            uint8_t *p = pixels + offset + (size_t)x * 4u;
            p[0] = color[0];
            p[1] = color[1];
            p[2] = color[2];
            p[3] = alpha;
        }
    }
}

static int gif_decode_image_into(const uint8_t *bytes,
                                 size_t size,
                                 size_t *position,
                                 const uint8_t *global_palette,
                                 size_t global_palette_entries,
                                 int control_seen,
                                 int transparent,
                                 uint8_t transparent_index,
                                 uint32_t screen_width,
                                 uint32_t screen_height,
                                 uint8_t *canvas,
                                 uint32_t *out_left,
                                 uint32_t *out_top,
                                 uint32_t *out_width,
                                 uint32_t *out_height,
                                 uint8_t *out_disposal_color)
{
    uint16_t left;
    uint16_t top;
    uint16_t frame_width;
    uint16_t frame_height;
    uint8_t descriptor;
    const uint8_t *palette = global_palette;
    size_t palette_entries = global_palette_entries;
    uint8_t *local_palette = NULL;
    uint8_t *indices = NULL;
    uint16_t *row_order = NULL;
    size_t frame_pixel_count;
    int interlaced;
    int rc = QW_STATUS_ERR_FORMAT;

    if (size - *position < 9u) return QW_STATUS_ERR_FORMAT;
    left = qwimage_read_u16_le(bytes + *position);
    top = qwimage_read_u16_le(bytes + *position + 2u);
    frame_width = qwimage_read_u16_le(bytes + *position + 4u);
    frame_height = qwimage_read_u16_le(bytes + *position + 6u);
    descriptor = bytes[*position + 8u];
    *position += 9u;
    if (!frame_width || !frame_height ||
        (uint32_t)left + frame_width > screen_width ||
        (uint32_t)top + frame_height > screen_height) {
        return QW_STATUS_ERR_FORMAT;
    }
    if ((descriptor & 0x18u) != 0u) return QW_STATUS_ERR_UNSUPPORTED;
    interlaced = (descriptor & 0x40u) != 0u;
    if (descriptor & 0x80u) {
        unsigned table_bits = (unsigned)(descriptor & 0x07u) + 1u;
        palette_entries = (size_t)1u << table_bits;
        if (palette_entries > (size - *position) / 3u) {
            return QW_STATUS_ERR_FORMAT;
        }
        local_palette = (uint8_t *)malloc(palette_entries * 3u);
        if (!local_palette) return QW_STATUS_ERR_OUT_OF_MEMORY;
        memcpy(local_palette, bytes + *position, palette_entries * 3u);
        palette = local_palette;
        *position += palette_entries * 3u;
    }
    if (!palette || !palette_entries) {
        rc = QW_STATUS_ERR_FORMAT;
        goto cleanup;
    }
    if (transparent && transparent_index >= palette_entries) {
        rc = QW_STATUS_ERR_FORMAT;
        goto cleanup;
    }
    if (*position >= size) {
        rc = QW_STATUS_ERR_FORMAT;
        goto cleanup;
    }

    {
        uint8_t minimum_code_size = bytes[(*position)++];
        QwGifSubblocks reader;
        if (!qwimage_checked_size_mul((size_t)frame_width, (size_t)frame_height,
                                 &frame_pixel_count)) {
            rc = QW_STATUS_ERR_FORMAT;
            goto cleanup;
        }
        indices = (uint8_t *)malloc(frame_pixel_count ? frame_pixel_count : 1u);
        row_order = (uint16_t *)malloc((size_t)frame_height * sizeof(*row_order));
        if (!indices || !row_order) {
            rc = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto cleanup;
        }
        rc = gif_make_row_order(frame_height, interlaced, row_order);
        if (rc != QW_STATUS_OK) goto cleanup;
        memset(&reader, 0, sizeof(reader));
        reader.bytes = bytes;
        reader.size = size;
        reader.position = *position;
        rc = gif_lzw_decode(&reader, minimum_code_size, indices,
                            frame_pixel_count);
        if (rc != QW_STATUS_OK) goto cleanup;
        *position = reader.position;

        for (size_t i = 0u; i < frame_pixel_count; ++i) {
            uint8_t index = indices[i];
            uint32_t x = (uint32_t)(i % frame_width);
            uint32_t y = row_order[i / frame_width];
            uint8_t *destination;
            if ((i & 0x3fffu) == 0u && qwimage_decode_cancel_poll()) {
                rc = QW_STATUS_ERR_CANCELLED;
                goto cleanup;
            }
            if (index >= palette_entries) {
                rc = QW_STATUS_ERR_FORMAT;
                goto cleanup;
            }
            if (transparent && index == transparent_index) continue;
            destination = canvas +
                ((size_t)(top + y) * screen_width + left + x) * 4u;
            memcpy(destination, palette + (size_t)index * 3u, 3u);
            destination[3] = 255u;
        }
    }

    if (out_left != NULL) *out_left = left;
    if (out_top != NULL) *out_top = top;
    if (out_width != NULL) *out_width = frame_width;
    if (out_height != NULL) *out_height = frame_height;
    if (out_disposal_color != NULL) {
        if (transparent && transparent_index < palette_entries)
            memcpy(out_disposal_color,
                   palette + (size_t)transparent_index * 3u, 3u);
        else
            memset(out_disposal_color, 0, 3u);
    }
    rc = QW_STATUS_OK;

cleanup:
    free(local_palette);
    free(indices);
    free(row_order);
    (void)control_seen;
    return rc;
}

int qwimage_gif_probe(const void *data, size_t size)
{
    return gif_signature((const uint8_t *)data, size);
}

static int gif_skip_image_block(const uint8_t *bytes, size_t size,
                                size_t *position)
{
    uint8_t packed;
    size_t entries;
    if (*position + 9u > size) return 0;
    packed = bytes[*position + 8u];
    *position += 9u;
    if (packed & 0x80u) {
        entries = (size_t)1u << ((unsigned)(packed & 0x07u) + 1u);
        if (entries > (size - *position) / 3u) return 0;
        *position += entries * 3u;
    }
    if (*position + 1u > size) return 0;
    *position += 1u; /* LZW minimum code size */
    while (*position < size) {
        uint8_t length = bytes[(*position)++];
        if (length == 0u) return 1;
        if ((size_t)length > size - *position) return 0;
        *position += length;
    }
    return 0;
}

int qwimage_gif_decode_frame(const void *data, size_t size,
                             size_t frame_index, QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    const uint8_t *global_palette = NULL;
    size_t global_palette_entries = 0u;
    size_t position = GIF_HEADER_SIZE;
    uint32_t screen_width;
    uint32_t screen_height;
    uint8_t screen_packed;
    uint8_t background_index;
    int control_seen = 0;
    int transparent = 0;
    uint8_t transparent_index = 0u;
    uint8_t disposal = 0u;
    uint8_t background[3] = {255u, 255u, 255u};
    uint8_t *canvas = NULL;
    uint8_t *previous = NULL;
    size_t screen_pixel_count = 0u;
    size_t output_size = 0u;
    size_t frame = 0u;
    int rc;

    if (!data || !size || !out_page) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    if (!gif_signature(bytes, size) || size < GIF_HEADER_SIZE) {
        return QW_STATUS_ERR_FORMAT;
    }
    screen_width = qwimage_read_u16_le(bytes + 6u);
    screen_height = qwimage_read_u16_le(bytes + 8u);
    screen_packed = bytes[10];
    background_index = bytes[11];
    if (!qwimage_dimensions_within_limits(screen_width, screen_height)) {
        return screen_width && screen_height
            ? QW_STATUS_ERR_RESOURCE_LIMIT : QW_STATUS_ERR_FORMAT;
    }
    if (screen_packed & 0x80u) {
        global_palette_entries = (size_t)1u <<
            ((unsigned)(screen_packed & 0x07u) + 1u);
        if (global_palette_entries > (size - position) / 3u) {
            return QW_STATUS_ERR_FORMAT;
        }
        global_palette = bytes + position;
        position += global_palette_entries * 3u;
        if (background_index >= global_palette_entries) {
            return QW_STATUS_ERR_FORMAT;
        }
        memcpy(background, global_palette + (size_t)background_index * 3u,
               3u);
    }

    if (!qwimage_checked_size_mul(screen_width, screen_height,
                                  &screen_pixel_count) ||
        !qwimage_checked_size_mul(screen_pixel_count, 4u, &output_size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    canvas = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (canvas == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    gif_fill_canvas(canvas, screen_pixel_count, background);

    while (position < size) {
        uint8_t marker = bytes[position++];
        if (qwimage_decode_cancel_poll()) {
            rc = QW_STATUS_ERR_CANCELLED;
            goto cleanup;
        }
        if (marker == GIF_IMAGE_SEPARATOR) {
            uint32_t left = 0u, top = 0u, width = 0u, height = 0u;
            uint8_t disposal_color[3] = {0u, 0u, 0u};
            int is_target = frame == frame_index;
            if (!is_target && disposal == 3u) {
                previous = (uint8_t *)malloc(output_size ? output_size : 1u);
                if (previous == NULL) {
                    rc = QW_STATUS_ERR_OUT_OF_MEMORY;
                    goto cleanup;
                }
                memcpy(previous, canvas, output_size);
            }
            rc = gif_decode_image_into(
                bytes, size, &position, global_palette,
                global_palette_entries, control_seen, transparent,
                transparent_index, screen_width, screen_height, canvas,
                &left, &top, &width, &height, disposal_color);
            if (rc != QW_STATUS_OK) goto cleanup;
            qwimage_decode_accounting_composed();
            if (is_target) {
                size_t pixel_index;
                int any_alpha = 0;
                for (pixel_index = 0u; pixel_index < screen_pixel_count;
                     ++pixel_index) {
                    if (canvas[pixel_index * 4u + 3u] != 255u) {
                        any_alpha = 1;
                        break;
                    }
                }
                if (any_alpha) {
                    out_page->data = canvas;
                    out_page->size = output_size;
                    out_page->kind = QW_PAGE_IMAGE_RGBA32;
                    canvas = NULL;
                } else {
                    size_t rgb_size = 0u;
                    uint8_t *rgb;
                    if (!qwimage_checked_size_mul(screen_pixel_count, 3u,
                                                  &rgb_size)) {
                        rc = QW_STATUS_ERR_FORMAT;
                        goto cleanup;
                    }
                    rgb = (uint8_t *)malloc(rgb_size ? rgb_size : 1u);
                    if (rgb == NULL) {
                        rc = QW_STATUS_ERR_OUT_OF_MEMORY;
                        goto cleanup;
                    }
                    for (pixel_index = 0u; pixel_index < screen_pixel_count;
                         ++pixel_index) {
                        rgb[pixel_index * 3u] = canvas[pixel_index * 4u];
                        rgb[pixel_index * 3u + 1u] = canvas[pixel_index * 4u + 1u];
                        rgb[pixel_index * 3u + 2u] = canvas[pixel_index * 4u + 2u];
                    }
                    free(canvas);
                    canvas = NULL;
                    out_page->data = rgb;
                    out_page->size = rgb_size;
                    out_page->kind = QW_PAGE_IMAGE_RGB24;
                }
                out_page->width = screen_width;
                out_page->height = screen_height;
                rc = QW_STATUS_OK;
                goto cleanup;
            }
            if (disposal == 2u) {
                if (transparent)
                    gif_clear_rectangle(canvas, screen_width, left, top, width,
                                        height, disposal_color, 0u);
                else
                    gif_clear_rectangle(canvas, screen_width, left, top, width,
                                        height, background, 255u);
            } else if (disposal == 3u && previous != NULL) {
                memcpy(canvas, previous, output_size);
            }
            free(previous);
            previous = NULL;
            frame++;
            control_seen = 0;
            transparent = 0;
            transparent_index = 0u;
            disposal = 0u;
            continue;
        }
        if (marker == GIF_EXTENSION_INTRODUCER) {
            rc = gif_read_extension(bytes, size, &position, &control_seen,
                                    &transparent, &transparent_index,
                                    &disposal, NULL, NULL, NULL);
            if (rc != QW_STATUS_OK) goto cleanup;
            continue;
        }
        rc = QW_STATUS_ERR_FORMAT;
        goto cleanup;
    }
    rc = QW_STATUS_ERR_FORMAT;
cleanup:
    free(previous);
    free(canvas);
    return rc;
}

int qwimage_gif_timing(const uint8_t *data, size_t size, size_t frame_index,
                       uint32_t *out_delay_ms, uint32_t *out_loop_count,
                       int *out_has_loop)
{
    size_t position = GIF_HEADER_SIZE;
    uint32_t screen_width;
    uint32_t screen_height;
    uint8_t screen_packed;
    size_t frame = 0u;
    int control_seen = 0;
    int transparent = 0;
    uint8_t transparent_index = 0u;
    uint8_t disposal = 0u;
    uint16_t delay_centiseconds = 0u;
    uint16_t loop_count = 0u;
    int has_loop = 0;
    if (!data || !size || !out_delay_ms || !out_loop_count || !out_has_loop) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_delay_ms = 0u;
    *out_loop_count = 0u;
    *out_has_loop = 0;
    if (!gif_signature(data, size) || size < GIF_HEADER_SIZE) {
        return QW_STATUS_ERR_FORMAT;
    }
    screen_width = qwimage_read_u16_le(data + 6u);
    screen_height = qwimage_read_u16_le(data + 8u);
    screen_packed = data[10u];
    if (!screen_width || !screen_height) return QW_STATUS_ERR_FORMAT;
    if (screen_packed & 0x80u) {
        size_t entries = (size_t)1u << ((unsigned)(screen_packed & 0x07u) + 1u);
        if (entries > (size - position) / 3u) return QW_STATUS_ERR_FORMAT;
        position += entries * 3u;
    }
    while (position < size) {
        uint8_t marker = data[position++];
        if (marker == GIF_IMAGE_SEPARATOR) {
            if (frame == frame_index) {
                *out_delay_ms = (uint32_t)delay_centiseconds * 10u;
                *out_loop_count = (uint32_t)loop_count;
                *out_has_loop = has_loop;
                return QW_STATUS_OK;
            }
            frame++;
            control_seen = 0;
            transparent = 0;
            transparent_index = 0u;
            disposal = 0u;
            delay_centiseconds = 0u;
            if (!gif_skip_image_block(data, size, &position)) {
                return QW_STATUS_ERR_FORMAT;
            }
            continue;
        }
        if (marker == GIF_EXTENSION_INTRODUCER) {
            int rc = gif_read_extension(data, size, &position, &control_seen,
                                        &transparent, &transparent_index,
                                        &disposal, &delay_centiseconds,
                                        &loop_count, &has_loop);
            if (rc != QW_STATUS_OK) return rc;
            continue;
        }
        if (marker == GIF_TRAILER) break;
        return QW_STATUS_ERR_FORMAT;
    }
    return QW_STATUS_ERR_FORMAT;
}

int qwimage_gif_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    return qwimage_gif_decode_frame(data, size, 0u, out_page);
}

/* Image-descriptor rectangle of GIF frame `frame_index` without decoding. */
int qwimage_gif_frame_rect(const uint8_t *data, size_t size,
                           size_t frame_index, uint32_t *out_left,
                           uint32_t *out_top, uint32_t *out_width,
                           uint32_t *out_height)
{
    size_t position = GIF_HEADER_SIZE;
    size_t frame = 0u;
    int control_seen = 0;
    int transparent = 0;
    uint8_t transparent_index = 0u;
    uint8_t disposal = 0u;
    uint16_t delay_centiseconds = 0u;
    uint16_t loop_count = 0u;
    int has_loop = 0;
    if (!data || !size || !out_left || !out_top || !out_width || !out_height)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_left = *out_top = *out_width = *out_height = 0u;
    if (!gif_signature(data, size) || size < GIF_HEADER_SIZE)
        return QW_STATUS_ERR_FORMAT;
    if (!qwimage_read_u16_le(data + 6u) || !qwimage_read_u16_le(data + 8u))
        return QW_STATUS_ERR_FORMAT;
    if (data[10u] & 0x80u) {
        size_t entries = (size_t)1u << ((unsigned)(data[10u] & 0x07u) + 1u);
        if (entries > (size - position) / 3u) return QW_STATUS_ERR_FORMAT;
        position += entries * 3u;
    }
    while (position < size) {
        uint8_t marker = data[position++];
        if (marker == GIF_IMAGE_SEPARATOR) {
            if (frame == frame_index) {
                if (position + 9u > size) return QW_STATUS_ERR_FORMAT;
                *out_left = qwimage_read_u16_le(data + position);
                *out_top = qwimage_read_u16_le(data + position + 2u);
                *out_width = qwimage_read_u16_le(data + position + 4u);
                *out_height = qwimage_read_u16_le(data + position + 6u);
                return QW_STATUS_OK;
            }
            ++frame;
            control_seen = 0;
            transparent = 0;
            transparent_index = 0u;
            disposal = 0u;
            delay_centiseconds = 0u;
            if (!gif_skip_image_block(data, size, &position))
                return QW_STATUS_ERR_FORMAT;
            continue;
        }
        if (marker == GIF_EXTENSION_INTRODUCER) {
            int rc = gif_read_extension(data, size, &position, &control_seen,
                                        &transparent, &transparent_index,
                                        &disposal, &delay_centiseconds,
                                        &loop_count, &has_loop);
            if (rc != QW_STATUS_OK) return rc;
            continue;
        }
        if (marker == GIF_TRAILER) break;
        return QW_STATUS_ERR_FORMAT;
    }
    return QW_STATUS_ERR_FORMAT;
}

int qwimage_gif_frame_count(const uint8_t *data, size_t size, size_t *out_count)
{
    const uint8_t *bytes = data;
    size_t position = GIF_HEADER_SIZE;
    size_t count = 0u;
    uint32_t screen_width;
    uint32_t screen_height;
    uint8_t screen_packed;
    if (!data || !size || !out_count) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_count = 0u;
    if (!gif_signature(bytes, size) || size < GIF_HEADER_SIZE) {
        return QW_STATUS_ERR_FORMAT;
    }
    screen_width = qwimage_read_u16_le(bytes + 6u);
    screen_height = qwimage_read_u16_le(bytes + 8u);
    screen_packed = bytes[10];
    if (!screen_width || !screen_height) return QW_STATUS_ERR_FORMAT;
    if (screen_packed & 0x80u) {
        size_t entries = (size_t)1u << ((unsigned)(screen_packed & 0x07u) + 1u);
        if (entries > (size - position) / 3u) return QW_STATUS_ERR_FORMAT;
        position += entries * 3u;
    }
    while (position < size) {
        uint8_t marker = bytes[position++];
        if (marker == GIF_IMAGE_SEPARATOR) {
            count++;
            if (!gif_skip_image_block(bytes, size, &position)) {
                return QW_STATUS_ERR_FORMAT;
            }
            continue;
        }
        if (marker == GIF_EXTENSION_INTRODUCER) {
            int control_seen = 0;
            int transparent = 0;
            uint8_t transparent_index = 0;
            uint8_t disposal = 0;
            int rc = gif_read_extension(bytes, size, &position, &control_seen,
                                        &transparent, &transparent_index,
                                        &disposal, NULL, NULL, NULL);
            if (rc != QW_STATUS_OK) return rc;
            continue;
        }
        if (marker == GIF_TRAILER) break;
        return QW_STATUS_ERR_FORMAT;
    }
    if (count == 0u) return QW_STATUS_ERR_FORMAT;
    *out_count = count;
    return QW_STATUS_OK;
}

/* Header-level description used by qwimage_pixels_info(): frame count, loop
 * metadata and whether any Graphic Control Extension declares transparency.
 * No pixel data is decoded. */
int qwimage_gif_info(const uint8_t *bytes, size_t size, size_t *out_frame_count,
                     uint32_t *out_loop_count, int *out_has_loop,
                     int *out_has_transparency)
{
    size_t position = GIF_HEADER_SIZE;
    uint32_t screen_width;
    uint32_t screen_height;
    uint8_t screen_packed;
    size_t frames = 0u;
    int control_seen = 0;
    int transparent = 0;
    int any_transparency = 0;
    uint8_t transparent_index = 0u;
    uint8_t disposal = 0u;
    uint16_t delay_centiseconds = 0u;
    uint16_t loop_count = 0u;
    int has_loop = 0;

    if (!bytes || !out_frame_count || !out_loop_count || !out_has_loop ||
        !out_has_transparency)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_frame_count = 0u;
    *out_loop_count = 0u;
    *out_has_loop = 0;
    *out_has_transparency = 0;
    if (!gif_signature(bytes, size) || size < GIF_HEADER_SIZE)
        return QW_STATUS_ERR_FORMAT;
    screen_width = qwimage_read_u16_le(bytes + 6u);
    screen_height = qwimage_read_u16_le(bytes + 8u);
    screen_packed = bytes[10u];
    if (!screen_width || !screen_height) return QW_STATUS_ERR_FORMAT;
    if (screen_packed & 0x80u) {
        size_t entries = (size_t)1u << ((unsigned)(screen_packed & 0x07u) + 1u);
        if (entries > (size - position) / 3u) return QW_STATUS_ERR_FORMAT;
        position += entries * 3u;
    }
    while (position < size) {
        uint8_t marker = bytes[position++];
        if (marker == GIF_IMAGE_SEPARATOR) {
            if (transparent) any_transparency = 1;
            ++frames;
            if (!gif_skip_image_block(bytes, size, &position))
                return QW_STATUS_ERR_FORMAT;
            control_seen = 0;
            transparent = 0;
            transparent_index = 0u;
            disposal = 0u;
            delay_centiseconds = 0u;
            continue;
        }
        if (marker == GIF_EXTENSION_INTRODUCER) {
            int rc = gif_read_extension(bytes, size, &position, &control_seen,
                                        &transparent, &transparent_index,
                                        &disposal, &delay_centiseconds,
                                        &loop_count, &has_loop);
            if (rc != QW_STATUS_OK) return rc;
            continue;
        }
        if (marker == GIF_TRAILER) break;
        return QW_STATUS_ERR_FORMAT;
    }
    if (frames == 0u) return QW_STATUS_ERR_FORMAT;
    *out_frame_count = frames;
    *out_loop_count = loop_count;
    *out_has_loop = has_loop;
    *out_has_transparency = any_transparency;
    return QW_STATUS_OK;
}
