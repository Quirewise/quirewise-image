#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int qwimage_pgx_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return data != NULL && size >= 12u && bytes[0] == 'P' && bytes[1] == 'G' &&
           bytes[2] == ' ';
}

/* Parses the PGX header: "PG ML + 8 24 16\n" (endianness, sign, depth,
 * width, height). Returns 1 on success and sets the data offset. */
static int pgx_parse_header(const uint8_t *bytes, size_t size,
                            size_t *out_offset, int *out_little_endian,
                            uint32_t *out_width, uint32_t *out_height,
                            uint32_t *out_depth)
{
    size_t position;
    int little_endian = 0;
    int negative = 0;
    uint32_t numbers[3] = {0u, 0u, 0u};
    int number_index = 0;
    if (size < 12u || bytes[0] != 'P' || bytes[1] != 'G') {
        return 0;
    }
    position = 2u;
    if (position >= size || bytes[position] != ' ') {
        return 0;
    }
    position++;
    if (position + 2u > size) {
        return 0;
    }
    if (bytes[position] == 'M' && bytes[position + 1u] == 'L') {
        little_endian = 0;
        position += 2u;
    } else if (bytes[position] == 'L' && bytes[position + 1u] == 'M') {
        little_endian = 1;
        position += 2u;
    } else {
        return 0;
    }
    if (position >= size || bytes[position] != ' ') {
        return 0;
    }
    position++;
    if (position >= size || (bytes[position] != '+' && bytes[position] != '-')) {
        return 0;
    }
    negative = bytes[position] == '-';
    position++;
    while (position < size) {
        uint8_t byte = bytes[position];
        if (byte == '\n') {
            position++;
            break;
        }
        if (byte == ' ' || byte == '\r' || byte == '\t') {
            position++;
            continue;
        }
        if (byte < '0' || byte > '9') {
            return 0;
        }
        if (number_index < 3) {
            if (numbers[number_index] > 100000u) {
                return 0;
            }
            numbers[number_index] = numbers[number_index] * 10u +
                                    (uint32_t)(byte - '0');
        }
        position++;
        if (position < size && bytes[position] == ' ' && number_index < 2) {
            number_index++;
        }
    }
    if (number_index < 2 || numbers[0] == 0u || numbers[1] == 0u) {
        return 0;
    }
    /* Header order is: bit depth, width, height. */
    *out_offset = position;
    *out_little_endian = little_endian;
    *out_depth = numbers[0];
    *out_width = numbers[1];
    *out_height = numbers[2] ? numbers[2] : numbers[1];
    (void)negative;
    return 1;
}

int qwimage_pgx_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t offset;
    int little_endian;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    size_t pixel_count;
    size_t row_bytes;
    size_t expected;
    uint8_t *rgb;
    size_t index;

    if (!out_page || !qwimage_pgx_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (!pgx_parse_header(bytes, size, &offset, &little_endian, &width, &height,
                          &depth)) {
        return QW_STATUS_ERR_FORMAT;
    }
    /* Only 8/16/32-bit PGX are decoded: ImageMagick's sub-byte PGX scaling
     * does not match a simple bit-replication rule, so 1/2/4-bit files are
     * reported as unsupported instead of being decoded approximately. */
    if (depth != 8u && depth != 16u && depth != 32u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * (size_t)height;
    row_bytes = ((size_t)width * (size_t)depth + 7u) / 8u;
    if (height > (SIZE_MAX - offset) / row_bytes) {
        return QW_STATUS_ERR_FORMAT;
    }
    expected = row_bytes * (size_t)height;
    if (size - offset < expected) {
        return QW_STATUS_ERR_FORMAT;
    }
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (index = 0u; index < pixel_count; ++index) {
        size_t row = index / width;
        size_t column = index % width;
        const uint8_t *line = bytes + offset + row * row_bytes;
        unsigned sample;
        if (depth == 8u) {
            sample = line[column];
        } else if (depth == 16u) {
            sample = little_endian
                         ? (unsigned)line[column * 2u] |
                               ((unsigned)line[column * 2u + 1u] << 8u)
                         : ((unsigned)line[column * 2u] << 8u) |
                               (unsigned)line[column * 2u + 1u];
            sample >>= 8u;
        } else if (depth == 32u) {
            sample = little_endian ? line[column * 4u + 3u]
                                   : line[column * 4u];
        } else {
            size_t bit = column * (size_t)depth;
            sample = (unsigned)((line[bit / 8u] >>
                                 (8u - depth - (unsigned)(bit % 8u))) &
                                ((1u << depth) - 1u));
            if (depth == 4u) {
                sample = sample * 17u;
            } else if (depth == 2u) {
                sample = sample * 85u;
            } else if (depth == 1u) {
                sample = sample * 255u;
            }
        }
        rgb[index * 3u] = (uint8_t)sample;
        rgb[index * 3u + 1u] = (uint8_t)sample;
        rgb[index * 3u + 2u] = (uint8_t)sample;
    }
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}