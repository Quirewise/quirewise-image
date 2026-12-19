#include "image_internal.h"

#include <math.h>
#include "../../core/byte_utils.h"

#include "quirewise/deflate/deflate.h"
#include "quirewise/types/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PSD_PSB_HEADER_SIZE 26u
#define PSD_PSB_MAX_PIXELS 20000000u

typedef struct QwPsImageHeader {
    uint32_t width;
    uint32_t height;
    uint32_t channels;
    uint32_t depth;
    uint32_t color_mode;
    uint32_t sample_bytes;
    uint32_t compression;
    size_t pixel_count;
    size_t composite_offset;
    size_t row_table_offset;
    size_t row_table_count;
    size_t row_length_size;
    size_t row_data_offset;
    size_t color_mode_data_offset;
    size_t color_mode_data_size;
} QwPsImageHeader;




static int ps_skip_section(const uint8_t *bytes,
                           size_t size,
                           size_t *position,
                           int is_64_bit)
{
    uint64_t length;
    size_t width = is_64_bit ? 8u : 4u;
    if (*position > size || width > size - *position) return 0;
    length = is_64_bit ? qwimage_read_u64_be(bytes + *position)
                       : qwimage_read_u32_be(bytes + *position);
    *position += width;
    if (length > SIZE_MAX || (size_t)length > size - *position) return 0;
    *position += (size_t)length;
    return 1;
}

static int ps_read_header(const void *data,
                          size_t size,
                          uint16_t expected_version,
                          QwPsImageHeader *header)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = PSD_PSB_HEADER_SIZE;
    uint16_t version;
    uint16_t depth;
    uint16_t color_mode;
    uint64_t pixels;
    if (!bytes || !header || size < PSD_PSB_HEADER_SIZE ||
        memcmp(bytes, "8BPS", 4u) != 0) {
        return 0;
    }
    memset(header, 0, sizeof(*header));
    version = qwimage_read_u16_be(bytes + 4u);
    header->channels = qwimage_read_u16_be(bytes + 12u);
    header->height = qwimage_read_u32_be(bytes + 14u);
    header->width = qwimage_read_u32_be(bytes + 18u);
    depth = qwimage_read_u16_be(bytes + 22u);
    color_mode = qwimage_read_u16_be(bytes + 24u);
    if (version != expected_version ||
        (color_mode == 3u
             ? (header->channels < 3u || header->channels > 4u)
             : (color_mode == 4u
                    ? (header->channels < 4u || header->channels > 5u)
                    : (color_mode == 9u
                           ? (header->channels < 3u || header->channels > 4u)
                           : (color_mode == 1u
                                  ? (header->channels < 1u ||
                                     header->channels > 2u)
                                  : (color_mode == 2u
                                  ? (header->channels != 1u)
                                  : (color_mode == 0u
                                         ? (header->channels != 1u ||
                                            depth != 1u)
                                         : 1)))))) ||
        (color_mode != 0u && color_mode != 1u && color_mode != 2u &&
         color_mode != 3u && color_mode != 4u && color_mode != 9u) ||
        (color_mode == 2u && header->channels != 1u) ||
        (color_mode != 0u && depth != 8u && depth != 16u) ||
        !header->width || !header->height) {
        return 0;
    }
    header->depth = depth;
    header->color_mode = color_mode;
    header->sample_bytes = depth == 1u ? 1u : depth / 8u;
    pixels = (uint64_t)header->width * header->height;
    if (!pixels || pixels > PSD_PSB_MAX_PIXELS || pixels > SIZE_MAX / 3u) return 0;
    header->pixel_count = (size_t)pixels;
    if (position > size || size - position < 4u) return 0;
    {
        uint64_t length = qwimage_read_u32_be(bytes + position);
        position += 4u;
        if (length > SIZE_MAX || (size_t)length > size - position) return 0;
        header->color_mode_data_offset = position;
        header->color_mode_data_size = (size_t)length;
        if (color_mode == 2u && header->color_mode_data_size < 768u) {
            return 0;
        }
        position += (size_t)length;
    }
    if (!ps_skip_section(bytes, size, &position, 0) ||
        !ps_skip_section(bytes, size, &position, version == 2u) ||
        position > size || size - position < 2u) {
        return 0;
    }
    header->composite_offset = position;
    header->compression = qwimage_read_u16_be(bytes + position);
    position += 2u;
    if (header->compression == 0u) {
        size_t expected;
        if (header->pixel_count > SIZE_MAX / header->channels ||
            header->pixel_count * header->channels >
                SIZE_MAX / header->sample_bytes) {
            return 0;
        }
        if (header->color_mode == 0u) {
            expected = (size_t)header->height *
                       (((size_t)header->width + 7u) / 8u) *
                       header->channels;
        } else {
            expected = header->pixel_count * header->channels *
                       header->sample_bytes;
        }
        return expected == size - position;
    }
    if (header->compression == 2u || header->compression == 3u) {
        /* Channel data are consecutive self-terminating zlib streams. */
        header->row_data_offset = position;
        return 1;
    }
    if (header->compression != 1u ||
        header->height > SIZE_MAX / header->channels) {
        return 0;
    }
    header->row_table_count = (size_t)header->height * header->channels;
    header->row_length_size = version == 2u ? 4u : 2u;
    if (header->row_table_count >
        (SIZE_MAX - position) / header->row_length_size) {
        return 0;
    }
    header->row_table_offset = position;
    header->row_data_offset =
        position + header->row_table_count * header->row_length_size;
if (header->row_data_offset > size) return 0;
    {
        size_t data_position = header->row_data_offset;
        for (size_t i = 0u; i < header->row_table_count; ++i) {
            const uint8_t *entry = bytes + header->row_table_offset +
                                   i * header->row_length_size;
            size_t row_length = header->row_length_size == 2u
                ? qwimage_read_u16_be(entry) : qwimage_read_u32_be(entry);
            if (!row_length || (size_t)row_length > size - data_position) {
                return 0;
            }
            data_position += row_length;
        }
        if (data_position != size) {
            return 0;
        }
        return 1;
    }
}

