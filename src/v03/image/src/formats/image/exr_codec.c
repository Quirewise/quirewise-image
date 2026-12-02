#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/compression.h"
#include "quirewise/base/status.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define EXR_HEADER_SIZE 8u
#define EXR_MAX_PIXELS 20000000u
#define EXR_MAX_BLOCK_BYTES 268435456u
#define EXR_CHANNEL_LIMIT 4u

/* OpenEXR compression codes: 0 NONE, 1 RLE, 2 ZIPS, 3 ZIP, 4 PIZ,
 * 5 PXR24, 6/7 B44/B44A, 8/9 DWAA/DWAB.
 * RLE and ZIP blocks share the same
 * predict/reorder stage; B44 blocks decode 4x4 half-float groups.  DWA blocks
 * are decoded by exr_dwa.c. */
#define EXR_COMPRESSION_NONE 0u
#define EXR_COMPRESSION_RLE 1u
#define EXR_COMPRESSION_ZIPS 2u
#define EXR_COMPRESSION_ZIP 3u
#define EXR_COMPRESSION_PIZ 4u
#define EXR_COMPRESSION_PXR24 5u
#define EXR_COMPRESSION_B44 6u
#define EXR_COMPRESSION_B44A 7u
#define EXR_COMPRESSION_DWAA 8u
#define EXR_COMPRESSION_DWAB 9u

typedef struct QwExrInfo {
    uint32_t width;
    uint32_t height;
    int32_t x_min;
    int32_t y_min;
    uint8_t compression;
    uint32_t sample_type;
    uint32_t channel_count;
    uint32_t sample_bytes;
    int8_t channel_output[EXR_CHANNEL_LIMIT]; /* R=0 G=1 B=2, -1 ignore */
    char channel_name[EXR_CHANNEL_LIMIT][64];
    uint8_t channel_p_linear[EXR_CHANNEL_LIMIT];
    size_t pixel_count;
    size_t header_end;
    size_t chunk_count;
    size_t lines_per_chunk;
} QwExrInfo;

static int32_t exr_lei32(const uint8_t *data)
{
    uint32_t value = qwimage_read_u32_le(data);
    int32_t result;
    memcpy(&result, &value, sizeof(result));
    return result;
}

static int exr_read_cstring(const uint8_t *bytes,
                            size_t size,
                            size_t *position,
                            char *out_string,
                            size_t capacity)
{
    size_t start = *position;
    size_t length;
    while (*position < size && bytes[*position] != 0u) ++*position;
    if (*position >= size) return 0;
    length = *position - start;
    if (length >= capacity) return 0;
    memcpy(out_string, bytes + start, length);
    out_string[length] = '\0';
    ++*position;
    return 1;
}

static int exr_parse_channels(const uint8_t *bytes,
                              size_t start,
                              size_t length,
                              QwExrInfo *info)
{
    size_t position = start;
    size_t end = start + length;
    size_t channel_count = 0u;
    uint32_t pixel_type = UINT32_MAX;
    int have_r = 0;
    int have_g = 0;
    int have_b = 0;

    while (position < end && bytes[position] != 0u) {
        char name[256];
        uint32_t type;
        uint32_t x_sampling;
        uint32_t y_sampling;
        uint8_t p_linear;
        size_t name_length;
        if (channel_count >= EXR_CHANNEL_LIMIT) return 0;
        if (!exr_read_cstring(bytes, end, &position, name, sizeof(name)) ||
            end - position < 16u) return 0;
        type = qwimage_read_u32_le(bytes + position);
        position += 4u;
        if (bytes[position] > 1u || bytes[position + 1u] != 0u ||
            bytes[position + 2u] != 0u || bytes[position + 3u] != 0u) {
            return 0;
        }
        p_linear = bytes[position];
        position += 4u;
        x_sampling = qwimage_read_u32_le(bytes + position);
        y_sampling = qwimage_read_u32_le(bytes + position + 4u);
        position += 8u;
        if ((type != 1u && type != 2u) || x_sampling != 1u || y_sampling != 1u) {
            return 0;
        }
        if (pixel_type == UINT32_MAX) {
            pixel_type = type;
        } else if (pixel_type != type) {
            return 0;
        }
        name_length = strlen(name);
        if (name_length >= sizeof(info->channel_name[0])) {
            name_length = sizeof(info->channel_name[0]) - 1u;
        }
        memcpy(info->channel_name[channel_count], name, name_length);
        info->channel_name[channel_count][name_length] = '\0';
        info->channel_p_linear[channel_count] = p_linear;
        info->channel_output[channel_count] = -1;
        if (strcmp(name, "R") == 0) {
            if (have_r) return 0;
            info->channel_output[channel_count] = 0;
            have_r = 1;
        } else if (strcmp(name, "G") == 0) {
            if (have_g) return 0;
            info->channel_output[channel_count] = 1;
            have_g = 1;
        } else if (strcmp(name, "B") == 0) {
            if (have_b) return 0;
            info->channel_output[channel_count] = 2;
            have_b = 1;
        }
        ++channel_count;
    }
    if (position + 1u != end || bytes[position] != 0u || channel_count < 3u ||
        !have_r || !have_g || !have_b) {
        return 0;
    }
    info->channel_count = (uint32_t)channel_count;
    info->sample_bytes = pixel_type == 1u ? 2u : 4u;
    info->sample_type = pixel_type;
    return 1;
}

