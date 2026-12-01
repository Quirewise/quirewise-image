#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint16_t wpg_read_u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8u));
}

static uint32_t wpg_read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8u) |
           ((uint32_t)bytes[2] << 16u) | ((uint32_t)bytes[3] << 24u);
}

int qwimage_wpg_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return data != NULL && size >= 16u && bytes[0] == 0xFFu &&
           bytes[1] == 'W' && bytes[2] == 'P' && bytes[3] == 'C';
}

/* Reads a WPG record length (1, 3 or 5 bytes) at *position. */
static int wpg_read_length(const uint8_t *bytes, size_t size,
                           size_t *position, size_t *out_length)
{
    uint8_t first;
    if (*position >= size) {
        return 0;
    }
    first = bytes[(*position)++];
    if (first != 0xFFu) {
        *out_length = first;
        return 1;
    }
    if (*position + 2u > size) {
        return 0;
    }
    {
        uint16_t word = wpg_read_u16(bytes + *position);
        *position += 2u;
        *out_length = (size_t)(word & 0x7FFFu);
        if (word & 0x8000u) {
            if (*position + 2u > size) {
                return 0;
            }
            *out_length = (*out_length << 16u) |
                          (size_t)wpg_read_u16(bytes + *position);
            *position += 2u;
        }
    }
    return 1;
}

int qwimage_wpg_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position;
    size_t data_offset;
    uint8_t palette[256 * 3];
    size_t palette_start = 0u;
    size_t palette_count = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t depth = 0u;
    const uint8_t *bitmap_data = NULL;
    size_t bitmap_size = 0u;

    if (!out_page || !qwimage_wpg_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (wpg_read_u16(bytes + 8u) >> 8u != 0x16u || bytes[10] != 1u) {
        return QW_STATUS_ERR_FORMAT;
    }
    data_offset = wpg_read_u32(bytes + 4u);
    if (data_offset < 16u || data_offset >= size) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(palette, 0, sizeof(palette));
    position = data_offset;
    while (position < size) {
        uint8_t record_type = bytes[position++];
        size_t length;
        if (!wpg_read_length(bytes, size, &position, &length)) {
            return QW_STATUS_ERR_FORMAT;
        }
        if (position + length > size) {
            return QW_STATUS_ERR_FORMAT;
        }
        if (record_type == 0x0Eu && length >= 4u) {
            size_t start = wpg_read_u16(bytes + position);
            size_t count = wpg_read_u16(bytes + position + 2u);
            size_t entries = (length - 4u) / 3u;
            size_t index;
            if (count > 256u) {
                count = 256u;
            }
            if (entries < count) {
                count = entries;
            }
            palette_start = start;
            palette_count = count;
            for (index = 0u; index < count; ++index) {
                size_t slot = start + index;
                if (slot >= 256u) {
                    break;
                }
                palette[slot * 3u] = bytes[position + 4u + index * 3u];
                palette[slot * 3u + 1u] = bytes[position + 4u + index * 3u + 1u];
                palette[slot * 3u + 2u] = bytes[position + 4u + index * 3u + 2u];
            }
        } else if (record_type == 0x0Bu && length >= 10u) {
            width = wpg_read_u16(bytes + position);
            height = wpg_read_u16(bytes + position + 2u);
            depth = wpg_read_u16(bytes + position + 4u);
            bitmap_data = bytes + position + 10u;
            bitmap_size = length - 10u;
        }
        position += length;
        if (record_type == 0x10u) {
            break;
        }
    }
    if (width == 0u || height == 0u ||
        (depth != 1u && depth != 4u && depth != 8u && depth != 24u) ||
        !qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (bitmap_data == NULL && depth != 24u) {
        return QW_STATUS_ERR_FORMAT;
    }
    {
        size_t pixel_count = (size_t)width * (size_t)height;
        size_t row_bytes = ((size_t)width * (size_t)depth + 7u) / 8u;
        size_t sample_bytes = row_bytes * (size_t)height;
        uint8_t *samples;
        uint8_t *rgb;
        size_t index;
        if (pixel_count > SIZE_MAX / 3u) {
            return QW_STATUS_ERR_FORMAT;
        }
        samples = (uint8_t *)malloc(sample_bytes ? sample_bytes : 1u);
        rgb = (uint8_t *)malloc(pixel_count * 3u);
        if (samples == NULL || rgb == NULL) {
            free(samples);
            free(rgb);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        /* RLE: a byte with the top bit set repeats the next byte; otherwise it
         * copies that many literal bytes. */
        {
            size_t source = 0u;
            size_t target = 0u;
            while (target < sample_bytes && source < bitmap_size) {
                uint8_t control = bitmap_data[source++];
                if (control & 0x80u) {
                    size_t count = (size_t)(control & 0x7Fu);
                    if (source >= bitmap_size) {
                        break;
                    }
                    {
                        uint8_t value = bitmap_data[source++];
                        while (count-- > 0u && target < sample_bytes) {
                            samples[target++] = value;
                        }
                    }
                } else {
                    size_t count = control;
                    if (source + count > bitmap_size) {
                        count = bitmap_size - source;
                    }
                    while (count-- > 0u && target < sample_bytes) {
                        samples[target++] = bitmap_data[source++];
                    }
                }
            }
            if (target < sample_bytes) {
                free(samples);
                free(rgb);
                return QW_STATUS_ERR_FORMAT;
            }
        }
        for (index = 0u; index < pixel_count; ++index) {
            size_t pixel = index;
            if (depth == 24u) {
                size_t offset = index * 3u;
                if (offset + 2u >= bitmap_size) {
                    free(samples);
                    free(rgb);
                    return QW_STATUS_ERR_FORMAT;
                }
                rgb[index * 3u] = bitmap_data[offset];
                rgb[index * 3u + 1u] = bitmap_data[offset + 1u];
                rgb[index * 3u + 2u] = bitmap_data[offset + 2u];
                continue;
            }
            {
                size_t bit_offset = pixel * (size_t)depth;
                size_t byte_index = bit_offset / 8u;
                unsigned shift;
                unsigned value;
                if (byte_index >= sample_bytes) {
                    free(samples);
                    free(rgb);
                    return QW_STATUS_ERR_FORMAT;
                }
                if (depth == 8u) {
                    value = samples[byte_index];
                } else if (depth == 4u) {
                    shift = (unsigned)(bit_offset % 8u);
                    value = (unsigned)((samples[byte_index] >>
                                        (8u - 4u - shift)) &
                                       0x0Fu);
                } else {
                    shift = (unsigned)(bit_offset % 8u);
                    value = (unsigned)((samples[byte_index] >>
                                        (8u - 1u - shift)) &
                                       0x01u);
                }
                {
                    size_t palette_index = 0u;
                    if (value < 256u && value >= palette_start &&
                        value - palette_start < palette_count) {
                        palette_index = value;
                    } else if (palette_start < 256u) {
                        palette_index = palette_start;
                    }
                    rgb[index * 3u] = palette[palette_index * 3u];
                    rgb[index * 3u + 1u] = palette[palette_index * 3u + 1u];
                    rgb[index * 3u + 2u] = palette[palette_index * 3u + 2u];
                }
            }
        }
        free(samples);
        out_page->data = rgb;
        out_page->size = pixel_count * 3u;
        out_page->kind = QW_PAGE_IMAGE_RGB24;
        out_page->width = width;
        out_page->height = height;
        return QW_STATUS_OK;
    }
}