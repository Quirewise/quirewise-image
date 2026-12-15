#include "tiff_decode.h"
#include "tiff_private.h"
#include "image_internal.h"

#include "quirewise/ccitt/ccitt.h"

#include "quirewise/types/status.h"

#include "quirewise/deflate/deflate.h"

#include "quirewise/jpeg/jpeg.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>



static int tiff_unpack_packbits(const uint8_t *source,
                                size_t source_size,
                                uint8_t *destination,
                                size_t destination_size)
{
    size_t input = 0u;
    size_t output = 0u;
    while (input < source_size && output < destination_size) {
        int8_t control = (int8_t)source[input++];
        if (control >= 0) {
            size_t count = (size_t)control + 1u;
            if (count > source_size - input || count > destination_size - output) return 0;
            memcpy(destination + output, source + input, count);
            input += count;
            output += count;
        } else if (control != INT8_MIN) {
            size_t count = (size_t)(1 - control);
            if (input >= source_size || count > destination_size - output) return 0;
            memset(destination + output, source[input++], count);
            output += count;
        }
    }
    return output == destination_size;
}

typedef struct QwTiffBitReader {
    const uint8_t *data;
    size_t size;
    size_t bit_position;
} QwTiffBitReader;

static int tiff_read_lzw_code(QwTiffBitReader *reader,
                              unsigned code_width,
                              unsigned *code)
{
    unsigned i;
    unsigned value = 0u;
    if (reader->bit_position > reader->size * 8u ||
        code_width > reader->size * 8u - reader->bit_position) return 0;
    for (i = 0u; i < code_width; ++i) {
        size_t position = reader->bit_position++;
        value = (value << 1) |
            ((reader->data[position >> 3] >> (7u - (position & 7u))) & 1u);
    }
    *code = value;
    return 1;
}

static int tiff_unpack_lzw(const uint8_t *source,
                           size_t source_size,
                           uint8_t *destination,
                           size_t destination_size)
{
    uint16_t prefix[4096];
    uint8_t suffix[4096];
    uint8_t stack[4096];
    QwTiffBitReader reader;
    unsigned code_width = 9u;
    unsigned next_code = 258u;
    unsigned old_code = 0u;
    int have_old = 0;
    size_t output = 0u;
    size_t i;
    reader.data = source;
    reader.size = source_size;
    reader.bit_position = 0u;
    for (i = 0u; i < 256u; ++i) suffix[i] = (uint8_t)i;
    for (;;) {
        unsigned code;
        unsigned walk;
        size_t stack_count = 0u;
        uint8_t first;
        if (!tiff_read_lzw_code(&reader, code_width, &code)) return 0;
        if (code == 256u) {
            code_width = 9u;
            next_code = 258u;
            have_old = 0;
            continue;
        }
        if (code == 257u) return output == destination_size;
        if (code > next_code || (code == next_code && !have_old)) return 0;
        walk = code;
        if (code == next_code) {
            walk = old_code;
        }
        while (walk >= 256u) {
            if (walk >= next_code || stack_count >= sizeof(stack)) return 0;
            stack[stack_count++] = suffix[walk];
            walk = prefix[walk];
        }
        first = suffix[walk];
        if (stack_count >= sizeof(stack)) return 0;
        stack[stack_count++] = first;
        if (code == next_code) {
            if (stack_count >= sizeof(stack)) return 0;
            memmove(stack + 1u, stack, stack_count);
            stack[0] = first;
            ++stack_count;
        }
        while (stack_count) {
            if (output >= destination_size) return 0;
            destination[output++] = stack[--stack_count];
        }
        if (have_old && next_code < 4096u) {
            prefix[next_code] = (uint16_t)old_code;
            suffix[next_code] = first;
            ++next_code;
            if (code_width < 12u && next_code == ((1u << code_width) - 1u)) {
                ++code_width;
            }
        }
        old_code = code;
        have_old = 1;
    }
}

static int tiff_inflate_attempt(const uint8_t *source,
                                size_t source_size,
                                uint8_t *destination,
                                size_t destination_size,
                                int zlib_wrapped)
{
    if (zlib_wrapped) {
        return qwdeflate_inflate_zlib(source, source_size, destination,
                                      destination_size) == QW_STATUS_OK;
    }
    return qwdeflate_inflate_raw(source, source_size, destination,
                                 destination_size) == QW_STATUS_OK;
}

static int tiff_unpack_deflate(const uint8_t *source,
                               size_t source_size,
                               uint8_t *destination,
                               size_t destination_size)
{
    return tiff_inflate_attempt(source, source_size, destination,
                                destination_size, 1) ||
           tiff_inflate_attempt(source, source_size, destination,
                                destination_size, 0);
}