static int exr_read_info(const void *data, size_t size, QwExrInfo *info)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = EXR_HEADER_SIZE;
    uint32_t version;
    uint32_t compression = UINT32_MAX;
    uint32_t line_order = UINT32_MAX;
    int have_data_window = 0;
    int have_channels = 0;
    int32_t x_max = 0;
    int32_t y_max = 0;
    uint64_t pixels;

    if (!bytes || !info || size < EXR_HEADER_SIZE ||
        qwimage_read_u32_le(bytes) != UINT32_C(20000630) ||
        sizeof(float) != 4u || FLT_RADIX != 2 || FLT_MANT_DIG != 24 ||
        FLT_MAX_EXP != 128) {
        return 0;
    }
    version = qwimage_read_u32_le(bytes + 4u);
    if (version != 1u && version != 2u) return 0;
    memset(info, 0, sizeof(*info));
    for (size_t i = 0u; i < EXR_CHANNEL_LIMIT; ++i) {
        info->channel_output[i] = -1;
    }
    while (position < size) {
        char name[256];
        char type[256];
        uint32_t attribute_size;
        size_t value_offset;
        if (!exr_read_cstring(bytes, size, &position, name, sizeof(name))) return 0;
        if (!name[0]) break;
        if (!exr_read_cstring(bytes, size, &position, type, sizeof(type)) ||
            size - position < 4u) return 0;
        attribute_size = qwimage_read_u32_le(bytes + position);
        position += 4u;
        value_offset = position;
        if ((size_t)attribute_size > size - position) return 0;
        position += attribute_size;
        if (strcmp(name, "compression") == 0) {
            if (strcmp(type, "compression") != 0 || attribute_size != 1u) return 0;
            compression = bytes[value_offset];
        } else if (strcmp(name, "lineOrder") == 0) {
            if (strcmp(type, "lineOrder") != 0 || attribute_size != 1u) return 0;
            line_order = bytes[value_offset];
        } else if (strcmp(name, "dataWindow") == 0) {
            if (strcmp(type, "box2i") != 0 || attribute_size != 16u) return 0;
            info->x_min = exr_lei32(bytes + value_offset);
            info->y_min = exr_lei32(bytes + value_offset + 4u);
            x_max = exr_lei32(bytes + value_offset + 8u);
            y_max = exr_lei32(bytes + value_offset + 12u);
            have_data_window = 1;
        } else if (strcmp(name, "channels") == 0) {
            if (strcmp(type, "chlist") != 0 || !attribute_size ||
                !exr_parse_channels(bytes, value_offset, attribute_size, info)) {
                return 0;
            }
            have_channels = 1;
        } else if (strcmp(name, "type") == 0) {
            if (strcmp(type, "string") != 0 || attribute_size != 13u ||
                memcmp(bytes + value_offset, "scanlineimage", 13u) != 0) return 0;
        }
    }
    if (position >= size || bytes[position - 1u] != 0u || !have_channels ||
        !have_data_window ||
        (compression != EXR_COMPRESSION_NONE && compression != EXR_COMPRESSION_RLE &&
         compression != EXR_COMPRESSION_ZIPS && compression != EXR_COMPRESSION_ZIP &&
         compression != EXR_COMPRESSION_B44 &&
         compression != EXR_COMPRESSION_B44A &&
         compression != EXR_COMPRESSION_PXR24 &&
         compression != EXR_COMPRESSION_DWAA &&
         compression != EXR_COMPRESSION_DWAB &&
         compression != EXR_COMPRESSION_PIZ) ||
        line_order != 0u || x_max < info->x_min || y_max < info->y_min) {
        return 0;
    }
    {
        uint64_t width = (uint64_t)((int64_t)x_max - info->x_min + 1);
        uint64_t height = (uint64_t)((int64_t)y_max - info->y_min + 1);
        if (!width || !height || width > EXR_MAX_PIXELS ||
            height > EXR_MAX_PIXELS || width > EXR_MAX_PIXELS / height) {
            return 0;
        }
        pixels = width * height;
        if (width > UINT32_MAX || height > UINT32_MAX ||
            pixels > SIZE_MAX / 3u) return 0;
        info->width = (uint32_t)width;
        info->height = (uint32_t)height;
        info->pixel_count = (size_t)pixels;
    }
    info->compression = (uint8_t)compression;
    info->header_end = position;
    info->lines_per_chunk =
        (compression == EXR_COMPRESSION_ZIP) ? 16u :
        (compression == EXR_COMPRESSION_PIZ) ? 32u :
        (compression == EXR_COMPRESSION_PXR24) ? 16u :
        (compression == EXR_COMPRESSION_DWAA) ? 32u :
        (compression == EXR_COMPRESSION_DWAB) ? 256u :
        (compression == EXR_COMPRESSION_B44 ||
         compression == EXR_COMPRESSION_B44A) ? 32u : 1u;
    info->chunk_count = ((size_t)info->height + info->lines_per_chunk - 1u) /
                        info->lines_per_chunk;
    if (info->chunk_count > (SIZE_MAX - position) / 8u ||
        position + info->chunk_count * 8u > size) return 0;
    for (size_t chunk_index = 0u; chunk_index < info->chunk_count; ++chunk_index) {
        uint64_t offset64 = qwimage_read_u64_le(bytes + position + chunk_index * 8u);
        size_t offset;
        size_t first_row = chunk_index * info->lines_per_chunk;
        size_t line_count = info->height - first_row;
        size_t raw_size;
        size_t chunk_size;
        if (line_count > info->lines_per_chunk) line_count = info->lines_per_chunk;
        if (offset64 > SIZE_MAX) return 0;
        offset = (size_t)offset64;
        if (offset < position + info->chunk_count * 8u || offset > size ||
            size - offset < 8u) return 0;
        if ((int64_t)exr_lei32(bytes + offset) !=
            (int64_t)info->y_min + (int64_t)first_row) return 0;
        chunk_size = qwimage_read_u32_le(bytes + offset + 4u);
        if ((uint64_t)info->width * line_count * info->channel_count *
                info->sample_bytes >
            SIZE_MAX) {
            return 0;
        }
        raw_size = (size_t)info->width * line_count * info->channel_count *
                   info->sample_bytes;
        if (raw_size > EXR_MAX_BLOCK_BYTES || !chunk_size ||
            chunk_size > raw_size || chunk_size > size - offset - 8u) {
            return 0;
        }
        if (compression == EXR_COMPRESSION_NONE && chunk_size != raw_size) {
            return 0;
        }
    }
    return 1;
}

