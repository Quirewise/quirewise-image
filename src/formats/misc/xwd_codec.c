/* First-party XWD (X Window Dump) decoder: a 100-byte big-endian header with
 * a colour map, followed by the pixmap. Supports indexed 1/8-bit, direct
 * 24-bit and masked 16/32-bit truecolour pixmaps in either byte order. */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/types/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define XWD_HEADER_SIZE 100u
#define XWD_MAX_PIXELS 20000000u
#define XWD_MAX_COLORS 65536u

typedef struct QwXwdInfo {
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t byte_order;
    uint32_t bit_order;
    uint32_t bits_per_pixel;
    uint32_t bytes_per_line;
    uint32_t red_mask;
    uint32_t green_mask;
    uint32_t blue_mask;
    uint32_t ncolors;
    size_t pixel_offset;
} QwXwdInfo;

int qwimage_xwd_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t header_size;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    uint32_t bits;
    uint32_t bytes_per_line;
    uint32_t ncolors;
    uint64_t expected;
    if (bytes == NULL || size < XWD_HEADER_SIZE) return 0;
    header_size = qwimage_read_u32_be(bytes);
    version = qwimage_read_u32_be(bytes + 4u);
    width = qwimage_read_u32_be(bytes + 16u);
    height = qwimage_read_u32_be(bytes + 20u);
    bits = qwimage_read_u32_be(bytes + 44u);
    bytes_per_line = qwimage_read_u32_be(bytes + 48u);
    ncolors = qwimage_read_u32_be(bytes + 76u);
    if (header_size != XWD_HEADER_SIZE || version < 6u || version > 8u) {
        return 0;
    }
    if (width == 0u || height == 0u || width > XWD_MAX_PIXELS ||
        height > XWD_MAX_PIXELS) {
        return 0;
    }
    if (bits != 1u && bits != 8u && bits != 16u && bits != 24u && bits != 32u) {
        return 0;
    }
    if (bytes_per_line < (width * bits + 7u) / 8u || ncolors > XWD_MAX_COLORS) {
        return 0;
    }
    if ((uint64_t)ncolors * 12u + XWD_HEADER_SIZE >
        (uint64_t)SIZE_MAX) {
        return 0;
    }
    expected = XWD_HEADER_SIZE + (uint64_t)ncolors * 12u +
               (uint64_t)bytes_per_line * height;
    return expected == size;
}

static int xwd_parse(const uint8_t *bytes, size_t size, QwXwdInfo *info)
{
    uint32_t version;
    uint32_t ncolors;
    if (!qwimage_xwd_probe(bytes, size)) return 0;
    version = qwimage_read_u32_be(bytes + 4u);
    info->width = qwimage_read_u32_be(bytes + 16u);
    info->height = qwimage_read_u32_be(bytes + 20u);
    info->depth = qwimage_read_u32_be(bytes + 8u);
    info->byte_order = qwimage_read_u32_be(bytes + 28u);
    info->bit_order = qwimage_read_u32_be(bytes + 36u);
    info->bits_per_pixel = qwimage_read_u32_be(bytes + 44u);
    info->bytes_per_line = qwimage_read_u32_be(bytes + 48u);
    info->red_mask = qwimage_read_u32_be(bytes + 56u);
    info->green_mask = qwimage_read_u32_be(bytes + 60u);
    info->blue_mask = qwimage_read_u32_be(bytes + 64u);
    ncolors = qwimage_read_u32_be(bytes + 76u);
    info->ncolors = ncolors;
    info->pixel_offset = XWD_HEADER_SIZE + (size_t)ncolors * 12u;
    (void)version;
    return 1;
}