static int ps_image_signature(const void *data,
                              size_t size,
                              uint16_t version)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return bytes && size >= 6u && memcmp(bytes, "8BPS", 4u) == 0 &&
           qwimage_read_u16_be(bytes + 4u) == version;
}

int qwimage_psb_probe(const void *data, size_t size)
{
    return ps_image_signature(data, size, 2u);
}

int qwimage_psd_probe(const void *data, size_t size)
{
    return ps_image_signature(data, size, 1u);
}

static int ps_decode_packbits(const uint8_t *source,
                              size_t source_size,
                              uint8_t *destination,
                              size_t width)
{
    size_t input = 0u;
    size_t output = 0u;
    while (input < source_size) {
        uint8_t encoded_control = source[input++];
        int control = encoded_control < 0x80u
                          ? (int)encoded_control
                          : (int)encoded_control - 256;
        if (control >= 0) {
            size_t count = (size_t)control + 1u;
            if (count > source_size - input || count > width - output) return 0;
            memcpy(destination + output, source + input, count);
            input += count;
            output += count;
        } else if (control != -128) {
            size_t count = (size_t)(1 - control);
            uint8_t value;
            if (input >= source_size || count > width - output) return 0;
            value = source[input++];
            memset(destination + output, value, count);
            output += count;
        }
    }
    return output == width;
}

static int ps_get_row(const uint8_t *bytes,
                      const QwPsImageHeader *header,
                      size_t channel,
                      size_t row,
                      size_t *data_offset,
                      uint8_t *scratch,
                      const uint8_t **out_row)
{
    size_t row_bytes = header->color_mode == 0u
        ? ((size_t)header->width + 7u) / 8u
        : (size_t)header->width * header->sample_bytes;
    if (header->compression == 0u) {
        size_t row_index = channel * header->height + row;
        *out_row = bytes + header->composite_offset + 2u +
                   row_index * row_bytes;
        return 1;
    }
    {
        size_t table_index = channel * header->height + row;
        const uint8_t *entry = bytes + header->row_table_offset +
                               table_index * header->row_length_size;
        size_t row_length = header->row_length_size == 2u
            ? qwimage_read_u16_be(entry) : qwimage_read_u32_be(entry);
        const uint8_t *source = bytes + *data_offset;
        *data_offset += row_length;
        if (!ps_decode_packbits(source, row_length, scratch, row_bytes)) {
            return 0;
        }
        *out_row = scratch;
        return 1;
    }
}

/* --- Lab (PSD colour mode 9) to sRGB --- */

static uint8_t ps_lab_gamma(double value)
{
    if (value <= 0.0) return 0u;
    if (value >= 1.0) return 255u;
    if (value <= 0.0031308) {
        return (uint8_t)(value * 12.92 * 255.0 + 0.5);
    }
    return (uint8_t)((1.055 * pow(value, 1.0 / 2.4) - 0.055) * 255.0 + 0.5);
}

static double ps_lab_inverse(double t)
{
    double cube = t * t * t;
    return cube > 0.008856 ? cube : (t - 16.0 / 116.0) / 7.787;
}

/* PSD Lab uses the D50 white point; adapt to D65 with Bradford. */
static void ps_lab_to_rgb(double l, double a, double b, uint8_t out[3])
{
    static const double bradford[9] = {
        0.8951, 0.2664, -0.1614,
        -0.7502, 1.7135, 0.0367,
        0.0389, -0.0685, 1.0296
    };
    static const double inverse[9] = {
        0.9869929, -0.1470543, 0.1599627,
        0.4323053, 0.5183603, 0.0492912,
        -0.0085287, 0.0400428, 0.9684867
    };
    static const double white[3] = {0.9642, 1.0, 0.8249};
    static const double d65[3] = {0.95047, 1.0, 1.08883};
    double fy = (l + 16.0) / 116.0;
    double fx = fy + a / 500.0;
    double fz = fy - b / 200.0;
    double xyz[3];
    double src[3];
    double dst[3];
    double cone[3];
    double scale[3];
    double x;
    double y;
    double z;
    int row;
    xyz[0] = white[0] * ps_lab_inverse(fx);
    xyz[1] = white[1] * ps_lab_inverse(fy);
    xyz[2] = white[2] * ps_lab_inverse(fz);
    for (row = 0; row < 3; ++row) {
        src[row] = bradford[row * 3] * white[0] +
                   bradford[row * 3 + 1] * white[1] +
                   bradford[row * 3 + 2] * white[2];
        dst[row] = bradford[row * 3] * d65[0] +
                   bradford[row * 3 + 1] * d65[1] +
                   bradford[row * 3 + 2] * d65[2];
        cone[row] = bradford[row * 3] * xyz[0] +
                    bradford[row * 3 + 1] * xyz[1] +
                    bradford[row * 3 + 2] * xyz[2];
    }
    for (row = 0; row < 3; ++row) {
        scale[row] = src[row] != 0.0 ? dst[row] / src[row] : 1.0;
        cone[row] *= scale[row];
    }
    x = inverse[0] * cone[0] + inverse[1] * cone[1] + inverse[2] * cone[2];
    y = inverse[3] * cone[0] + inverse[4] * cone[1] + inverse[5] * cone[2];
    z = inverse[6] * cone[0] + inverse[7] * cone[1] + inverse[8] * cone[2];
    out[0] = ps_lab_gamma(3.2406 * x - 1.5372 * y - 0.4986 * z);
    out[1] = ps_lab_gamma(-0.9689 * x + 1.8758 * y + 0.0415 * z);
    out[2] = ps_lab_gamma(0.0557 * x - 0.2040 * y + 1.0570 * z);
}

