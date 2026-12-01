/* First-party Sun raster (RAS) decoder: monochrome (1-bit), indexed (8-bit
 * with a Sun colour map) and direct 24-bit pixmaps. */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RAS_HEADER_SIZE 32u
#define RAS_MAGIC UINT32_C(0x59a66a95)
#define RAS_MAX_PIXELS 20000000u

typedef struct QwRasHeader {
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t map_type;
    uint32_t map_length;
    size_t row_bytes;
    size_t pixel_count;
    size_t data_size;
    size_t data_offset;
} QwRasHeader;

static int ras_read_header(const void *data, size_t size, QwRasHeader *header)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t declared_length;
    uint64_t pixels;
    uint64_t row_bits;
    uint64_t row_bytes;
    if (!bytes || !header || size < RAS_HEADER_SIZE ||
        qwimage_read_u32_be(bytes) != RAS_MAGIC) {
        return 0;
    }
    header->width = qwimage_read_u32_be(bytes + 4u);
    header->height = qwimage_read_u32_be(bytes + 8u);
    header->depth = qwimage_read_u32_be(bytes + 12u);
    declared_length = qwimage_read_u32_be(bytes + 16u);
    header->map_type = qwimage_read_u32_be(bytes + 24u);
    header->map_length = qwimage_read_u32_be(bytes + 28u);
    pixels = (uint64_t)header->width * header->height;
    row_bits = (uint64_t)header->width * header->depth;
    row_bytes = ((row_bits + 15u) / 16u) * 2u;
    if (!header->width || !header->height ||
        (header->depth != 1u && header->depth != 8u &&
         header->depth != 24u) ||
        (qwimage_read_u32_be(bytes + 20u) != 1u &&
         qwimage_read_u32_be(bytes + 20u) != 3u) ||
        pixels == 0u || pixels > RAS_MAX_PIXELS || pixels > SIZE_MAX / 3u ||
        row_bytes > SIZE_MAX || row_bytes * header->height > SIZE_MAX) {
        return 0;
    }
    if (header->depth == 24u) {
        if (header->map_type != 0u || header->map_length != 0u) return 0;
    } else if (header->depth == 8u) {
        if (header->map_length % 3u != 0u || header->map_length > 768u) {
            return 0;
        }
    } else if (header->map_length != 0u) {
        return 0;
    }
    header->pixel_count = (size_t)pixels;
    header->row_bytes = (size_t)row_bytes;
    header->data_size = header->row_bytes * header->height;
    header->data_offset = RAS_HEADER_SIZE + header->map_length;
    return declared_length == header->data_size &&
           header->data_offset <= size &&
           size == header->data_offset + header->data_size;
}

int qwimage_ras_probe(const void *data, size_t size)
{
    QwRasHeader header;
    return ras_read_header(data, size, &header);
}

int qwimage_ras_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwRasHeader header;
    uint8_t *pixels;
    size_t output_size;
    size_t y;
    if (!out_page || !ras_read_header(data, size, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(out_page, 0, sizeof(*out_page));
    output_size = header.pixel_count * 3u;
    pixels = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (!pixels) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (y = 0u; y < header.height; ++y) {
        const uint8_t *source = bytes + header.data_offset +
                                y * header.row_bytes;
        size_t x;
        for (x = 0u; x < header.width; ++x) {
            uint8_t *out = pixels + (y * header.width + x) * 3u;
            if (header.depth == 24u) {
                out[0] = source[x * 3u];
                out[1] = source[x * 3u + 1u];
                out[2] = source[x * 3u + 2u];
            } else if (header.depth == 1u) {
                uint8_t black = (uint8_t)((source[x >> 3] >>
                                           (7u - (x & 7u))) & 1u);
                uint8_t gray = black ? 0u : 255u;
                out[0] = gray;
                out[1] = gray;
                out[2] = gray;
            } else {
                uint8_t index = source[x];
                if (header.map_length != 0u) {
                    size_t colors = header.map_length / 3u;
                    if (index >= colors) index = 0u;
                    out[0] = bytes[RAS_HEADER_SIZE + index];
                    out[1] = bytes[RAS_HEADER_SIZE + colors + index];
                    out[2] = bytes[RAS_HEADER_SIZE + colors * 2u + index];
                } else {
                    out[0] = index;
                    out[1] = index;
                    out[2] = index;
                }
            }
        }
    }
    out_page->data = pixels;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = header.width;
    out_page->height = header.height;
    return QW_STATUS_OK;
}