int qwimage_exr_probe(const void *data, size_t size)
{
    QwExrInfo info;
    return exr_read_info(data, size, &info);
}

static float exr_half_to_float(uint16_t value)
{
    uint32_t sign = (uint32_t)(value & 0x8000u) << 16u;
    uint32_t exponent = (value >> 10u) & 0x1Fu;
    uint32_t mantissa = value & 0x3FFu;
    uint32_t bits;

    if (exponent == 0x1Fu) {
        bits = sign | 0x7F800000u | (mantissa << 13u);
    } else if (exponent == 0u) {
        if (mantissa == 0u) {
            bits = sign;
        } else {
            uint32_t normalized = mantissa;
            int shift = -1;
            while ((normalized & 0x400u) == 0u) {
                normalized <<= 1u;
                shift++;
            }
            normalized &= 0x3FFu;
            bits = sign | ((uint32_t)(127 - 15 - shift) << 23u) |
                   (normalized << 13u);
        }
    } else {
        bits = sign | ((exponent - 15u + 127u) << 23u) | (mantissa << 13u);
    }
    {
        float result;
        memcpy(&result, &bits, sizeof(result));
        return result;
    }
}

/* RLE and ZIP blocks store delta-coded bytes with the even/odd halves split,
 * then compressed. Delta decoding restores the split stream and the
 * de-interleave step restores the raw block. */
