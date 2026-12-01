/* First-party Palm pixmap (PALM) decoder: 16-byte header (width, height and
 * row bytes as big-endian 16-bit values at offsets 2/4/6) followed by a 1-bit
 * MSB-first raster whose rows are padded to an even byte count. */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PALM_HEADER_SIZE 16u
#define PALM_MAX_PIXELS 20000000u

int qwimage_palm_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint32_t row_bytes;
    uint32_t expected_row;
    uint64_t expected_size;
    if (bytes == NULL || size < PALM_HEADER_SIZE) return 0;
    width = qwimage_read_u16_be(bytes);
    height = qwimage_read_u16_be(bytes + 2u);
    row_bytes = qwimage_read_u16_be(bytes + 4u);
    if (width == 0u || height == 0u || width > PALM_MAX_PIXELS ||
        height > PALM_MAX_PIXELS) {
        return 0;
    }
    expected_row = ((width + 7u) / 8u + 1u) & ~1u;
    if (row_bytes != expected_row) {
        /* 4-bit (16 colour) rasters use two pixels per byte. */
        uint32_t quarter_row = ((width + 1u) / 2u + 1u) & ~1u;
        if (row_bytes != quarter_row) {
            return 0;
        }
        expected_size = PALM_HEADER_SIZE + (uint64_t)row_bytes * height;
        return expected_size == size;
    }
    expected_size = PALM_HEADER_SIZE + (uint64_t)row_bytes * height;
    return expected_size == size;
}

int qwimage_palm_decode_page(const void *data, size_t size,
                             QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint32_t row_bytes;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;
    uint32_t y;

    if (!out_page || !qwimage_palm_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = qwimage_read_u16_be(bytes);
    height = qwimage_read_u16_be(bytes + 2u);
    row_bytes = qwimage_read_u16_be(bytes + 4u);
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    {
        /* 1-bit rows are padded to an even byte count; 4-bit rows use two
         * pixels per byte. */
        uint32_t one_bit_row = ((width + 7u) / 8u + 1u) & ~1u;
        int four_bit = row_bytes != one_bit_row;
        for (y = 0u; y < height; ++y) {
            const uint8_t *row =
                bytes + PALM_HEADER_SIZE + (size_t)y * row_bytes;
            uint32_t x;
            for (x = 0u; x < width; ++x) {
                uint8_t gray;
                if (four_bit) {
                    uint8_t byte = row[x >> 1];
                    uint8_t index = (x & 1u) ? (uint8_t)(byte & 0x0Fu)
                                             : (uint8_t)(byte >> 4);
                    gray = (uint8_t)(255u - (uint32_t)index * 17u);
                } else {
                    uint8_t black =
                        (uint8_t)((row[x >> 3] >> (7u - (x & 7u))) & 1u);
                    gray = black ? 0u : 255u;
                }
                {
                    size_t out = ((size_t)y * width + x) * 3u;
                    rgb[out] = gray;
                    rgb[out + 1u] = gray;
                    rgb[out + 2u] = gray;
                }
            }
        }
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}