/* First-party Windows DIB decoder: a BITMAPINFOHEADER (or OS/2
 * BITMAPCOREHEADER) without the 14-byte "BM" file header. The DIB is wrapped
 * in a synthetic file header and handed to the BMP codec, which already
 * handles palettes, bitfields, RLE and 16/32-bit masks. */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DIB_MAX_BYTES (256u * 1024u * 1024u)

static int dib_layout(const uint8_t *bytes, size_t size, size_t *out_offset,
                      size_t *out_total)
{
    uint32_t header_size;
    uint32_t width;
    uint32_t height;
    uint16_t planes;
    uint16_t bpp;
    uint32_t compression;
    uint32_t colors_used;
    size_t palette_entry;
    size_t palette_count;
    size_t palette_bytes;
    size_t mask_bytes = 0u;
    size_t row_size;
    size_t data_size;
    size_t offset;
    size_t total;

    if (bytes == NULL || size < 12u) return 0;
    header_size = qwimage_read_u32_le(bytes);
    if (header_size != 12u && header_size != 40u && header_size != 52u &&
        header_size != 56u && header_size != 108u && header_size != 124u) {
        return 0;
    }
    if (header_size > size) return 0;
    if (header_size == 12u) {
        width = qwimage_read_u16_le(bytes + 4u);
        height = qwimage_read_u16_le(bytes + 6u);
        planes = qwimage_read_u16_le(bytes + 8u);
        bpp = qwimage_read_u16_le(bytes + 10u);
        compression = 0u;
        colors_used = 0u;
        palette_entry = 3u;
        mask_bytes = 0u;
        if (size < 12u + 2u) return 0;
        height = qwimage_read_u16_le(bytes + 6u);
        if (height == 0u) return 0;
    } else {
        int32_t signed_height;
        width = qwimage_read_u32_le(bytes + 4u);
        signed_height = (int32_t)qwimage_read_u32_le(bytes + 8u);
        height = (uint32_t)(signed_height < 0 ? -signed_height
                                              : signed_height);
        planes = qwimage_read_u16_le(bytes + 12u);
        bpp = qwimage_read_u16_le(bytes + 14u);
        compression = qwimage_read_u32_le(bytes + 16u);
        colors_used = header_size >= 40u ? qwimage_read_u32_le(bytes + 32u) : 0u;
        palette_entry = 4u;
        if (header_size == 40u && compression == 3u) mask_bytes = 12u;
    }
    if (planes != 1u || width == 0u || height == 0u || compression > 3u) {
        return 0;
    }
    if (bpp != 1u && bpp != 4u && bpp != 8u && bpp != 16u && bpp != 24u &&
        bpp != 32u) {
        return 0;
    }
    if (!qwimage_dimensions_within_limits(width, height)) return 0;
    if (bpp <= 8u) {
        palette_count = colors_used ? colors_used : (size_t)1u << bpp;
        if (palette_count > 256u) return 0;
        palette_bytes = palette_count * palette_entry;
    } else {
        palette_bytes = 0u;
    }
    if (width > SIZE_MAX / bpp) return 0;
    row_size = ((size_t)width * bpp + 31u) / 32u * 4u;
    if (row_size > SIZE_MAX / height) return 0;
    data_size = row_size * height;
    {
        size_t body = (size_t)header_size + mask_bytes + palette_bytes;
        if (compression == 1u || compression == 2u) {
            /* RLE payloads have no fixed size; accept whatever follows. */
            if (size <= body ||
                size - body > (size_t)width * height * 4u + 64u ||
                body > SIZE_MAX - 14u) {
                return 0;
            }
            *out_offset = 14u + body;
            *out_total = size;
            return 1;
        }
        if (body > SIZE_MAX - data_size) return 0;
        total = body + data_size;
        if (total > DIB_MAX_BYTES || body > SIZE_MAX - 14u) return 0;
        offset = 14u + body;
    }
    *out_offset = offset;
    *out_total = total;
    return 1;
}

int qwimage_dib_probe(const void *data, size_t size)
{
    size_t offset;
    size_t total;
    if (!dib_layout((const uint8_t *)data, size, &offset, &total)) return 0;
    (void)offset;
    return total == size;
}

int qwimage_dib_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t offset;
    size_t total;
    uint8_t *wrapped;
    int status;

    if (!out_page || !dib_layout(bytes, size, &offset, &total) || total != size) {
        return QW_STATUS_ERR_FORMAT;
    }
    wrapped = (uint8_t *)malloc(size + 14u);
    if (wrapped == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    wrapped[0] = 'B';
    wrapped[1] = 'M';
    wrapped[2] = (uint8_t)((size + 14u) & 0xFFu);
    wrapped[3] = (uint8_t)(((size + 14u) >> 8) & 0xFFu);
    wrapped[4] = (uint8_t)(((size + 14u) >> 16) & 0xFFu);
    wrapped[5] = (uint8_t)(((size + 14u) >> 24) & 0xFFu);
    wrapped[6] = 0u;
    wrapped[7] = 0u;
    wrapped[8] = 0u;
    wrapped[9] = 0u;
    wrapped[10] = (uint8_t)(offset & 0xFFu);
    wrapped[11] = (uint8_t)((offset >> 8) & 0xFFu);
    wrapped[12] = (uint8_t)((offset >> 16) & 0xFFu);
    wrapped[13] = (uint8_t)((offset >> 24) & 0xFFu);
    memcpy(wrapped + 14u, bytes, size);
    status = qwimage_bmp_decode_page(wrapped, size + 14u, out_page);
    free(wrapped);
    return status;
}