static int tiff_decode_jpeg_strip(const uint8_t *source,
                                  size_t source_size,
                                  const QwTiffFile *file,
                                  const QwTiffField *tables,
                                  uint32_t width,
                                  uint32_t rows,
                                  int channels,
                                  uint8_t *destination,
                                  size_t destination_size)
{
    uint8_t *joined = NULL;
    const uint8_t *jpeg_data = source;
    size_t jpeg_size = source_size;
    size_t output_stride;
    int requested_channels = channels == 1 ? 1 : 3;

    if (source_size < 2u || (channels != 1 && channels != 3) ||
        width > (uint32_t)INT_MAX || rows > (uint32_t)INT_MAX ||
        !destination) {
        return 0;
    }
    output_stride = (size_t)width * (size_t)channels;
    if (rows && output_stride > SIZE_MAX / rows) return 0;
    if (output_stride * rows != destination_size) return 0;
    if (!(source[0] == 0xffu && source[1] == 0xd8u) ||
        (tables && tables->count)) {
        const uint8_t *table_data = NULL;
        size_t table_size = 0u;
        size_t prefix_start = 0u;
        size_t prefix_end = 0u;
        size_t strip_start = 0u;
        size_t strip_end = source_size;
        size_t capacity;
        size_t cursor = 0u;
        if (tables && (tables->count > SIZE_MAX || tables->type != 7u ||
            (tables->count > 0u &&
             !tiff_range_ok(file, tables->value_offset, tables->count)))) {
            return 0;
        }
        if (tables && tables->count) {
            table_data = file->data + tables->value_offset;
            table_size = (size_t)tables->count;
        }
        if (table_size >= 2u && table_data[0] == 0xffu && table_data[1] == 0xd8u) {
            prefix_start = 2u;
            prefix_end = table_size;
            if (table_size >= 4u && table_data[table_size - 2u] == 0xffu &&
                table_data[table_size - 1u] == 0xd9u) {
                prefix_end -= 2u;
            }
        }
        if (source_size >= 2u && source[source_size - 2u] == 0xffu &&
            source[source_size - 1u] == 0xd9u) strip_end -= 2u;
        if (source_size >= 2u && source[0] == 0xffu && source[1] == 0xd8u) {
            strip_start = 2u;
        }
        if (prefix_end < prefix_start || strip_end < strip_start ||
            prefix_end - prefix_start > SIZE_MAX - (strip_end - strip_start) ||
            prefix_end - prefix_start + (strip_end - strip_start) > SIZE_MAX - 4u) {
            return 0;
        }
        capacity = 4u + (prefix_end - prefix_start) +
                   (strip_end - strip_start);
        joined = (uint8_t *)malloc(capacity);
        if (!joined) return 0;
        joined[cursor++] = 0xffu;
        joined[cursor++] = 0xd8u;
        if (prefix_end > prefix_start) {
            memcpy(joined + cursor, table_data + prefix_start,
                   prefix_end - prefix_start);
            cursor += prefix_end - prefix_start;
        }
        if (strip_end > strip_start) {
            memcpy(joined + cursor, source + strip_start,
                   strip_end - strip_start);
            cursor += strip_end - strip_start;
        }
        joined[cursor++] = 0xffu;
        joined[cursor++] = 0xd9u;
        jpeg_data = joined;
        jpeg_size = cursor;
    }
    {
        QwJpegImage image;
        size_t count = (size_t)width * (size_t)rows;
        size_t i;
        if (qwjpeg_decode_image(jpeg_data, jpeg_size, &image) != 0) goto jpeg_fail;
        if (image.width != (int)width || image.height != (int)rows ||
            (image.channels != 1 && image.channels != 3)) {
            qwjpeg_image_free(&image);
            goto jpeg_fail;
        }
        if (image.channels == requested_channels) {
            memcpy(destination, image.pixels, destination_size);
        } else if (image.channels == 3 && requested_channels == 1) {
            for (i = 0; i < count; ++i) {
                int r = image.pixels[i * 3u + 0u];
                int g = image.pixels[i * 3u + 1u];
                int b = image.pixels[i * 3u + 2u];
                destination[i] = (uint8_t)((r * 299 + g * 587 + b * 114 + 500) / 1000);
            }
        } else {
            for (i = 0; i < count; ++i) {
                uint8_t gray = image.pixels[i];
                destination[i * 3u + 0u] = gray;
                destination[i * 3u + 1u] = gray;
                destination[i * 3u + 2u] = gray;
            }
        }
        qwjpeg_image_free(&image);
    }
    free(joined);
    return 1;

jpeg_fail:
    free(joined);
    return 0;
}

static uint8_t tiff_reverse_byte(uint8_t value)
{
    value = (uint8_t)(((value & 0x55u) << 1) | ((value >> 1) & 0x55u));
    value = (uint8_t)(((value & 0x33u) << 2) | ((value >> 2) & 0x33u));
    return (uint8_t)((value << 4) | (value >> 4));
}

/* libtiff's floating-point predictor (Predictor 3): the row is stored as
 * byte planes (MSB first); bytes are accumulated with a stride of one sample
 * per pixel, then de-interleaved into native-order samples. */