static void ps_indexed_to_rgb(const QwPsImageHeader *header,
                              const uint8_t *bytes,
                              uint32_t index,
                              uint8_t out[3])
{
    /* PSD stores the indexed palette as three planes: 256 red, 256 green
     * and 256 blue entries. */
    const uint8_t *palette = bytes + header->color_mode_data_offset;
    if ((size_t)index >= 256u || header->color_mode_data_size < 768u) {
        out[0] = out[1] = out[2] = 0u;
        return;
    }
    out[0] = palette[index];
    out[1] = palette[256u + index];
    out[2] = palette[512u + index];
}

static int ps_decode_page(const void *data,
                          size_t size,
                          uint16_t version,
                          QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwPsImageHeader header;
    uint8_t *pixels = NULL;
    uint8_t *row_buffer = NULL;
    size_t output_size;
    size_t rle_data_offset;
    int rc = QW_STATUS_ERR_FORMAT;
if (!out_page || !ps_read_header(data, size, version, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(out_page, 0, sizeof(*out_page));
    output_size = header.pixel_count * 3u;
    pixels = (uint8_t *)malloc(output_size);
    if (!pixels) return QW_STATUS_ERR_OUT_OF_MEMORY;
    if (header.compression == 1u) {
        row_buffer = (uint8_t *)malloc((size_t)header.width *
                                       header.sample_bytes);
        if (!row_buffer) {
            rc = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto cleanup;
        }
    }
    rle_data_offset = header.row_data_offset;
    if (header.compression == 2u || header.compression == 3u) {
        size_t position = header.row_data_offset;
        size_t expected = header.pixel_count * header.sample_bytes;
        uint8_t *channel_data = (uint8_t *)malloc(expected);
        uint16_t *planes = (uint16_t *)malloc(header.pixel_count *
                                              (size_t)header.channels *
                                              sizeof(uint16_t));
        size_t base_channels =
            header.color_mode == 4u ? 4u
            : (header.color_mode == 1u ? 1u : 3u);
        size_t alpha_channel = header.channels > base_channels
                                   ? base_channels
                                   : SIZE_MAX;
        uint32_t maximum = header.sample_bytes == 2u ? 65535u : 255u;
        if (channel_data == NULL || planes == NULL) {
            free(channel_data);
            free(planes);
            rc = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto cleanup;
        }
        for (size_t channel = 0u; channel < header.channels; ++channel) {
            size_t end;
            int inflated = 0;
            for (end = position + 2u; end <= size; ++end) {
                if (end != size && bytes[end] != 0x78u) continue;
                if (qwdeflate_inflate_zlib(bytes + position,
                                           end - position, channel_data,
                                           expected) == QW_STATUS_OK) {
                    inflated = 1;
                    break;
                }
            }
            if (!inflated) {
                free(channel_data);
                free(planes);
                rc = QW_STATUS_ERR_FORMAT;
                goto cleanup;
            }
            if (header.compression == 3u) {
                size_t row_bytes = (size_t)header.width *
                                   header.sample_bytes;
                for (size_t row = 0u; row < header.height; ++row) {
                    uint8_t *line = channel_data + row * row_bytes;
                    for (size_t i = header.sample_bytes; i < row_bytes; ++i) {
                        line[i] = (uint8_t)(line[i] + line[i - header.sample_bytes]);
                    }
                }
            }
            for (size_t i = 0u; i < header.pixel_count; ++i) {
                uint32_t sample = channel_data[i * header.sample_bytes];
                if (header.sample_bytes == 2u) {
                    sample = (sample << 8u) |
                             channel_data[i * header.sample_bytes + 1u];
                }
                planes[channel * header.pixel_count + i] = (uint16_t)sample;
            }
            position = end;
        }
        free(channel_data);
        for (size_t pixel = 0u; pixel < header.pixel_count; ++pixel) {
            uint8_t red;
            uint8_t green;
            uint8_t blue;
            uint8_t alpha = 255u;
            if (header.color_mode == 2u) {
                uint8_t rgb[3];
                ps_indexed_to_rgb(&header, bytes, planes[pixel], rgb);
                red = rgb[0];
                green = rgb[1];
                blue = rgb[2];
            } else if (header.color_mode == 0u) {
                /* Bitmap mode stores 1 = black and 0 = white. */
                uint8_t gray = planes[pixel] ? 0u : 255u;
                red = green = blue = gray;
            } else if (header.color_mode == 1u) {
                uint8_t gray = (uint8_t)((planes[pixel] * 255u + maximum / 2u) /
                                         maximum);
                red = green = blue = gray;
            } else if (header.color_mode == 9u) {
                double l = (double)planes[pixel] * 100.0 / (double)maximum;
                double a_value =
                    (double)planes[header.pixel_count + pixel] * 255.0 /
                        (double)maximum - 128.0;
                double b_value =
                    (double)planes[2u * header.pixel_count + pixel] * 255.0 /
                        (double)maximum - 128.0;
                uint8_t rgb[3];
                ps_lab_to_rgb(l, a_value, b_value, rgb);
                red = rgb[0];
                green = rgb[1];
                blue = rgb[2];
            } else if (header.color_mode == 4u) {
                double r = (double)planes[pixel] / (double)maximum;
                double g = (double)planes[header.pixel_count + pixel] /
                           (double)maximum;
                double bl = (double)planes[2u * header.pixel_count + pixel] /
                            (double)maximum;
                uint8_t sample = (uint8_t)(r * 255.0 + 0.5);
                uint8_t sample_g = (uint8_t)(g * 255.0 + 0.5);
                uint8_t sample_b = (uint8_t)(bl * 255.0 + 0.5);
                red = sample;
                green = sample_g;
                blue = sample_b;
            } else {
                red = (uint8_t)((planes[pixel] * 255u + maximum / 2u) /
                                maximum);
                green = (uint8_t)((planes[header.pixel_count + pixel] * 255u +
                                   maximum / 2u) / maximum);
                blue = (uint8_t)((planes[2u * header.pixel_count + pixel] *
                                      255u + maximum / 2u) /
                                 maximum);
            }
            if (alpha_channel != SIZE_MAX) {
                alpha = (uint8_t)((planes[alpha_channel * header.pixel_count +
                                          pixel] * 255u + maximum / 2u) /
                                  maximum);
            }
            if (alpha != 255u) {
                red = (uint8_t)((red * alpha + 255u * (255u - alpha)) / 255u);
                green = (uint8_t)((green * alpha + 255u * (255u - alpha)) /
                                  255u);
                blue = (uint8_t)((blue * alpha + 255u * (255u - alpha)) /
                                 255u);
            }
            pixels[pixel * 3u] = red;
            pixels[pixel * 3u + 1u] = green;
            pixels[pixel * 3u + 2u] = blue;
        }
        free(planes);
        out_page->data = pixels;
        out_page->size = output_size;
        out_page->kind = QW_PAGE_IMAGE_RGB24;
        out_page->width = header.width;
        out_page->height = header.height;
        return QW_STATUS_OK;
    }
    {
        uint16_t *planes = (uint16_t *)malloc(header.pixel_count *
                                              (size_t)header.channels *
                                              sizeof(uint16_t));
        size_t base_channels =
            header.color_mode == 4u ? 4u
            : (header.color_mode == 1u ? 1u : 3u);
        size_t alpha_channel = header.channels > base_channels
                                   ? base_channels
                                   : SIZE_MAX;
        uint32_t maximum = header.sample_bytes == 2u ? 65535u : 255u;
        if (!planes) {
            rc = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto cleanup;
        }
        for (size_t channel = 0u; channel < header.channels; ++channel) {
            for (size_t y = 0u; y < header.height; ++y) {
                const uint8_t *row;
                if (!ps_get_row(bytes, &header, channel, y, &rle_data_offset,
                                row_buffer, &row)) {
                    free(planes);
                    goto cleanup;
                }
                for (size_t x = 0u; x < header.width; ++x) {
                    uint32_t sample;
                    if (header.color_mode == 0u) {
                        sample = (row[x >> 3] >> (7u - (x & 7u))) & 1u;
                    } else {
                        sample = row[x * header.sample_bytes];
                        if (header.sample_bytes == 2u) {
                            sample = (sample << 8u) |
                                     row[x * header.sample_bytes + 1u];
                        }
                    }
                    planes[channel * header.pixel_count +
                           y * header.width + x] = (uint16_t)sample;
                }
            }
        }
        for (size_t pixel = 0u; pixel < header.pixel_count; ++pixel) {
            uint8_t red;
            uint8_t green;
            uint8_t blue;
            uint8_t alpha = 255u;
            if (header.color_mode == 0u) {
                /* Bitmap mode: 0 bits are white, 1 bits are black. */
                uint8_t gray = planes[pixel] ? 0u : 255u;
                red = green = blue = gray;
            } else if (header.color_mode == 2u) {
                uint8_t rgb[3];
                ps_indexed_to_rgb(&header, bytes, planes[pixel], rgb);
                red = rgb[0];
                green = rgb[1];
                blue = rgb[2];
            } else if (header.color_mode == 1u) {
                uint8_t gray = (uint8_t)((planes[pixel] * 255u + maximum / 2u) /
                                         maximum);
                red = green = blue = gray;
            } else if (header.color_mode == 9u) {
                double l = (double)planes[pixel] * 100.0 / (double)maximum;
                double a_value =
                    (double)planes[header.pixel_count + pixel] * 255.0 /
                        (double)maximum - 128.0;
                double b_value =
                    (double)planes[2u * header.pixel_count + pixel] * 255.0 /
                        (double)maximum - 128.0;
                uint8_t lab_rgb[3];
                ps_lab_to_rgb(l, a_value, b_value, lab_rgb);
                red = lab_rgb[0];
                green = lab_rgb[1];
                blue = lab_rgb[2];
            } else if (header.color_mode == 4u) {
                /* Photoshop stores CMYK samples inverted (255 = no ink). */
                uint32_t cyan = (planes[pixel] * 255u + maximum / 2u) / maximum;
                uint32_t magenta = (planes[header.pixel_count + pixel] * 255u +
                                    maximum / 2u) / maximum;
                uint32_t yellow = (planes[2u * header.pixel_count + pixel] *
                                       255u + maximum / 2u) / maximum;
                uint32_t black = (planes[3u * header.pixel_count + pixel] *
                                      255u + maximum / 2u) / maximum;
                red = (uint8_t)((cyan * black) / 255u);
                green = (uint8_t)((magenta * black) / 255u);
                blue = (uint8_t)((yellow * black) / 255u);
            } else {
                red = (uint8_t)((planes[pixel] * 255u + maximum / 2u) / maximum);
                green = (uint8_t)((planes[header.pixel_count + pixel] * 255u +
                                   maximum / 2u) / maximum);
                blue = (uint8_t)((planes[2u * header.pixel_count + pixel] * 255u +
                                  maximum / 2u) / maximum);
            }
            if (alpha_channel != SIZE_MAX) {
                alpha = (uint8_t)((planes[alpha_channel * header.pixel_count +
                                          pixel] * 255u + maximum / 2u) /
                                  maximum);
            }
            pixels[pixel * 3u] =
                (uint8_t)((red * alpha + 255u * (255u - alpha) + 127u) / 255u);
            pixels[pixel * 3u + 1u] =
                (uint8_t)((green * alpha + 255u * (255u - alpha) + 127u) / 255u);
            pixels[pixel * 3u + 2u] =
                (uint8_t)((blue * alpha + 255u * (255u - alpha) + 127u) / 255u);
        }
        free(planes);
    }
    free(row_buffer);
    out_page->data = pixels;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = header.width;
    out_page->height = header.height;
    return QW_STATUS_OK;

cleanup:
    free(row_buffer);
    free(pixels);
    return rc;
}

/* Counts the layer records in the layer-and-mask section. The section is
 * skipped by the decoder, so this walks it separately: colour mode data,
 * image resources, then the layer info length and the signed layer count. */
int qwimage_psd_layer_count(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position;
    uint16_t version;
    uint64_t section_length;

    if (bytes == NULL || size < PSD_PSB_HEADER_SIZE + 4u ||
        memcmp(bytes, "8BPS", 4u) != 0) {
        return 0;
    }
    version = qwimage_read_u16_be(bytes + 4u);
    if (version != 1u && version != 2u) {
        return 0;
    }
    position = PSD_PSB_HEADER_SIZE;
    if (!ps_skip_section(bytes, size, &position, 0) ||
        !ps_skip_section(bytes, size, &position, 0)) {
        return 0;
    }
    if (position > size || size - position < (version == 2u ? 8u : 4u)) {
        return 0;
    }
    section_length = version == 2u ? qwimage_read_u64_be(bytes + position)
                                   : qwimage_read_u32_be(bytes + position);
    position += version == 2u ? 8u : 4u;
    if (section_length > SIZE_MAX || (size_t)section_length > size - position) {
        return 0;
    }
    if (section_length == 0u) {
        return 0; /* no layer records at all */
    }
    if (position > size || size - position < (version == 2u ? 8u : 4u)) {
        return 0;
    }
    position += version == 2u ? 8u : 4u; /* layer info length */
    if (position > size || size - position < 2u) {
        return 0;
    }
    {
        int16_t count = (int16_t)qwimage_read_u16_be(bytes + position);
        return count < 0 ? -count : count;
    }
}

/* Reads the bounds and channel count of one layer record. The records follow
 * the layer count: 16 bytes of bounds, a channel count, then one 6-byte
 * descriptor per channel, the blend fields and the variable extra data. */
int qwimage_psd_layer_bounds(const void *data, size_t size, size_t index,
                             int32_t *top, int32_t *left, int32_t *bottom,
                             int32_t *right, uint16_t *channels)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position;
    uint16_t version;
    uint64_t section_length;
    int16_t count;

    if (bytes == NULL || size < PSD_PSB_HEADER_SIZE + 4u ||
        memcmp(bytes, "8BPS", 4u) != 0) {
        return 0;
    }
    version = qwimage_read_u16_be(bytes + 4u);
    if (version != 1u && version != 2u) {
        return 0;
    }
    position = PSD_PSB_HEADER_SIZE;
    if (!ps_skip_section(bytes, size, &position, 0) ||
        !ps_skip_section(bytes, size, &position, 0)) {
        return 0;
    }
    if (position > size || size - position < (version == 2u ? 8u : 4u)) {
        return 0;
    }
    section_length = version == 2u ? qwimage_read_u64_be(bytes + position)
                                   : qwimage_read_u32_be(bytes + position);
    position += version == 2u ? 8u : 4u;
    if (section_length > SIZE_MAX || (size_t)section_length > size - position) {
        return 0;
    }
    if (section_length == 0u) {
        return 0; /* no layer records at all */
    }
    if (position > size || size - position < (version == 2u ? 8u : 4u)) {
        return 0;
    }
    position += version == 2u ? 8u : 4u; /* layer info length */
    if (position > size || size - position < 2u) {
        return 0;
    }
    count = (int16_t)qwimage_read_u16_be(bytes + position);
    if (count < 0) {
        count = (int16_t)-count;
    }
    position += 2u;
    if (index >= (size_t)count) {
        return 0;
    }
    {
        size_t layer;
        size_t descriptor_size = version == 2u ? 10u : 6u;
        for (layer = 0u; layer < index; ++layer) {
            uint16_t layer_channels;
            uint32_t extra;
            if (position > size || size - position < 18u) {
                return 0;
            }
            layer_channels = qwimage_read_u16_be(bytes + position + 16u);
            if (layer_channels > 64u) {
                return 0;
            }
            if ((size_t)layer_channels >
                (size - position - 18u) / descriptor_size) {
                return 0;
            }
            position += 18u + (size_t)layer_channels * descriptor_size;
            if (position > size || size - position < 16u) {
                return 0;
            }
            extra = qwimage_read_u32_be(bytes + position + 12u);
            position += 16u;
            if ((size_t)extra > size - position) {
                return 0;
            }
            position += (size_t)extra;
        }
    }
    if (position > size || size - position < 18u) {
        return 0;
    }
    if (top != NULL) {
        *top = (int32_t)qwimage_read_u32_be(bytes + position);
    }
    if (left != NULL) {
        *left = (int32_t)qwimage_read_u32_be(bytes + position + 4u);
    }
    if (bottom != NULL) {
        *bottom = (int32_t)qwimage_read_u32_be(bytes + position + 8u);
    }
    if (right != NULL) {
        *right = (int32_t)qwimage_read_u32_be(bytes + position + 12u);
    }
    if (channels != NULL) {
        *channels = qwimage_read_u16_be(bytes + position + 16u);
    }
    return 1;
}

/* Returns the id, byte length and file offset of one channel of one layer.
 *
 * The channel data blocks follow all layer records, in record order. The walk
 * therefore runs twice: once to find where the data section starts, and once
 * to add up the block lengths of the channels that precede the requested one. */
int qwimage_psd_layer_channel(const void *data, size_t size, size_t layer,
                              size_t channel, int16_t *channel_id,
                              uint32_t *byte_length, size_t *data_offset)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position;
    size_t records_start;
    size_t data_start;
    uint16_t version;
    uint64_t section_length;
    int16_t layer_count;
    int16_t count;
    size_t index;
    size_t descriptor_size;

    if (bytes == NULL || size < PSD_PSB_HEADER_SIZE + 4u ||
        memcmp(bytes, "8BPS", 4u) != 0) {
        return 0;
    }
    version = qwimage_read_u16_be(bytes + 4u);
    if (version != 1u && version != 2u) {
        return 0;
    }
    position = PSD_PSB_HEADER_SIZE;
    if (!ps_skip_section(bytes, size, &position, 0) ||
        !ps_skip_section(bytes, size, &position, 0)) {
        return 0;
    }
    if (position > size || size - position < (version == 2u ? 8u : 4u)) {
        return 0;
    }
    section_length = version == 2u ? qwimage_read_u64_be(bytes + position)
                                   : qwimage_read_u32_be(bytes + position);
    position += version == 2u ? 8u : 4u;
    if (section_length > SIZE_MAX || (size_t)section_length > size - position) {
        return 0;
    }
    if (section_length == 0u) {
        return 0; /* no layer records at all */
    }
    if (position >= size || size - position < (version == 2u ? 8u : 4u) + 2u) {
        return 0;
    }
    position += version == 2u ? 8u : 4u; /* layer info length */
    layer_count = (int16_t)qwimage_read_u16_be(bytes + position);
    if (layer_count < 0) {
        layer_count = (int16_t)-layer_count;
    }
    position += 2u;
    records_start = position;
    descriptor_size = version == 2u ? 10u : 6u;

    /* Pass one: skip every record to find the channel data section. */
    for (index = 0u; index < (size_t)layer_count; ++index) {
        uint16_t layer_channels;
        uint32_t extra;
        if (position > size || size - position < 18u) {
            return 0;
        }
        layer_channels = qwimage_read_u16_be(bytes + position + 16u);
        if (layer_channels > 64u ||
            (size_t)layer_channels >
                (size - position - 18u) / descriptor_size) {
            return 0;
        }
        position += 18u + (size_t)layer_channels * descriptor_size;
        if (position > size || size - position < 16u) {
            return 0;
        }
        extra = qwimage_read_u32_be(bytes + position + 12u);
        position += 16u;
        if ((size_t)extra > size - position) {
            return 0;
        }
        position += (size_t)extra;
    }
    data_start = position;

    /* Pass two: walk the channels in order and stop at the requested one. */
    position = records_start;
    for (index = 0u; index < (size_t)layer_count; ++index) {
        uint16_t layer_channels;
        uint32_t extra;
        uint16_t channel_index;
        if (position > size || size - position < 18u) {
            return 0;
        }
        layer_channels = qwimage_read_u16_be(bytes + position + 16u);
        for (channel_index = 0u;
             channel_index < layer_channels &&
             (data_start - 0u) <= size;
             ++channel_index) {
            size_t descriptor =
                position + 18u + (size_t)channel_index * descriptor_size;
            int16_t id;
            uint32_t length;
            if (descriptor + descriptor_size > size) {
                return 0;
            }
            id = (int16_t)qwimage_read_u16_be(bytes + descriptor);
            if (version == 2u) {
                uint64_t length64 = qwimage_read_u64_be(bytes + descriptor + 2u);
                if (length64 > UINT32_MAX) {
                    return 0;
                }
                length = (uint32_t)length64;
            } else {
                length = qwimage_read_u32_be(bytes + descriptor + 2u);
            }
            if (index == layer && channel_index == channel) {
                if (channel_id != NULL) {
                    *channel_id = id;
                }
                if (byte_length != NULL) {
                    *byte_length = length;
                }
                if (data_offset != NULL) {
                    *data_offset = data_start;
                }
                return 1;
            }
            if ((size_t)length > size - data_start) {
                return 0;
            }
            data_start += (size_t)length;
        }
        position += 18u + (size_t)layer_channels * descriptor_size;
        if (position > size || size - position < 16u) {
            return 0;
        }
        extra = qwimage_read_u32_be(bytes + position + 12u);
        position += 16u;
        if ((size_t)extra > size - position) {
            return 0;
        }
        position += (size_t)extra;
    }
    count = layer_count;
    (void)count;
    return 0;
}