static uint32_t xwd_read_word(const uint8_t *bytes, uint32_t offset,
                              uint32_t bits, uint32_t byte_order)
{
    if (bits == 8u) return bytes[offset];
    if (bits == 16u) {
        return byte_order == 0u
            ? (uint32_t)bytes[offset] | ((uint32_t)bytes[offset + 1u] << 8)
            : ((uint32_t)bytes[offset] << 8) | bytes[offset + 1u];
    }
    if (bits == 24u) {
        /* 24-bit direct colour stores exactly three bytes per pixel.  A row
         * can end on the last byte of its final pixel (for example eight
         * pixels are 24 bytes), so reading a fourth byte runs past the row
         * and, on the last row, past the end of the buffer. */
        if (byte_order == 0u) {
            return (uint32_t)bytes[offset] |
                   ((uint32_t)bytes[offset + 1u] << 8) |
                   ((uint32_t)bytes[offset + 2u] << 16);
        }
        return ((uint32_t)bytes[offset] << 16) |
               ((uint32_t)bytes[offset + 1u] << 8) |
               bytes[offset + 2u];
    }
    if (byte_order == 0u) {
        return (uint32_t)bytes[offset] |
               ((uint32_t)bytes[offset + 1u] << 8) |
               ((uint32_t)bytes[offset + 2u] << 16) |
               ((uint32_t)bytes[offset + 3u] << 24);
    }
    return ((uint32_t)bytes[offset] << 24) |
           ((uint32_t)bytes[offset + 1u] << 16) |
           ((uint32_t)bytes[offset + 2u] << 8) |
           bytes[offset + 3u];
}

static uint8_t xwd_extract(uint32_t value, uint32_t mask)
{
    unsigned shift = 0u;
    uint32_t extracted;
    if (mask == 0u) return 0u;
    while (shift < 32u && ((mask >> shift) & 1u) == 0u) shift++;
    extracted = (value & mask) >> shift;
    {
        uint32_t maximum = mask >> shift;
        return (uint8_t)((extracted * 255u + maximum / 2u) / maximum);
    }
}

int qwimage_xwd_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwXwdInfo info;
    uint8_t palette[256][3];
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;
    uint32_t y;
    uint32_t x;

    if (!out_page || !xwd_parse(bytes, size, &info)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (!qwimage_dimensions_within_limits(info.width, info.height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (info.bits_per_pixel <= 8u) {
        uint32_t color;
        uint32_t entries = info.bits_per_pixel == 1u ? 2u : 256u;
        for (color = 0u; color < entries; ++color) {
            palette[color][0] = 0u;
            palette[color][1] = 0u;
            palette[color][2] = 0u;
        }
        for (color = 0u; color < info.ncolors && color < entries; ++color) {
            const uint8_t *entry = bytes + XWD_HEADER_SIZE + (size_t)color * 12u;
            palette[color][0] = (uint8_t)(qwimage_read_u16_be(entry + 4u) >> 8);
            palette[color][1] = (uint8_t)(qwimage_read_u16_be(entry + 6u) >> 8);
            palette[color][2] = (uint8_t)(qwimage_read_u16_be(entry + 8u) >> 8);
        }
    }
    pixel_count = (size_t)info.width * info.height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (y = 0u; y < info.height; ++y) {
        const uint8_t *row = bytes + info.pixel_offset +
                             (size_t)y * info.bytes_per_line;
        for (x = 0u; x < info.width; ++x) {
            size_t out = ((size_t)y * info.width + x) * 3u;
            uint32_t value;
            if (info.bits_per_pixel <= 8u) {
                uint32_t index;
                if (info.bits_per_pixel == 1u) {
                    uint32_t bit = (x & 7u);
                    uint8_t byte = row[x >> 3];
                    if (info.bit_order == 0u) {
                        index = (byte >> bit) & 1u;
                    } else {
                        index = (byte >> (7u - bit)) & 1u;
                    }
                } else {
                    index = row[x];
                }
                rgb[out] = palette[index][0];
                rgb[out + 1u] = palette[index][1];
                rgb[out + 2u] = palette[index][2];
                continue;
            }
            value = xwd_read_word(row + (size_t)x * (info.bits_per_pixel / 8u),
                                 0u, info.bits_per_pixel, info.byte_order);
            if (info.bits_per_pixel == 24u) {
                uint32_t red = (value >> 16) & 0xFFu;
                uint32_t green = (value >> 8) & 0xFFu;
                uint32_t blue = value & 0xFFu;
                rgb[out] = (uint8_t)red;
                rgb[out + 1u] = (uint8_t)green;
                rgb[out + 2u] = (uint8_t)blue;
            } else {
                rgb[out] = xwd_extract(value, info.red_mask);
                rgb[out + 1u] = xwd_extract(value, info.green_mask);
                rgb[out + 2u] = xwd_extract(value, info.blue_mask);
            }
        }
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = info.width;
    out_page->height = info.height;
    return QW_STATUS_OK;
}