static int tiff_apply_fp_predictor(uint8_t *destination, size_t row_bytes,
                                   size_t rows, size_t samples_per_pixel,
                                   size_t bytes_per_sample, int big_endian)
{
    uint8_t *temporary;
    size_t y;
    if (row_bytes == 0u || bytes_per_sample == 0u ||
        row_bytes % (bytes_per_sample * samples_per_pixel) != 0u) {
        return 0;
    }
    temporary = (uint8_t *)malloc(row_bytes);
    if (temporary == NULL) return 0;
    for (y = 0u; y < rows; ++y) {
        uint8_t *row = destination + y * row_bytes;
        size_t samples = row_bytes / bytes_per_sample;
        size_t index;
        for (index = samples_per_pixel; index < row_bytes; ++index) {
            row[index] = (uint8_t)(row[index] + row[index - samples_per_pixel]);
        }
        memcpy(temporary, row, row_bytes);
        for (index = 0u; index < samples; ++index) {
            size_t byte;
            for (byte = 0u; byte < bytes_per_sample; ++byte) {
                row[index * bytes_per_sample + byte] =
                    temporary[(bytes_per_sample - byte - 1u) * samples +
                              index];
            }
            if (big_endian) {
                size_t low = index * bytes_per_sample;
                size_t high = low + bytes_per_sample - 1u;
                while (low < high) {
                    uint8_t swap = row[low];
                    row[low] = row[high];
                    row[high] = swap;
                    low++;
                    high--;
                }
            }
        }
    }
    free(temporary);
    return 1;
}

static int tiff_decode_block(const QwTiffFile *file,
                             const QwTiffImageInfo *info,
                             const QwTiffField *offsets,
                             const QwTiffField *byte_counts,
                             uint64_t block_index,
                             uint32_t rows,
                             size_t row_bytes,
                             uint32_t width,
                             uint8_t *destination,
                             size_t destination_size)
{
    uint64_t source_offset;
    uint64_t source_size_value;
    const uint8_t *source;
    size_t source_size;
    size_t expected_size;
    if (!tiff_field_item(file, offsets, block_index, &source_offset) ||
        !tiff_field_item(file, byte_counts, block_index, &source_size_value) ||
        source_offset > SIZE_MAX || source_size_value > SIZE_MAX ||
        !tiff_range_ok(file, source_offset, source_size_value)) {
        return QW_STATUS_ERR_FORMAT;
    }
    source = file->data + (size_t)source_offset;
    source_size = (size_t)source_size_value;
    if (rows && row_bytes > SIZE_MAX / rows) return QW_STATUS_ERR_FORMAT;
    expected_size = row_bytes * rows;
    if (expected_size != destination_size) return QW_STATUS_ERR_FORMAT;

    if (info->compression == TIFF_COMPRESSION_NONE) {
        if (source_size < expected_size) return QW_STATUS_ERR_DECODE;
        memcpy(destination, source, expected_size);
    } else if (info->compression == TIFF_COMPRESSION_PACKBITS) {
        if (!tiff_unpack_packbits(source, source_size, destination, expected_size)) {
            return QW_STATUS_ERR_DECODE;
        }
    } else if (info->compression == TIFF_COMPRESSION_LZW) {
        if (!tiff_unpack_lzw(source, source_size, destination, expected_size)) {
            return QW_STATUS_ERR_DECODE;
        }
    } else if (info->compression == TIFF_COMPRESSION_DEFLATE ||
               info->compression == TIFF_COMPRESSION_DEFLATE_OLD) {
        if (!tiff_unpack_deflate(source, source_size, destination, expected_size)) {
            return QW_STATUS_ERR_DECODE;
        }
    } else if (info->compression == TIFF_COMPRESSION_CCITT_T4 ||
               info->compression == TIFF_COMPRESSION_CCITT_T6) {
        size_t stride = qwccitt_row_bytes(width);
        size_t bits_size = stride * rows;
        uint8_t *bits;
        QwStatus decoded;
        if (bits_size != expected_size) return QW_STATUS_ERR_FORMAT;
        bits = (uint8_t *)malloc(bits_size ? bits_size : 1u);
        if (!bits) return QW_STATUS_ERR_OUT_OF_MEMORY;
        if (info->compression == TIFF_COMPRESSION_CCITT_T6) {
            decoded = qwccitt_g4_decode(source, source_size, width, rows,
                                        bits, bits_size);
        } else if (info->t4_2d) {
            decoded = qwccitt_g3_2d_decode(source, source_size, width,
                                           rows, bits, bits_size);
        } else {
            decoded = qwccitt_g3_1d_decode(source, source_size, width,
                                           rows, bits, bits_size);
        }
        if (decoded != QW_STATUS_OK) {
            free(bits);
            return QW_STATUS_ERR_DECODE;
        }
        memcpy(destination, bits, bits_size);
        free(bits);
        /* The fax codec decodes ink runs as set bits; TIFF WhiteIsZero stores
         * 0 = white, so its samples are the inverted bit stream. */
        if (info->photometric == TIFF_PHOTOMETRIC_WHITE_IS_ZERO) {
            size_t i;
            for (i = 0u; i < bits_size; ++i) {
                destination[i] = (uint8_t)~destination[i];
            }
        }
    } else if (info->compression == TIFF_COMPRESSION_JPEG ||
               info->compression == TIFF_COMPRESSION_JPEG_OLD) {
        size_t channels = info->output_photometric == TIFF_PHOTOMETRIC_RGB ? 3u : 1u;
        if (info->bits_per_sample != 8u || info->samples_per_pixel != channels ||
            !tiff_decode_jpeg_strip(source, source_size, file, info->jpeg_tables,
                                    width, rows, (int)channels,
                                    destination, expected_size)) {
            return QW_STATUS_ERR_DECODE;
        }
    }
    if (info->fill_order == 2u && info->bits_per_sample < 8u &&
        info->compression != TIFF_COMPRESSION_CCITT_T6) {
        size_t i;
        for (i = 0u; i < expected_size; ++i) {
            destination[i] = tiff_reverse_byte(destination[i]);
        }
    }
    if (info->predictor == 3u) {
        if (!tiff_apply_fp_predictor(destination, row_bytes, rows,
                                     info->samples_per_pixel,
                                     (size_t)info->bits_per_sample / 8u,
                                     file->big_endian)) {
            return QW_STATUS_ERR_DECODE;
        }
    }
    if (info->predictor == 2u) {
        uint32_t y;
        size_t samples_per_row = (size_t)width * info->samples_per_pixel;
        for (y = 0u; y < rows; ++y) {
            uint8_t *row = destination + (size_t)y * row_bytes;
            size_t sample;
            if (info->bits_per_sample == 8u) {
                for (sample = info->samples_per_pixel; sample < samples_per_row; ++sample) {
                    row[sample] = (uint8_t)(row[sample] + row[sample - info->samples_per_pixel]);
                }
            } else {
                for (sample = info->samples_per_pixel; sample < samples_per_row; ++sample) {
                    size_t pos = sample * 2u;
                    size_t previous = (sample - info->samples_per_pixel) * 2u;
                    uint16_t current_value = (uint16_t)tiff_read_uint(
                        &(QwTiffFile){row, row_bytes, 0u, 0, file->big_endian},
                        pos, 2u);
                    uint16_t previous_value = (uint16_t)tiff_read_uint(
                        &(QwTiffFile){row, row_bytes, 0u, 0, file->big_endian},
                        previous, 2u);
                    uint16_t sum = (uint16_t)(current_value + previous_value);
                    if (file->big_endian) {
                        row[pos] = (uint8_t)(sum >> 8);
                        row[pos + 1u] = (uint8_t)sum;
                    } else {
                        row[pos] = (uint8_t)sum;
                        row[pos + 1u] = (uint8_t)(sum >> 8);
                    }
                }
            }
        }
    }
    return QW_STATUS_OK;
}