/* Decodes a channel block: a 2-byte compression tag followed either by raw
 * rows or by a row-length table and PackBits rows. `out` receives
 * width*height bytes. Every read is bounds checked against the block. */
int qwimage_psd_decode_channel(const void *data, size_t size, size_t offset,
                               size_t length, uint32_t width, uint32_t height,
                               uint8_t *out)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t block_end;
    uint16_t compression;
    uint32_t y;

    if (bytes == NULL || out == NULL || width == 0u || height == 0u ||
        length < 2u || offset > size || length > size - offset) {
        return 0;
    }
    block_end = offset + length;
    compression = qwimage_read_u16_be(bytes + offset);
    if (compression == 0u) {
        if (block_end - (offset + 2u) < (size_t)width * height) {
            return 0;
        }
        memcpy(out, bytes + offset + 2u, (size_t)width * height);
        return 1;
    }
    if (compression != 1u) {
        return 0;
    }
    {
        size_t table = offset + 2u;
        size_t rows = table + (size_t)height * 2u;
        if (rows > block_end) {
            return 0;
        }
        for (y = 0u; y < height; ++y) {
            size_t row_length = qwimage_read_u16_be(bytes + table + y * 2u);
            size_t source = rows;
            size_t produced = 0u;
            if (row_length > block_end - rows) {
                return 0;
            }
            while (produced < width && source < rows + row_length) {
                int8_t control = (int8_t)bytes[source++];
                if (control >= 0) {
                    size_t count = (size_t)control + 1u;
                    if (count > rows + row_length - source) {
                        return 0;
                    }
                    while (count-- > 0u) {
                        if (produced < width) {
                            out[(size_t)y * width + produced] = bytes[source];
                        }
                        produced++;
                        source++;
                    }
                } else if (control != -128) {
                    size_t count = (size_t)(1 - (int)control);
                    uint8_t value;
                    if (source >= rows + row_length) {
                        return 0;
                    }
                    value = bytes[source++];
                    while (count-- > 0u) {
                        if (produced < width) {
                            out[(size_t)y * width + produced] = value;
                        }
                        produced++;
                    }
                }
            }
            rows += row_length;
        }
    }
    return 1;
}

