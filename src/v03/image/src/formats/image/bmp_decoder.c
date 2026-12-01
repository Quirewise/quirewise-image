#include "image_internal.h"
#include "../../core/byte_utils.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    BMP_BI_RGB = 0u,
    BMP_BI_RLE8 = 1u,
    BMP_BI_RLE4 = 2u,
    BMP_BI_BITFIELDS = 3u,
    BMP_BI_ALPHABITFIELDS = 6u
};

typedef struct QwBmpInfo {
    const uint8_t *bytes;
    const uint8_t *palette;
    size_t size;
    size_t pixel_offset;
    size_t row_stride;
    size_t palette_entries;
    size_t palette_entry_size;
    uint32_t width;
    uint32_t height;
    uint16_t bit_count;
    uint32_t compression;
    uint32_t red_mask;
    uint32_t green_mask;
    uint32_t blue_mask;
    uint32_t alpha_mask;
    int top_down;
} QwBmpInfo;

static int bmp_bit_count_supported(uint16_t bit_count)
{
    return bit_count == 1u || bit_count == 4u || bit_count == 8u ||
           bit_count == 16u || bit_count == 24u || bit_count == 32u;
}

static int bmp_mask_properties(uint32_t mask,
                              uint16_t bit_count,
                              unsigned *out_shift,
                              uint32_t *out_maximum)
{
    uint32_t allowed = bit_count == 32u ? UINT32_MAX :
                       (((uint32_t)1u << bit_count) - 1u);
    unsigned shift = 0u;
    uint32_t value;

    if (!mask || (mask & ~allowed)) return 0;
    while (((mask >> shift) & 1u) == 0u) ++shift;
    value = mask >> shift;
    if ((value & (value + 1u)) != 0u) return 0;
    if (out_shift) *out_shift = shift;
    if (out_maximum) *out_maximum = value;
    return 1;
}

static int bmp_masks_valid(const QwBmpInfo *info)
{
    if (!bmp_mask_properties(info->red_mask, info->bit_count, NULL, NULL) ||
        !bmp_mask_properties(info->green_mask, info->bit_count, NULL, NULL) ||
        !bmp_mask_properties(info->blue_mask, info->bit_count, NULL, NULL) ||
        (info->red_mask & info->green_mask) ||
        (info->red_mask & info->blue_mask) ||
        (info->green_mask & info->blue_mask)) {
        return 0;
    }
    if (info->alpha_mask &&
        (!bmp_mask_properties(info->alpha_mask, info->bit_count, NULL, NULL) ||
         (info->alpha_mask & info->red_mask) ||
         (info->alpha_mask & info->green_mask) ||
         (info->alpha_mask & info->blue_mask))) {
        return 0;
    }
    return 1;
}

static int bmp_load_bitfields(const uint8_t *bytes,
                              size_t size,
                              size_t pixel_offset,
                              uint32_t dib_size,
                              uint32_t compression,
                              QwBmpInfo *info,
                              size_t *out_metadata_end)
{
    size_t dib_end = 14u + (size_t)dib_size;
    const uint8_t *masks;

    if (compression == BMP_BI_RGB) {
        if (info->bit_count == 16u) {
            info->red_mask = 0x7c00u;
            info->green_mask = 0x03e0u;
            info->blue_mask = 0x001fu;
        } else if (info->bit_count == 32u) {
            info->red_mask = 0x00ff0000u;
            info->green_mask = 0x0000ff00u;
            info->blue_mask = 0x000000ffu;
        }
        *out_metadata_end = dib_end;
        return 1;
    }

    if (dib_size >= 52u) {
        masks = bytes + 14u + 40u;
        info->red_mask = qwimage_read_u32_le(masks);
        info->green_mask = qwimage_read_u32_le(masks + 4u);
        info->blue_mask = qwimage_read_u32_le(masks + 8u);
        if (dib_size >= 56u) info->alpha_mask = qwimage_read_u32_le(masks + 12u);
        if (compression == BMP_BI_ALPHABITFIELDS && dib_size < 56u) {
            return 0;
        }
        *out_metadata_end = dib_end;
    } else {
        size_t mask_count = compression == BMP_BI_ALPHABITFIELDS ? 4u : 3u;
        size_t mask_bytes = mask_count * 4u;
        if (dib_size != 40u || dib_end > size ||
            mask_bytes > size - dib_end ||
            dib_end > pixel_offset || mask_bytes > pixel_offset - dib_end) {
            return 0;
        }
        masks = bytes + dib_end;
        info->red_mask = qwimage_read_u32_le(masks);
        info->green_mask = qwimage_read_u32_le(masks + 4u);
        info->blue_mask = qwimage_read_u32_le(masks + 8u);
        if (mask_count == 4u) info->alpha_mask = qwimage_read_u32_le(masks + 12u);
        *out_metadata_end = dib_end + mask_bytes;
    }
    if (compression == BMP_BI_ALPHABITFIELDS && !info->alpha_mask) return 0;
    return bmp_masks_valid(info);
}