static int tiff_decode_strip(const QwTiffFile *file,
                             const QwTiffImageInfo *info,
                             uint64_t strip_index,
                             uint32_t rows,
                             uint8_t *destination,
                             size_t destination_size)
{
    return tiff_decode_block(file, info, info->strip_offsets,
                             info->strip_byte_counts, strip_index, rows,
                             info->source_row_bytes, info->width, destination,
                             destination_size);
}

static uint32_t tiff_read_sample(const uint8_t *row,
                                 size_t sample_index,
                                 uint16_t bits,
                                 int big_endian)
{
    if (bits == 8u) return row[sample_index];
    if (bits == 16u) {
        size_t offset = sample_index * 2u;
        return big_endian
            ? ((uint32_t)row[offset] << 8) | row[offset + 1u]
            : ((uint32_t)row[offset + 1u] << 8) | row[offset];
    }
    if (bits == 32u) {
        size_t offset = sample_index * 4u;
        return big_endian
            ? ((uint32_t)row[offset] << 24) |
                  ((uint32_t)row[offset + 1u] << 16) |
                  ((uint32_t)row[offset + 2u] << 8) | row[offset + 3u]
            : (uint32_t)row[offset] |
                  ((uint32_t)row[offset + 1u] << 8) |
                  ((uint32_t)row[offset + 2u] << 16) |
                  ((uint32_t)row[offset + 3u] << 24);
    }
    {
        size_t bit_offset = sample_index * bits;
        unsigned shift = 8u - bits - (unsigned)(bit_offset & 7u);
        uint32_t mask = (1u << bits) - 1u;
        return (row[bit_offset >> 3] >> shift) & mask;
    }
}

/* Converts an IEEE half (16-bit) value to float. */
static double tiff_half_to_float(uint16_t half)
{
    uint32_t sign = (uint32_t)(half & 0x8000u) << 16u;
    uint32_t exponent = (half >> 10u) & 0x1Fu;
    uint32_t mantissa = half & 0x3FFu;
    uint32_t bits;
    float value;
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
    memcpy(&value, &bits, sizeof(value));
    return (double)value;
}