/* Decodes one layer channel block into its native sample bytes. PSD layer
 * row lengths are 16-bit; PSB uses 32-bit row lengths and 64-bit channel
 * lengths (the latter are resolved by qwimage_psd_layer_channel). ZIP data
 * are self-contained zlib streams whose inflated size is the full channel
 * plane; prediction is applied per byte plane within each row. */
static int ps_decode_layer_plane(const uint8_t *bytes,
                                 size_t size,
                                 uint16_t version,
                                 size_t offset,
                                 size_t length,
                                 uint32_t width,
                                 uint32_t height,
                                 size_t sample_bytes,
                                 uint8_t *destination)
{
    size_t block_end;
    size_t row_bytes;
    size_t expected;
    uint16_t compression;

    if (bytes == NULL || destination == NULL || width == 0u ||
        height == 0u || sample_bytes == 0u || offset > size ||
        length < 2u || length > size - offset) {
        return 0;
    }
    block_end = offset + length;
    row_bytes = (size_t)width * sample_bytes;
    expected = row_bytes * (size_t)height;
    compression = qwimage_read_u16_be(bytes + offset);
    if (compression == 0u) {
        if (length - 2u < expected) {
            return 0;
        }
        memcpy(destination, bytes + offset + 2u, expected);
        return 1;
    }
    if (compression == 1u) {
        size_t row_length_size = version == 2u ? 4u : 2u;
        size_t table = offset + 2u;
        size_t data;
        uint32_t row;
        if ((size_t)height > (SIZE_MAX - table) / row_length_size) {
            return 0;
        }
        data = table + (size_t)height * row_length_size;
        if (data > block_end) {
            return 0;
        }
        for (row = 0u; row < height; ++row) {
            const uint8_t *entry = bytes + table + (size_t)row * row_length_size;
            size_t row_length = row_length_size == 2u
                ? qwimage_read_u16_be(entry)
                : qwimage_read_u32_be(entry);
            if (row_length > block_end - data ||
                !ps_decode_packbits(bytes + data, row_length,
                                    destination + (size_t)row * row_bytes,
                                    row_bytes)) {
                return 0;
            }
            data += row_length;
        }
        return 1;
    }
    if (compression == 2u || compression == 3u) {
        if (qwdeflate_inflate_zlib(bytes + offset + 2u, length - 2u,
                                   destination, expected) != QW_STATUS_OK) {
            return 0;
        }
        if (compression == 3u) {
            uint32_t row;
            for (row = 0u; row < height; ++row) {
                uint8_t *line = destination + (size_t)row * row_bytes;
                size_t i;
                for (i = sample_bytes; i < row_bytes; ++i) {
                    line[i] = (uint8_t)(line[i] + line[i - sample_bytes]);
                }
            }
        }
        return 1;
    }
    return 0;
}