static void exr_delta_decode(uint8_t *data, size_t size)
{
    uint8_t previous = 0u;
    for (size_t i = 0u; i < size; ++i) {
        if (i == 0u) {
            previous = data[0];
            continue;
        }
        previous = (uint8_t)(previous +
                             (uint8_t)(int8_t)(data[i] - 0x80u));
        data[i] = previous;
    }
}

static int exr_deinterleave(uint8_t *data, size_t size)
{
    size_t half = (size + 1u) / 2u;
    uint8_t *temp = (uint8_t *)malloc(size ? size : 1u);
    size_t i;

    if (!temp) return 0;
    memcpy(temp, data, size);
    for (i = 0u; i < size; ++i) {
        data[i] = (i & 1u) == 0u ? temp[i / 2u] : temp[half + i / 2u];
    }
    free(temp);
    return 1;
}

/* OpenEXR RLE: negative control = literal run, non-negative = c + 1 repeats. */
static int exr_rle_decompress(const uint8_t *source, size_t source_size,
                              uint8_t *destination, size_t destination_size)
{
    size_t input = 0u;
    size_t output = 0u;

    while (input < source_size) {
        int control = (int)(int8_t)source[input++];
        if (control < 0) {
            size_t length = (size_t)(-control);
            if (length > source_size - input ||
                length > destination_size - output) {
                return 0;
            }
            memcpy(destination + output, source + input, length);
            input += length;
            output += length;
        } else {
            size_t length = (size_t)control + 1u;
            if (input >= source_size ||
                length > destination_size - output) {
                return 0;
            }
            memset(destination + output, source[input], length);
            input += 1u;
            output += length;
        }
    }
    return output == destination_size;
}

/* OpenEXR B44: each 4x4 block of half floats is packed into 14 bytes (or 3
 * bytes when the third byte is 0xfc, the B44A flat-block form). The half
 * values carry a sign-dependent transform that the unpacker undoes. */
static void exr_b44_unpack14(const uint8_t b[14], uint16_t s[16])
{
    uint64_t shift = (uint64_t)(b[2] >> 2);
    uint64_t bias = (uint64_t)0x20u << shift;
    int i;
    s[0] = (uint16_t)(((uint16_t)b[0] << 8) | b[1]);
    s[4] = (uint16_t)((uint64_t)s[0] +
                      ((((uint64_t)((b[2] << 4) | (b[3] >> 4))) & 0x3Fu) << shift) -
                      bias);
    s[8] = (uint16_t)((uint64_t)s[4] +
                      ((((uint64_t)((b[3] << 2) | (b[4] >> 6))) & 0x3Fu) << shift) -
                      bias);
    s[12] = (uint16_t)((uint64_t)s[8] +
                       (((uint64_t)(b[4] & 0x3Fu)) << shift) - bias);
    s[1] = (uint16_t)((uint64_t)s[0] +
                      (((uint64_t)(b[5] >> 2)) << shift) - bias);
    s[5] = (uint16_t)((uint64_t)s[4] +
                      ((((uint64_t)((b[5] << 4) | (b[6] >> 4))) & 0x3Fu) << shift) -
                      bias);
    s[9] = (uint16_t)((uint64_t)s[8] +
                      ((((uint64_t)((b[6] << 2) | (b[7] >> 6))) & 0x3Fu) << shift) -
                      bias);
    s[13] = (uint16_t)((uint64_t)s[12] +
                       (((uint64_t)(b[7] & 0x3Fu)) << shift) - bias);
    s[2] = (uint16_t)((uint64_t)s[1] +
                      (((uint64_t)(b[8] >> 2)) << shift) - bias);
    s[6] = (uint16_t)((uint64_t)s[5] +
                      ((((uint64_t)((b[8] << 4) | (b[9] >> 4))) & 0x3Fu) << shift) -
                      bias);
    s[10] = (uint16_t)((uint64_t)s[9] +
                       ((((uint64_t)((b[9] << 2) | (b[10] >> 6))) & 0x3Fu) << shift) -
                       bias);
    s[14] = (uint16_t)((uint64_t)s[13] +
                       (((uint64_t)(b[10] & 0x3Fu)) << shift) - bias);
    s[3] = (uint16_t)((uint64_t)s[2] +
                      (((uint64_t)(b[11] >> 2)) << shift) - bias);
    s[7] = (uint16_t)((uint64_t)s[6] +
                      ((((uint64_t)((b[11] << 4) | (b[12] >> 4))) & 0x3Fu) << shift) -
                      bias);
    s[11] = (uint16_t)((uint64_t)s[10] +
                       ((((uint64_t)((b[12] << 2) | (b[13] >> 6))) & 0x3Fu) << shift) -
                       bias);
    s[15] = (uint16_t)((uint64_t)s[14] +
                       (((uint64_t)(b[13] & 0x3Fu)) << shift) - bias);
    for (i = 0; i < 16; ++i) {
        if (s[i] & 0x8000u) {
            s[i] &= 0x7FFFu;
        } else {
            s[i] = (uint16_t)~s[i];
        }
    }
}