/* Reads one sample as a normalized 0..1 value, handling IEEE floats. */
static double tiff_read_unit(const uint8_t *row, size_t index,
                             const QwTiffImageInfo *info, int big_endian)
{
    if (!info->is_float) {
        double maximum;
        if (info->bits_per_sample == 32u) {
            maximum = 4294967295.0;
        } else if (info->bits_per_sample == 16u) {
            maximum = 65535.0;
        } else {
            maximum = (double)((1u << info->bits_per_sample) - 1u);
        }
        return (double)tiff_read_sample(row, index, info->bits_per_sample,
                                        big_endian) / maximum;
    }
    if (info->bits_per_sample == 16u) {
        size_t offset = index * 2u;
        uint16_t half = big_endian
            ? (uint16_t)(((uint16_t)row[offset] << 8) | row[offset + 1u])
            : (uint16_t)(((uint16_t)row[offset + 1u] << 8) | row[offset]);
        return tiff_half_to_float(half);
    }
    if (info->bits_per_sample == 32u) {
        size_t offset = index * 4u;
        uint32_t bits = big_endian
            ? ((uint32_t)row[offset] << 24) | ((uint32_t)row[offset + 1u] << 16) |
              ((uint32_t)row[offset + 2u] << 8) | row[offset + 3u]
            : (uint32_t)row[offset] | ((uint32_t)row[offset + 1u] << 8) |
              ((uint32_t)row[offset + 2u] << 16) |
              ((uint32_t)row[offset + 3u] << 24);
        float value;
        memcpy(&value, &bits, 4u);
        return (double)value;
    } else {
        size_t offset = index * 8u;
        uint64_t bits = 0u;
        int i;
        for (i = 0; i < 8; ++i) {
            uint64_t byte = row[offset + (size_t)i];
            bits |= big_endian ? (byte << (8 * (7 - i)))
                               : (byte << (8 * i));
        }
        {
            double value;
            memcpy(&value, &bits, 8u);
            return value;
        }
    }
}

static uint8_t tiff_unit_byte(double value)
{
    if (!(value == value) || value <= 0.0) return 0u;
    if (value >= 1.0) return 255u;
    return (uint8_t)(value * 255.0 + 0.5);
}

static uint8_t tiff_unit_sample(const uint8_t *row, const QwTiffImageInfo *info,
                                size_t pixel, size_t channel, int big_endian)
{
    return tiff_unit_byte(tiff_read_unit(
        row, pixel * info->samples_per_pixel + channel, info, big_endian));
}

static int tiff_color_map(const QwTiffFile *file,
                          const QwTiffImageInfo *info,
                          uint8_t **palette_out,
                          size_t *entries_out)
{
    size_t entries;
    uint8_t *palette;
    size_t index;
    if (info->photometric != TIFF_PHOTOMETRIC_PALETTE) {
        *palette_out = NULL;
        *entries_out = 0u;
        return 1;
    }
    entries = (size_t)1u << info->bits_per_sample;
    if (entries > SIZE_MAX / 3u) return 0;
    palette = (uint8_t *)malloc(entries * 3u);
    if (!palette) return 0;
    for (index = 0u; index < entries; ++index) {
        uint64_t red;
        uint64_t green;
        uint64_t blue;
        if (!tiff_field_item(file, info->color_map, index, &red) ||
            !tiff_field_item(file, info->color_map, entries + index, &green) ||
            !tiff_field_item(file, info->color_map, entries * 2u + index, &blue)) {
            free(palette);
            return 0;
        }
        palette[index * 3u] = (uint8_t)((red + 128u) / 257u);
        palette[index * 3u + 1u] = (uint8_t)((green + 128u) / 257u);
        palette[index * 3u + 2u] = (uint8_t)((blue + 128u) / 257u);
    }
    *palette_out = palette;
    *entries_out = entries;
    return 1;
}

static uint32_t tiff_orient_x(uint16_t orientation,
                              uint32_t x,
                              uint32_t y,
                              uint32_t width,
                              uint32_t height)
{
    switch (orientation) {
    case 2: case 3: return width - 1u - x;
    case 5: case 8: return y;
    case 6: case 7: return height - 1u - y;
    default: return x;
    }
}

static uint32_t tiff_orient_y(uint16_t orientation,
                              uint32_t x,
                              uint32_t y,
                              uint32_t width,
                              uint32_t height)
{
    switch (orientation) {
    case 3: case 4: return height - 1u - y;
    case 5: case 6: return x;
    case 7: case 8: return width - 1u - x;
    default: return y;
    }
}

static uint8_t tiff_composite_alpha(uint8_t color,
                                    uint8_t alpha,
                                    uint16_t extra_sample_type)
{
    uint32_t result;
    if (extra_sample_type == 2u) {
        result = (uint32_t)color + (255u - alpha);
    } else {
        result = ((uint32_t)color * alpha + 255u * (255u - alpha) + 127u) / 255u;
    }
    return (uint8_t)(result > 255u ? 255u : result);
}

