#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int qwimage_pict_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    if (data == NULL || size < 528u) {
        return 0;
    }
    /* A version 2 PICT starts with a 512-byte preamble, a size word, the
     * frame, and then VersionOp / Version / HeaderOp. */
    if ((uint16_t)((bytes[522] << 8) | bytes[523]) != 0x0011u) {
        return 0;
    }
    if ((uint16_t)((bytes[524] << 8) | bytes[525]) != 0x02FFu) {
        return 0;
    }
    if ((uint16_t)((bytes[526] << 8) | bytes[527]) != 0x0C00u) {
        return 0;
    }
    return 1;
}

static uint16_t pict_read_u16(const uint8_t *bytes)
{
    return (uint16_t)((bytes[0] << 8) | bytes[1]);
}

static int pict_packbits(const uint8_t *source, size_t source_size,
                         uint8_t *destination, size_t destination_size)
{
    size_t input = 0u;
    size_t output = 0u;
    while (input < source_size) {
        int control = (int8_t)source[input++];
        if (control >= 0) {
            size_t count = (size_t)control + 1u;
            if (count > source_size - input ||
                count > destination_size - output) {
                return 0;
            }
            memcpy(destination + output, source + input, count);
            input += count;
            output += count;
        } else if (control != -128) {
            size_t count = (size_t)(1 - control);
            if (input >= source_size || count > destination_size - output) {
                return 0;
            }
            memset(destination + output, source[input], count);
            input += 1u;
            output += count;
        }
    }
    return output == destination_size;
}

int qwimage_pict_decode_page(const void *data, size_t size,
                             QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position;
    uint32_t width;
    uint32_t height;
    size_t pixel_count;
    uint8_t *rgb;
    uint8_t *row_buffer;
    size_t row;
    int found = 0;

    if (!out_page || !qwimage_pict_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    position = 522u;
    while (position + 2u <= size) {
        uint16_t opcode = pict_read_u16(bytes + position);
        position += 2u;
        if (opcode == 0x009Au || opcode == 0x0098u) {
            found = 1;
            break;
        }
        if (opcode == 0xFFFFu) {
            return QW_STATUS_ERR_FORMAT;
        }
        if (opcode == 0x0011u || opcode == 0x02FFu || opcode == 0x001Eu ||
            opcode == 0x0000u) {
            /* No payload. */
        } else if (opcode == 0x0C00u) {
            position += 24u;
        } else if (opcode == 0x0001u) {
            size_t region = pict_read_u16(bytes + position);
            if (region < 2u) {
                return QW_STATUS_ERR_FORMAT;
            }
            position += region;
        } else if (opcode == 0x0010u) {
            position += 2u;
        } else {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (position > size) {
            return QW_STATUS_ERR_FORMAT;
        }
    }
    if (!found) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    /* 50-byte PixMap; bounds are top, left, bottom, right. */
    if (position + 50u + 16u + 2u > size) {
        return QW_STATUS_ERR_FORMAT;
    }
    /* PixMap: baseAddr(4), rowBytes(2), then bounds(top,left,bottom,right). */
    width = (uint32_t)pict_read_u16(bytes + position + 12u) -
            (uint32_t)pict_read_u16(bytes + position + 8u);
    height = (uint32_t)pict_read_u16(bytes + position + 10u) -
             (uint32_t)pict_read_u16(bytes + position + 6u);
    position += 50u + 16u + 2u;
    if (width == 0u || height == 0u) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * (size_t)height;
    rgb = (uint8_t *)calloc(pixel_count * 3u, 1u);
    row_buffer = (uint8_t *)malloc((size_t)width * 3u);
    if (rgb == NULL || row_buffer == NULL) {
        free(rgb);
        free(row_buffer);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (row = 0u; row < height; ++row) {
        size_t row_length;
        size_t column;
        if (position >= size) {
            free(rgb);
            free(row_buffer);
            return QW_STATUS_ERR_FORMAT;
        }
        row_length = bytes[position++];
        if (row_length == 0u || position + row_length > size ||
            !pict_packbits(bytes + position, row_length, row_buffer,
                           (size_t)width * 3u)) {
            free(rgb);
            free(row_buffer);
            return QW_STATUS_ERR_FORMAT;
        }
        position += row_length;
        for (column = 0u; column < width; ++column) {
            rgb[((size_t)row * width + column) * 3u] = row_buffer[column];
            rgb[((size_t)row * width + column) * 3u + 1u] =
                row_buffer[width + column];
            rgb[((size_t)row * width + column) * 3u + 2u] =
                row_buffer[width * 2u + column];
        }
    }
    free(row_buffer);
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}