static void exr_b44_unpack3(const uint8_t b[3], uint16_t s[16])
{
    int i;
    s[0] = (uint16_t)(((uint16_t)b[0] << 8) | b[1]);
    if (s[0] & 0x8000u) {
        s[0] &= 0x7FFFu;
    } else {
        s[0] = (uint16_t)~s[0];
    }
    for (i = 1; i < 16; ++i) s[i] = s[0];
}

static int exr_b44_decompress(const uint8_t *source, size_t source_size,
                              uint8_t *destination, size_t width,
                              size_t lines, size_t channels)
{
    size_t position = 0u;
    size_t channel;
    size_t block_rows = (lines + 3u) / 4u;
    size_t block_columns = (width + 3u) / 4u;

    for (channel = 0u; channel < channels; ++channel) {
        size_t block_row;
        for (block_row = 0u; block_row < block_rows; ++block_row) {
            size_t block_column;
            for (block_column = 0u; block_column < block_columns;
                 ++block_column) {
                uint16_t values[16];
                size_t y;
                if (source_size - position < 3u) return 0;
                if (source[position + 2u] == 0xFCu) {
                    exr_b44_unpack3(source + position, values);
                    position += 3u;
                } else {
                    if (source_size - position < 14u) return 0;
                    exr_b44_unpack14(source + position, values);
                    position += 14u;
                }
                for (y = 0u; y < 4u; ++y) {
                    size_t output_y = block_row * 4u + y;
                    size_t x;
                    if (output_y >= lines) continue;
                    for (x = 0u; x < 4u; ++x) {
                        size_t output_x = block_column * 4u + x;
                        size_t offset;
                        if (output_x >= width) continue;
                        offset = ((output_y * channels + channel) * width +
                                  output_x) * 2u;
                        destination[offset] =
                            (uint8_t)(values[y * 4u + x] & 0xFFu);
                        destination[offset + 1u] =
                            (uint8_t)(values[y * 4u + x] >> 8);
                    }
                }
            }
        }
    }
    return 1;
}

/* OpenEXR PXR24: the 32-bit samples are split into byte planes per row and
 * channel, cumulative-differenced, and zlib-compressed. FLOAT channels store
 * only three planes (the lowest byte is dropped). */