static int tiff_decode_cmyk_jpeg(const QwTiffFile *file,
                                 const QwTiffImageInfo *info,
                                 QwPageImage *out)
{
    size_t strip_count;
    uint8_t *pixels;
    uint8_t *strip_rgb;
    uint32_t output_width;
    uint32_t output_height;
    size_t strip_index;
    size_t output_size;

    if (!info->strip_offsets || !info->strip_byte_counts) return 0;
    strip_count = ((size_t)info->height - 1u) / info->rows_per_strip + 1u;
    if (info->strip_offsets->count < strip_count ||
        info->strip_byte_counts->count < strip_count) {
        return QW_STATUS_ERR_FORMAT;
    }
    output_width = info->orientation >= 5u ? info->height : info->width;
    output_height = info->orientation >= 5u ? info->width : info->height;
    if ((size_t)output_width * 3u > SIZE_MAX / output_height) {
        return QW_STATUS_ERR_FORMAT;
    }
    output_size = (size_t)output_width * output_height * 3u;
    pixels = (uint8_t *)calloc(output_size ? output_size : 1u, 1u);
    strip_rgb = (uint8_t *)malloc((size_t)info->width * info->rows_per_strip *
                                  3u);
    if (!pixels || !strip_rgb) {
        free(pixels);
        free(strip_rgb);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (strip_index = 0u; strip_index < strip_count; ++strip_index) {
        uint64_t offset = 0u;
        uint64_t length = 0u;
        uint32_t first_row = (uint32_t)(strip_index * info->rows_per_strip);
        uint32_t rows = info->height - first_row;
        size_t strip_size;
        uint32_t y;
        if (rows > info->rows_per_strip) rows = info->rows_per_strip;
        if (!tiff_field_item(file, info->strip_offsets, strip_index, &offset) ||
            !tiff_field_item(file, info->strip_byte_counts, strip_index,
                             &length) ||
            offset > SIZE_MAX || length > SIZE_MAX ||
            !tiff_range_ok(file, offset, length)) {
            free(pixels);
            free(strip_rgb);
            return QW_STATUS_ERR_FORMAT;
        }
        strip_size = (size_t)info->width * rows * 3u;
        if (!tiff_decode_jpeg_strip(file->data + (size_t)offset,
                                    (size_t)length, file, info->jpeg_tables,
                                    info->width, rows, 3, strip_rgb,
                                    strip_size)) {
            free(pixels);
            free(strip_rgb);
            return QW_STATUS_ERR_DECODE;
        }
        for (y = 0u; y < rows; ++y) {
            uint32_t x;
            for (x = 0u; x < info->width; ++x) {
                uint32_t dx = tiff_orient_x(info->orientation, x,
                                            first_row + y, info->width,
                                            info->height);
                uint32_t dy = tiff_orient_y(info->orientation, x,
                                            first_row + y, info->width,
                                            info->height);
                size_t dst = ((size_t)dy * output_width + dx) * 3u;
                const uint8_t *src = strip_rgb + ((size_t)y * info->width + x) * 3u;
                pixels[dst] = src[0];
                pixels[dst + 1u] = src[1];
                pixels[dst + 2u] = src[2];
            }
        }
    }
    free(strip_rgb);
    out->data = pixels;
    out->size = output_size;
    out->kind = QW_PAGE_IMAGE_RGB24;
    out->width = output_width;
    out->height = output_height;
    return QW_STATUS_OK;
}

int qwimage_tiff_decode_page(const uint8_t *data,
                        size_t size,
                        size_t page_index,
                        QwPageImage *out)
{
    QwTiffFile file;
    QwTiffDirectory directory;
    QwTiffImageInfo info;
    uint8_t *raw = NULL;
    uint8_t *pixels = NULL;
    uint8_t *palette = NULL;
    size_t palette_entries = 0u;
    size_t strip_count;
    size_t strip_index;
    uint32_t output_width;
    uint32_t output_height;
    int rc;

    if (!data || !size || !out || page_index > UINT32_MAX) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    if (!tiff_parse_header(&file, data, size) ||
        !tiff_get_page_directory(&file, page_index, &directory)) {
        return QW_STATUS_ERR_DECODE;
    }
    rc = tiff_parse_image_info(&file, &directory, &info);
    if (rc != QW_STATUS_OK) return rc;
    if ((info.compression == TIFF_COMPRESSION_JPEG ||
         info.compression == TIFF_COMPRESSION_JPEG_OLD) &&
        info.photometric == TIFF_PHOTOMETRIC_SEPARATED &&
        info.samples_per_pixel == 4u && info.bits_per_sample == 8u &&
        !info.tiled) {
        return tiff_decode_cmyk_jpeg(&file, &info, out);
    }
    if (info.source_row_bytes > SIZE_MAX / info.height) {
        return QW_STATUS_ERR_FORMAT;
    }
    raw = (uint8_t *)calloc(info.source_row_bytes * info.height, 1u);
    if (!raw) return QW_STATUS_ERR_OUT_OF_MEMORY;
    if (!tiff_color_map(&file, &info, &palette, &palette_entries)) {
        free(raw);
        return info.photometric == TIFF_PHOTOMETRIC_PALETTE
                   ? QW_STATUS_ERR_OUT_OF_MEMORY : QW_STATUS_ERR_FORMAT;
    }
    if (info.tiled) {
        size_t across = ((size_t)info.width + info.tile_width - 1u) /
                        info.tile_width;
        size_t down = ((size_t)info.height + info.tile_length - 1u) /
                      info.tile_length;
        size_t tile_count = across * down;
        size_t tile_row_bytes =
            ((size_t)info.tile_width * info.samples_per_pixel *
                 info.bits_per_sample +
             7u) / 8u;
        size_t tile_size;
        uint8_t *tile;
        size_t ty;
        if (!across || !down || info.tile_offsets->count < tile_count ||
            info.tile_byte_counts->count < tile_count ||
            tile_row_bytes > SIZE_MAX / info.tile_length) {
            rc = QW_STATUS_ERR_FORMAT;
            goto cleanup;
        }
        tile_size = tile_row_bytes * info.tile_length;
        tile = (uint8_t *)malloc(tile_size ? tile_size : 1u);
        if (!tile) {
            rc = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto cleanup;
        }
        for (ty = 0u; ty < down; ++ty) {
            size_t tx;
            for (tx = 0u; tx < across; ++tx) {
                size_t tile_index = ty * across + tx;
                size_t tile_y = ty * info.tile_length;
                size_t tile_x = tx * info.tile_width;
                size_t copy_width = (size_t)info.width - tile_x;
                size_t row;
                if (copy_width > info.tile_width) copy_width = info.tile_width;
                rc = tiff_decode_block(
                    &file, &info, info.tile_offsets, info.tile_byte_counts,
                    (uint64_t)tile_index, info.tile_length, tile_row_bytes,
                    info.tile_width, tile, tile_size);
                if (rc != QW_STATUS_OK) {
                    free(tile);
                    goto cleanup;
                }
                for (row = 0u; row < info.tile_length; ++row) {
                    size_t dest_row = tile_y + row;
                    size_t dest_offset =
                        tile_x * info.samples_per_pixel *
                        (size_t)(info.bits_per_sample / 8u);
                    size_t row_bytes =
                        copy_width * info.samples_per_pixel *
                        (size_t)(info.bits_per_sample / 8u);
                    if (dest_row >= info.height) break;
                    memcpy(raw + dest_row * info.source_row_bytes +
                               dest_offset,
                           tile + row * tile_row_bytes, row_bytes);
                }
            }
        }
        free(tile);
    } else {
        if (info.strip_offsets->count != info.strip_byte_counts->count) {
            rc = QW_STATUS_ERR_FORMAT;
            goto cleanup;
        }
        strip_count = ((size_t)info.height - 1u) / info.rows_per_strip + 1u;
        if (info.strip_offsets->count < strip_count ||
            info.strip_byte_counts->count < strip_count) {
            rc = QW_STATUS_ERR_FORMAT;
            goto cleanup;
        }
        for (strip_index = 0u; strip_index < strip_count; ++strip_index) {
            uint32_t first_row = (uint32_t)(strip_index * info.rows_per_strip);
            uint32_t rows = info.height - first_row;
            size_t strip_size;
            if (rows > info.rows_per_strip) rows = info.rows_per_strip;
            if (info.source_row_bytes > SIZE_MAX / rows) {
                rc = QW_STATUS_ERR_FORMAT;
                goto cleanup;
            }
            strip_size = info.source_row_bytes * rows;
            rc = tiff_decode_strip(
                &file, &info, strip_index, rows,
                raw + (size_t)first_row * info.source_row_bytes, strip_size);
            if (rc != QW_STATUS_OK) goto cleanup;
        }
    }
    output_width = info.orientation >= 5u ? info.height : info.width;
    output_height = info.orientation >= 5u ? info.width : info.height;
    if (output_width > SIZE_MAX / (size_t)info.output_channels ||
        (size_t)output_width * info.output_channels > SIZE_MAX / output_height) {
        rc = QW_STATUS_ERR_FORMAT;
        goto cleanup;
    }
    pixels = (uint8_t *)malloc(info.output_size ? info.output_size : 1u);
    if (!pixels) {
        rc = QW_STATUS_ERR_OUT_OF_MEMORY;
        goto cleanup;
    }
    for (uint32_t y = 0u; y < info.height; ++y) {
        const uint8_t *row = raw + (size_t)y * info.source_row_bytes;
        for (uint32_t x = 0u; x < info.width; ++x) {
            size_t sample_base = (size_t)x * info.samples_per_pixel;
            uint32_t sample[5] = {0u, 0u, 0u, 0u, 0u};
            uint8_t color[3];
            uint8_t alpha = 255u;
            uint32_t dx = tiff_orient_x(info.orientation, x, y,
                                        info.width, info.height);
            uint32_t dy = tiff_orient_y(info.orientation, x, y,
                                        info.width, info.height);
            size_t dst = ((size_t)dy * output_width + dx) *
                         (size_t)info.output_channels;
            uint16_t channel;
            for (channel = 0u; channel < info.samples_per_pixel; ++channel) {
                sample[channel] = tiff_read_sample(
                    row, sample_base + channel, info.bits_per_sample,
                    file.big_endian);
            }
            if (info.extra_sample_type) {
                alpha = tiff_unit_sample(row, &info, x,
                                              info.base_samples,
                                              file.big_endian);
            }
            if (info.photometric == TIFF_PHOTOMETRIC_WHITE_IS_ZERO ||
                info.photometric == TIFF_PHOTOMETRIC_BLACK_IS_ZERO) {
                uint8_t gray = tiff_unit_sample(row, &info, x, 0,
                                                    file.big_endian);
                if (info.photometric == TIFF_PHOTOMETRIC_WHITE_IS_ZERO) {
                    gray = (uint8_t)(255u - gray);
                }
                if (info.extra_sample_type) {
                    gray = tiff_composite_alpha(gray, alpha, info.extra_sample_type);
                }
                pixels[dst] = gray;
            } else if (info.photometric == TIFF_PHOTOMETRIC_PALETTE) {
                size_t index = sample[0];
                if (index >= palette_entries) {
                    rc = QW_STATUS_ERR_FORMAT;
                    goto cleanup;
                }
                color[0] = palette[index * 3u];
                color[1] = palette[index * 3u + 1u];
                color[2] = palette[index * 3u + 2u];
                if (info.extra_sample_type) {
                    color[0] = tiff_composite_alpha(color[0], alpha, info.extra_sample_type);
                    color[1] = tiff_composite_alpha(color[1], alpha, info.extra_sample_type);
                    color[2] = tiff_composite_alpha(color[2], alpha, info.extra_sample_type);
                }
                memcpy(pixels + dst, color, 3u);
            } else if (info.photometric == TIFF_PHOTOMETRIC_YCBCR) {
                double luma = tiff_read_unit(row, sample_base, &info,
                                             file.big_endian);
                double cb = tiff_read_unit(row, sample_base + 1u, &info,
                                           file.big_endian) - 0.5;
                double cr = tiff_read_unit(row, sample_base + 2u, &info,
                                           file.big_endian) - 0.5;
                double red = luma + 1.402 * cr;
                double green = luma - 0.344136 * cb - 0.714136 * cr;
                double blue = luma + 1.772 * cb;
                if (red < 0.0) red = 0.0;
                if (red > 1.0) red = 1.0;
                if (green < 0.0) green = 0.0;
                if (green > 1.0) green = 1.0;
                if (blue < 0.0) blue = 0.0;
                if (blue > 1.0) blue = 1.0;
                color[0] = (uint8_t)(red * 255.0 + 0.5);
                color[1] = (uint8_t)(green * 255.0 + 0.5);
                color[2] = (uint8_t)(blue * 255.0 + 0.5);
                memcpy(pixels + dst, color, 3u);
            } else if (info.photometric == TIFF_PHOTOMETRIC_SEPARATED) {
                uint8_t cyan = tiff_unit_sample(row, &info, x, 0, file.big_endian);
                uint8_t magenta = tiff_unit_sample(row, &info, x, 1, file.big_endian);
                uint8_t yellow = tiff_unit_sample(row, &info, x, 2, file.big_endian);
                uint8_t black = tiff_unit_sample(row, &info, x, 3, file.big_endian);
                color[0] = (uint8_t)(((255u - cyan) * (255u - black)) / 255u);
                color[1] = (uint8_t)(((255u - magenta) * (255u - black)) / 255u);
                color[2] = (uint8_t)(((255u - yellow) * (255u - black)) / 255u);
                if (info.extra_sample_type) {
                    color[0] = tiff_composite_alpha(color[0], alpha, info.extra_sample_type);
                    color[1] = tiff_composite_alpha(color[1], alpha, info.extra_sample_type);
                    color[2] = tiff_composite_alpha(color[2], alpha, info.extra_sample_type);
                }
                memcpy(pixels + dst, color, 3u);
            } else {
                color[0] = tiff_unit_sample(row, &info, x, 0, file.big_endian);
                color[1] = tiff_unit_sample(row, &info, x, 1, file.big_endian);
                color[2] = tiff_unit_sample(row, &info, x, 2, file.big_endian);
                if (info.extra_sample_type) {
                    color[0] = tiff_composite_alpha(color[0], alpha, info.extra_sample_type);
                    color[1] = tiff_composite_alpha(color[1], alpha, info.extra_sample_type);
                    color[2] = tiff_composite_alpha(color[2], alpha, info.extra_sample_type);
                }
                memcpy(pixels + dst, color, 3u);
            }
        }
    }
    out->data = pixels;
    out->size = info.output_size;
    out->kind = info.output_channels == 1 ? QW_PAGE_IMAGE_GRAY8
                                          : QW_PAGE_IMAGE_RGB24;
    out->width = output_width;
    out->height = output_height;
    pixels = NULL;
    rc = QW_STATUS_OK;

cleanup:
    free(raw);
    free(palette);
    free(pixels);
    return rc;
}