/* Bitmap layers store one packed bit per pixel in each row. Expand the
 * decoded packed rows into one byte per pixel so the RGB24 layer path can
 * apply the same 1 = black, 0 = white bitmap rule as the composite. */
static int ps_decode_bitmap_layer_plane(const uint8_t *bytes,
                                        size_t size,
                                        uint16_t version,
                                        size_t offset,
                                        size_t length,
                                        uint32_t width,
                                        uint32_t height,
                                        uint8_t *destination)
{
    size_t row_bytes;
    size_t packed_size;
    size_t block_end;
    uint8_t *packed;
    uint16_t compression;
    int ok = 0;

    if (bytes == NULL || destination == NULL || width == 0u ||
        height == 0u || offset > size || length < 2u ||
        length > size - offset) {
        return 0;
    }
    row_bytes = ((size_t)width + 7u) / 8u;
    if ((size_t)height > SIZE_MAX / row_bytes) {
        return 0;
    }
    packed_size = row_bytes * (size_t)height;
    packed = (uint8_t *)malloc(packed_size ? packed_size : 1u);
    if (packed == NULL) {
        return 0;
    }
    block_end = offset + length;
    compression = qwimage_read_u16_be(bytes + offset);
    if (compression == 0u) {
        if (length - 2u >= packed_size) {
            memcpy(packed, bytes + offset + 2u, packed_size);
            ok = 1;
        }
    } else if (compression == 1u) {
        size_t row_length_size = version == 2u ? 4u : 2u;
        size_t table = offset + 2u;
        size_t data;
        uint32_t row;
        if ((size_t)height <= (SIZE_MAX - table) / row_length_size) {
            data = table + (size_t)height * row_length_size;
            if (data <= block_end) {
                ok = 1;
                for (row = 0u; row < height; ++row) {
                    const uint8_t *entry =
                        bytes + table + (size_t)row * row_length_size;
                    size_t row_length = row_length_size == 2u
                        ? qwimage_read_u16_be(entry)
                        : qwimage_read_u32_be(entry);
                    if (row_length > block_end - data ||
                        !ps_decode_packbits(bytes + data, row_length,
                                            packed + (size_t)row * row_bytes,
                                            row_bytes)) {
                        ok = 0;
                        break;
                    }
                    data += row_length;
                }
            }
        }
    } else if (compression == 2u || compression == 3u) {
        if (qwdeflate_inflate_zlib(bytes + offset + 2u, length - 2u,
                                   packed, packed_size) == QW_STATUS_OK) {
            if (compression == 3u) {
                uint32_t row;
                for (row = 0u; row < height; ++row) {
                    uint8_t *line = packed + (size_t)row * row_bytes;
                    size_t i;
                    for (i = 1u; i < row_bytes; ++i) {
                        line[i] = (uint8_t)(line[i] + line[i - 1u]);
                    }
                }
            }
            ok = 1;
        }
    }
    if (ok) {
        uint32_t y;
        for (y = 0u; y < height; ++y) {
            const uint8_t *row = packed + (size_t)y * row_bytes;
            uint32_t x;
            for (x = 0u; x < width; ++x) {
                destination[(size_t)y * width + x] =
                    (uint8_t)((row[x >> 3u] >> (7u - (x & 7u))) & 1u);
            }
        }
    }
    free(packed);
    return ok;
}