static int bmp_parse_header(const uint8_t *bytes,
                            size_t size,
                            QwBmpInfo *info)
{
    uint32_t dib_size;
    uint32_t colors_used = 0u;
    size_t metadata_end;
    size_t palette_bytes;
    size_t row_bits;
    size_t row_stride;
    uint32_t pixel_offset;
    uint16_t planes;

    if (!bytes || !info || size < 26u || bytes[0] != 'B' || bytes[1] != 'M') {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(info, 0, sizeof(*info));
    info->bytes = bytes;
    info->size = size;
    pixel_offset = qwimage_read_u32_le(bytes + 10u);
    dib_size = qwimage_read_u32_le(bytes + 14u);
    if (dib_size > size - 14u) return QW_STATUS_ERR_FORMAT;
    info->pixel_offset = pixel_offset;

    if (dib_size == 12u) {
        if (size < 26u) return QW_STATUS_ERR_FORMAT;
        info->width = qwimage_read_u16_le(bytes + 18u);
        info->height = qwimage_read_u16_le(bytes + 20u);
        planes = qwimage_read_u16_le(bytes + 22u);
        info->bit_count = qwimage_read_u16_le(bytes + 24u);
        info->palette_entry_size = 3u;
        info->compression = BMP_BI_RGB;
        metadata_end = 26u;
        if (info->bit_count != 1u && info->bit_count != 4u &&
            info->bit_count != 8u && info->bit_count != 24u) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    } else {
        int32_t width_signed;
        int32_t height_signed;
        uint64_t absolute_height;
        if (dib_size != 40u && dib_size != 52u && dib_size != 56u &&
            dib_size != 108u && dib_size != 124u) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (dib_size < 40u) return QW_STATUS_ERR_FORMAT;
        width_signed = qwimage_read_i32_le(bytes + 18u);
        height_signed = qwimage_read_i32_le(bytes + 22u);
        planes = qwimage_read_u16_le(bytes + 26u);
        info->bit_count = qwimage_read_u16_le(bytes + 28u);
        info->compression = qwimage_read_u32_le(bytes + 30u);
        colors_used = qwimage_read_u32_le(bytes + 46u);
        if (width_signed <= 0 || height_signed == 0 ||
            height_signed == INT32_MIN) {
            return QW_STATUS_ERR_FORMAT;
        }
        absolute_height = height_signed < 0
            ? (uint64_t)(-(int64_t)height_signed)
            : (uint64_t)height_signed;
        if (absolute_height > UINT32_MAX) return QW_STATUS_ERR_FORMAT;
        info->width = (uint32_t)width_signed;
        info->height = (uint32_t)absolute_height;
        info->top_down = height_signed < 0;
        info->palette_entry_size = 4u;
        if (info->compression != BMP_BI_RGB &&
            info->compression != BMP_BI_RLE8 &&
            info->compression != BMP_BI_RLE4 &&
            info->compression != BMP_BI_BITFIELDS &&
            info->compression != BMP_BI_ALPHABITFIELDS) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if ((info->compression == BMP_BI_RLE8 && info->bit_count != 8u) ||
            (info->compression == BMP_BI_RLE4 && info->bit_count != 4u)) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if ((info->compression == BMP_BI_BITFIELDS ||
             info->compression == BMP_BI_ALPHABITFIELDS) &&
            info->bit_count != 16u && info->bit_count != 32u) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (info->top_down && info->compression != BMP_BI_RGB &&
            info->compression != BMP_BI_BITFIELDS) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (info->compression == BMP_BI_RLE8 ||
            info->compression == BMP_BI_RLE4) {
            /* RLE streams carry no colour masks; the palette follows the DIB. */
            metadata_end = 14u + (size_t)dib_size;
        } else if (!bmp_load_bitfields(bytes, size, pixel_offset, dib_size,
                                       info->compression, info,
                                       &metadata_end)) {
            return QW_STATUS_ERR_FORMAT;
        }
    }

    if (planes != 1u) return QW_STATUS_ERR_FORMAT;
    if (!bmp_bit_count_supported(info->bit_count)) return QW_STATUS_ERR_UNSUPPORTED;
    if (!qwimage_dimensions_within_limits(info->width, info->height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }

    if (info->bit_count <= 8u) {
        size_t maximum_entries = (size_t)1u << info->bit_count;
        info->palette_entries = colors_used ? (size_t)colors_used
                                            : maximum_entries;
        if (!info->palette_entries || info->palette_entries > maximum_entries ||
            !qwimage_checked_size_mul(info->palette_entries,
                                 info->palette_entry_size, &palette_bytes) ||
            metadata_end > pixel_offset ||
            palette_bytes > (size_t)pixel_offset - metadata_end) {
            return QW_STATUS_ERR_FORMAT;
        }
        info->palette = bytes + metadata_end;
        metadata_end += palette_bytes;
    }
    if (metadata_end > pixel_offset || (size_t)pixel_offset > size) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (info->bit_count == 16u || info->bit_count == 32u) {
        if (!bmp_masks_valid(info)) return QW_STATUS_ERR_FORMAT;
    }

    if (!qwimage_checked_size_mul((size_t)info->width, info->bit_count, &row_bits) ||
        row_bits > SIZE_MAX - 31u) {
        return QW_STATUS_ERR_FORMAT;
    }
    row_stride = ((row_bits + 31u) / 32u) * 4u;
    if (!row_stride ||
        !qwimage_checked_size_mul(row_stride, (size_t)info->height, &palette_bytes) ||
        (info->compression != BMP_BI_RLE8 &&
         info->compression != BMP_BI_RLE4 &&
         palette_bytes > size - (size_t)pixel_offset) ||
        (size_t)pixel_offset >= size) {
        return QW_STATUS_ERR_FORMAT;
    }
    info->row_stride = row_stride;
    return QW_STATUS_OK;
}

static uint8_t bmp_component(uint32_t pixel, uint32_t mask)
{
    unsigned shift;
    uint32_t maximum;
    uint32_t value;
    if (!bmp_mask_properties(mask, 32u, &shift, &maximum)) return 0u;
    value = (pixel & mask) >> shift;
    return (uint8_t)((value * 255u + maximum / 2u) / maximum);
}

static uint8_t bmp_composite_white(uint8_t color, uint8_t alpha)
{
    return (uint8_t)(((uint32_t)color * alpha +
                      255u * (255u - alpha) + 127u) / 255u);
}

static int bmp_decode_pixel(const QwBmpInfo *info,
                            const uint8_t *row,
                            uint32_t x,
                            uint8_t *rgb)
{
    uint8_t blue;
    uint8_t green;
    uint8_t red;
    uint8_t alpha = 255u;

    if (info->bit_count <= 8u) {
        uint32_t index;
        const uint8_t *entry;
        if (info->bit_count == 1u) {
            index = (row[x >> 3] >> (7u - (x & 7u))) & 1u;
        } else if (info->bit_count == 4u) {
            uint8_t byte = row[x >> 1];
            index = (x & 1u) ? (byte & 0x0fu) : (byte >> 4);
        } else {
            index = row[x];
        }
        if ((size_t)index >= info->palette_entries) return 0;
        entry = info->palette + (size_t)index * info->palette_entry_size;
        blue = entry[0];
        green = entry[1];
        red = entry[2];
    } else if (info->bit_count == 24u) {
        const uint8_t *pixel = row + (size_t)x * 3u;
        blue = pixel[0];
        green = pixel[1];
        red = pixel[2];
    } else {
        uint32_t packed = info->bit_count == 16u
            ? (uint32_t)qwimage_read_u16_le(row + (size_t)x * 2u)
            : qwimage_read_u32_le(row + (size_t)x * 4u);
        red = bmp_component(packed, info->red_mask);
        green = bmp_component(packed, info->green_mask);
        blue = bmp_component(packed, info->blue_mask);
        if (info->alpha_mask) alpha = bmp_component(packed, info->alpha_mask);
    }
    rgb[0] = bmp_composite_white(red, alpha);
    rgb[1] = bmp_composite_white(green, alpha);
    rgb[2] = bmp_composite_white(blue, alpha);
    return 1;
}

/* Decodes BI_RLE8/BI_RLE4 into one palette index per pixel (bottom-up rows). */
static int bmp_decode_rle(const QwBmpInfo *info, uint8_t *indexes)
{
    const uint8_t *data = info->bytes + info->pixel_offset;
    size_t size = info->size - info->pixel_offset;
    size_t position = 0u;
    size_t x = 0u;
    size_t y = 0u;
    int rle4 = info->compression == BMP_BI_RLE4;

    while (position < size) {
        uint8_t count = data[position++];
        if (count != 0u) {
            uint8_t value;
            size_t i;
            if (position >= size) return 0;
            value = data[position++];
            for (i = 0u; i < count; ++i) {
                uint8_t index = rle4
                    ? (uint8_t)((i & 1u) ? (value & 0x0Fu) : (value >> 4u))
                    : value;
                if (x < info->width && y < info->height) {
                    indexes[y * (size_t)info->width + x] = index;
                }
                x++;
            }
            continue;
        }
        if (position >= size) return 0;
        {
            uint8_t escape = data[position++];
            if (escape == 0u) {
                x = 0u;
                y++;
            } else if (escape == 1u) {
                break;
            } else if (escape == 2u) {
                if (position + 2u > size) return 0;
                x += data[position++];
                y += data[position++];
            } else {
                size_t length = escape;
                size_t i;
                if (rle4) {
                    size_t bytes = (length + 1u) / 2u;
                    if (position + bytes > size) return 0;
                    for (i = 0u; i < length; ++i) {
                        uint8_t byte = data[position + i / 2u];
                        uint8_t index =
                            (uint8_t)((i & 1u) ? (byte & 0x0Fu)
                                               : (byte >> 4u));
                        if (x < info->width && y < info->height) {
                            indexes[y * (size_t)info->width + x] = index;
                        }
                        x++;
                    }
                    position += bytes;
                    if ((bytes & 1u) && position < size) position++;
                } else {
                    if (position + length > size) return 0;
                    for (i = 0u; i < length; ++i) {
                        uint8_t index = data[position + i];
                        if (x < info->width && y < info->height) {
                            indexes[y * (size_t)info->width + x] = index;
                        }
                        x++;
                    }
                    position += length;
                    if ((length & 1u) && position < size) position++;
                }
            }
        }
    }
    return 1;
}

int qwimage_bmp_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return bytes && size >= 2u && bytes[0] == 'B' && bytes[1] == 'M';
}

int qwimage_bmp_decode_page(const void *data,
                       size_t size,
                       QwBasePageImage *out_page)
{
    QwBmpInfo info;
    uint8_t *pixels = NULL;
    size_t pixel_count;
    size_t output_size;
    int rc;

    if (!data || !size || !out_page) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    rc = bmp_parse_header((const uint8_t *)data, size, &info);
    if (rc != QW_STATUS_OK) return rc;
    if (!qwimage_checked_size_mul((size_t)info.width, (size_t)info.height,
                             &pixel_count) ||
        !qwimage_checked_size_mul(pixel_count, 3u, &output_size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    pixels = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (!pixels) return QW_STATUS_ERR_OUT_OF_MEMORY;

    if (info.compression == BMP_BI_RLE8 || info.compression == BMP_BI_RLE4) {
        uint8_t *indexes = (uint8_t *)calloc(pixel_count ? pixel_count : 1u, 1u);
        uint32_t y;
        if (!indexes) {
            free(pixels);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (!bmp_decode_rle(&info, indexes)) {
            free(indexes);
            free(pixels);
            return QW_STATUS_ERR_FORMAT;
        }
        for (y = 0u; y < info.height; ++y) {
            uint32_t source_y = info.height - 1u - y;
            uint8_t *destination = pixels + (size_t)y * info.width * 3u;
            uint32_t x;
            for (x = 0u; x < info.width; ++x) {
                uint8_t index = indexes[(size_t)source_y * info.width + x];
                const uint8_t *entry;
                if ((size_t)index >= info.palette_entries) {
                    free(indexes);
                    free(pixels);
                    return QW_STATUS_ERR_FORMAT;
                }
                entry = info.palette + (size_t)index * info.palette_entry_size;
                destination[(size_t)x * 3u] = entry[2];
                destination[(size_t)x * 3u + 1u] = entry[1];
                destination[(size_t)x * 3u + 2u] = entry[0];
            }
        }
        free(indexes);
        out_page->data = pixels;
        out_page->size = output_size;
        out_page->kind = QW_PAGE_IMAGE_RGB24;
        out_page->width = info.width;
        out_page->height = info.height;
        return QW_STATUS_OK;
    }

    for (uint32_t y = 0u; y < info.height; ++y) {
        uint32_t source_y = info.top_down ? y : info.height - 1u - y;
        const uint8_t *row = info.bytes + info.pixel_offset +
                             (size_t)source_y * info.row_stride;
        uint8_t *destination = pixels + (size_t)y * info.width * 3u;
        for (uint32_t x = 0u; x < info.width; ++x) {
            if (!bmp_decode_pixel(&info, row, x,
                                  destination + (size_t)x * 3u)) {
                free(pixels);
                return QW_STATUS_ERR_FORMAT;
            }
        }
    }

    out_page->data = pixels;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = info.width;
    out_page->height = info.height;
    return QW_STATUS_OK;
}