static int exr_pxr24_decompress(const uint8_t *source, size_t source_size,
                                uint8_t *destination, size_t width,
                                size_t lines, size_t channels,
                                uint32_t sample_type)
{
    size_t plane_bytes = (sample_type == 1u) ? 2u :
                         (sample_type == 2u) ? 3u : 4u;
    size_t expected;
    uint8_t *temp;
    const uint8_t *input;
    size_t row;
    size_t written = 0u;

    if (width == 0u || lines == 0u || channels == 0u) return 0;
    if (width > SIZE_MAX / lines || width * lines > SIZE_MAX / channels ||
        width * lines * channels > SIZE_MAX / plane_bytes) {
        return 0;
    }
    expected = width * lines * channels * plane_bytes;
    temp = (uint8_t *)malloc(expected ? expected : 1u);
    if (temp == NULL) return 0;
    {
        QwBaseCompressionInflateStatus status =
            qwbase_compression_inflate_zlib_bounded(source, source_size, temp,
                                                    expected, &written);
        if (status != QWBASE_COMPRESSION_INFLATE_OK || written != expected) {
            free(temp);
            return 0;
        }
    }
    input = temp;
    for (row = 0u; row < lines; ++row) {
        size_t channel;
        for (channel = 0u; channel < channels; ++channel) {
            uint8_t *out = destination +
                           ((row * channels + channel) * width) *
                               (sample_type == 1u ? 2u : 4u);
            const uint8_t *plane0 = input;
            const uint8_t *plane1 = plane0 + width;
            uint8_t *next = (uint8_t *)(input + width * plane_bytes);
            uint32_t pixel = 0u;
            size_t x;
            if (sample_type == 1u) {
                for (x = 0u; x < width; ++x) {
                    pixel += ((uint32_t)plane0[x] << 8) | plane1[x];
                    out[x * 2u] = (uint8_t)(pixel & 0xFFu);
                    out[x * 2u + 1u] = (uint8_t)(pixel >> 8);
                }
            } else if (sample_type == 2u) {
                const uint8_t *plane2 = plane1 + width;
                for (x = 0u; x < width; ++x) {
                    pixel += ((uint32_t)plane0[x] << 24) |
                             ((uint32_t)plane1[x] << 16) |
                             ((uint32_t)plane2[x] << 8);
                    out[x * 4u] = (uint8_t)(pixel & 0xFFu);
                    out[x * 4u + 1u] = (uint8_t)((pixel >> 8) & 0xFFu);
                    out[x * 4u + 2u] = (uint8_t)((pixel >> 16) & 0xFFu);
                    out[x * 4u + 3u] = (uint8_t)(pixel >> 24);
                }
            } else {
                const uint8_t *plane2 = plane1 + width;
                const uint8_t *plane3 = plane2 + width;
                for (x = 0u; x < width; ++x) {
                    pixel += ((uint32_t)plane0[x] << 24) |
                             ((uint32_t)plane1[x] << 16) |
                             ((uint32_t)plane2[x] << 8) | plane3[x];
                    out[x * 4u] = (uint8_t)(pixel & 0xFFu);
                    out[x * 4u + 1u] = (uint8_t)((pixel >> 8) & 0xFFu);
                    out[x * 4u + 2u] = (uint8_t)((pixel >> 16) & 0xFFu);
                    out[x * 4u + 3u] = (uint8_t)(pixel >> 24);
                }
            }
            input = next;
        }
    }
    free(temp);
    return 1;
}

static int exr_decompress_block(const uint8_t *source, size_t source_size,
                                uint8_t *destination, size_t destination_size,
                                uint8_t compression)
{
    if (source_size == destination_size) {
        memcpy(destination, source, destination_size);
        return 1;
    }
    if (compression == EXR_COMPRESSION_RLE) {
        if (!exr_rle_decompress(source, source_size, destination,
                                destination_size)) {
            return 0;
        }
    } else if (compression == EXR_COMPRESSION_ZIPS ||
               compression == EXR_COMPRESSION_ZIP) {
        size_t written = 0u;
        QwBaseCompressionInflateStatus status =
            qwbase_compression_inflate_zlib_bounded(source, source_size,
                                                    destination,
                                                    destination_size,
                                                    &written);
        if (status != QWBASE_COMPRESSION_INFLATE_OK ||
            written != destination_size) {
            return 0;
        }
    } else {
        return 0;
    }
    exr_delta_decode(destination, destination_size);
    return exr_deinterleave(destination, destination_size);
}