/* Composites one layer into an RGB24 image of its bounding box. Both the
 * PSD and PSB layer layouts are supported, including 16-bit samples and
 * raw, PackBits, ZIP, and ZIP-with-prediction channel blocks. */
int qwimage_psd_decode_layer(const void *data, size_t size, size_t index,
                             QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    int32_t top = 0;
    int32_t left = 0;
    int32_t bottom = 0;
    int32_t right = 0;
    uint32_t width;
    uint32_t height;
    size_t pixel_count;
    size_t sample_bytes;
    size_t plane_size;
    uint16_t version;
    uint16_t depth;
    uint16_t channel_count = 0u;
    uint8_t *planes[3] = {NULL, NULL, NULL};
    int have[3] = {0, 0, 0};
    uint8_t *rgb;
    size_t slot;
    int rc = QW_STATUS_ERR_FORMAT;

    if (out_page == NULL ||
        bytes == NULL || size < PSD_PSB_HEADER_SIZE ||
        memcmp(bytes, "8BPS", 4u) != 0 ||
        !qwimage_psd_layer_bounds(data, size, index, &top, &left, &bottom,
                                  &right, &channel_count)) {
        return QW_STATUS_ERR_FORMAT;
    }
    version = qwimage_read_u16_be(bytes + 4u);
    depth = qwimage_read_u16_be(bytes + 22u);
    if ((version != 1u && version != 2u) ||
        (depth != 1u && depth != 8u && depth != 16u)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (bottom <= top || right <= left) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = (uint32_t)(right - left);
    height = (uint32_t)(bottom - top);
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    /* Layer channel blocks for bitmap documents are byte-expanded in the
     * existing PSD path, so depth 1 keeps the historical one-byte mapping. */
    sample_bytes = depth == 16u ? 2u : 1u;
    pixel_count = (size_t)width * height;
    plane_size = pixel_count * sample_bytes;
    for (slot = 0u; slot < (size_t)channel_count && slot < 8u; ++slot) {
        int16_t id = 0;
        uint32_t length = 0u;
        size_t offset = 0u;
        if (!qwimage_psd_layer_channel(data, size, index, slot, &id, &length,
                                       &offset)) {
            rc = QW_STATUS_ERR_FORMAT;
            goto cleanup_planes;
        }
        if (id < 0 || id > 2 || have[id]) {
            continue;
        }
        planes[id] = (uint8_t *)malloc(plane_size);
        if (planes[id] == NULL) {
            rc = QW_STATUS_ERR_OUT_OF_MEMORY;
            goto cleanup_planes;
        }
        if (depth == 1u) {
            if (!ps_decode_bitmap_layer_plane(
                    bytes, size, version, offset, (size_t)length, width,
                    height, planes[id])) {
                rc = QW_STATUS_ERR_FORMAT;
                goto cleanup_planes;
            }
        } else {
            if (!ps_decode_layer_plane(bytes, size, version, offset,
                                       (size_t)length, width, height,
                                       sample_bytes, planes[id])) {
                rc = QW_STATUS_ERR_FORMAT;
                goto cleanup_planes;
            }
        }
        have[id] = 1;
    }
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        rc = QW_STATUS_ERR_OUT_OF_MEMORY;
        goto cleanup_planes;
    }
    {
        size_t pixel;
        for (pixel = 0u; pixel < pixel_count; ++pixel) {
            size_t channel;
            if (depth == 1u) {
                uint8_t gray = have[0]
                    ? (planes[0][pixel] != 0u ? 0u : 255u)
                    : 0u;
                rgb[pixel * 3u] = gray;
                rgb[pixel * 3u + 1u] = gray;
                rgb[pixel * 3u + 2u] = gray;
                continue;
            }
            for (channel = 0u; channel < 3u; ++channel) {
                uint32_t sample;
                if (!have[channel]) {
                    rgb[pixel * 3u + channel] = 0u;
                    continue;
                }
                if (sample_bytes == 2u) {
                    const uint8_t *entry =
                        planes[channel] + pixel * sample_bytes;
                    sample = ((uint32_t)entry[0] << 8u) | entry[1];
                } else {
                    sample = planes[channel][pixel];
                }
                rgb[pixel * 3u + channel] =
                    (uint8_t)((sample * 255u +
                               (sample_bytes == 2u ? 32767u : 127u)) /
                              (sample_bytes == 2u ? 65535u : 255u));
            }
        }
    }
    free(planes[0]);
    free(planes[1]);
    free(planes[2]);
    memset(out_page, 0, sizeof(*out_page));
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    return QW_STATUS_OK;

cleanup_planes:
    free(planes[0]);
    free(planes[1]);
    free(planes[2]);
    return rc;
}

int qwimage_psd_decode_page(const void *data, size_t size, QwPageImage *out_page)
{
    return ps_decode_page(data, size, 1u, out_page);
}

int qwimage_psb_decode_page(const void *data, size_t size, QwPageImage *out_page)
{
    return ps_decode_page(data, size, 2u, out_page);
}