int qwimage_exr_decode_page(const void *data, size_t size, QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwExrInfo info;
    uint8_t *pixels;
    size_t output_size;
    size_t offset_table;

    if (!out_page || !exr_read_info(data, size, &info)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(out_page, 0, sizeof(*out_page));
    output_size = info.pixel_count * 3u;
    pixels = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (!pixels) return QW_STATUS_ERR_OUT_OF_MEMORY;
    offset_table = info.header_end;
    for (size_t chunk_index = 0u; chunk_index < info.chunk_count; ++chunk_index) {
        size_t chunk_offset = (size_t)qwimage_read_u64_le(
            bytes + offset_table + chunk_index * 8u);
        size_t first_row = chunk_index * info.lines_per_chunk;
        size_t line_count = info.height - first_row;
        size_t raw_size;
        uint8_t *raw;
        size_t source_offset = chunk_offset + 8u;
        size_t chunk_size = qwimage_read_u32_le(bytes + chunk_offset + 4u);
        size_t cursor = 0u;

        if (line_count > info.lines_per_chunk) line_count = info.lines_per_chunk;
        raw_size = (size_t)info.width * line_count * info.channel_count *
                   info.sample_bytes;
        raw = (uint8_t *)malloc(raw_size ? raw_size : 1u);
        if (!raw) {
            free(pixels);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (info.compression == EXR_COMPRESSION_DWAA ||
            info.compression == EXR_COMPRESSION_DWAB) {
            if (chunk_size == raw_size) {
                memcpy(raw, bytes + source_offset, raw_size);
            } else {
                QwExrDwaChannel channels[EXR_CHANNEL_LIMIT];
                uint32_t channel_index;
                for (channel_index = 0u; channel_index < info.channel_count;
                     ++channel_index) {
                    channels[channel_index].name =
                        info.channel_name[channel_index];
                    channels[channel_index].type = info.sample_type;
                    channels[channel_index].p_linear =
                        info.channel_p_linear[channel_index];
                }
                if (!qwimage_exr_dwa_decompress(
                        bytes + source_offset, chunk_size, raw, raw_size,
                        info.width, (uint32_t)line_count, channels,
                        info.channel_count)) {
                    free(raw);
                    free(pixels);
                    return QW_STATUS_ERR_FORMAT;
                }
            }
        } else if (info.compression == EXR_COMPRESSION_PIZ) {
            if (!qwimage_exr_piz_decompress(bytes + source_offset, chunk_size,
                                            raw, info.width, line_count,
                                            info.channel_count,
                                            info.sample_bytes)) {
                free(raw);
                free(pixels);
                return QW_STATUS_ERR_FORMAT;
            }
        } else if (info.compression == EXR_COMPRESSION_PXR24) {
            if (!exr_pxr24_decompress(bytes + source_offset, chunk_size, raw,
                                      info.width, line_count,
                                      info.channel_count, info.sample_type)) {
                free(raw);
                free(pixels);
                return QW_STATUS_ERR_FORMAT;
            }
        } else if (info.compression == EXR_COMPRESSION_B44 ||
            info.compression == EXR_COMPRESSION_B44A) {
            if (info.sample_bytes != 2u ||
                !exr_b44_decompress(bytes + source_offset, chunk_size, raw,
                                    info.width, line_count,
                                    info.channel_count)) {
                free(raw);
                free(pixels);
                return QW_STATUS_ERR_FORMAT;
            }
        } else if (!exr_decompress_block(bytes + source_offset, chunk_size,
                                         raw, raw_size, info.compression)) {
            free(raw);
            free(pixels);
            return QW_STATUS_ERR_FORMAT;
        }
        for (size_t row = 0u; row < line_count; ++row) {
            size_t output_y = first_row + row;
            for (uint32_t channel = 0u; channel < info.channel_count; ++channel) {
                int8_t output_channel = info.channel_output[channel];
                for (size_t x = 0u; x < info.width; ++x) {
                    float sample;
                    uint8_t value;
                    if (info.sample_bytes == 2u) {
                        uint16_t half = (uint16_t)raw[cursor] |
                                        ((uint16_t)raw[cursor + 1u] << 8u);
                        sample = exr_half_to_float(half);
                        cursor += 2u;
                    } else {
                        uint32_t bits = qwimage_read_u32_le(raw + cursor);
                        memcpy(&sample, &bits, sizeof(sample));
                        cursor += 4u;
                    }
                    if (output_channel < 0) {
                        continue;
                    }
                    if (!isfinite(sample)) {
                        free(raw);
                        free(pixels);
                        return QW_STATUS_ERR_FORMAT;
                    }
                    if (sample <= 0.0f) {
                        value = 0u;
                    } else if (sample >= 1.0f) {
                        value = 255u;
                    } else {
                        value = (uint8_t)(sample * 255.0f + 0.5f);
                    }
                    pixels[(output_y * info.width + x) * 3u +
                           (size_t)output_channel] = value;
                }
            }
        }
        free(raw);
        raw = NULL;
    }
    out_page->data = pixels;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = info.width;
    out_page->height = info.height;
    return QW_STATUS_OK;
}