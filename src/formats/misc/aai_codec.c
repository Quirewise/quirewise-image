#include "quirewise/image/pixels.h"

#include "encode_prototypes.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint32_t aai_read_u32_le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void aai_write_u32_le(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value & 0xFFu);
    bytes[1] = (uint8_t)((value >> 8) & 0xFFu);
    bytes[2] = (uint8_t)((value >> 16) & 0xFFu);
    bytes[3] = (uint8_t)((value >> 24) & 0xFFu);
}

/* AAI has no magic: accept a big-endian width/height pair whose size matches
 * the RGBA payload exactly. */
int qwimage_aai_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    if (data == NULL || size < 12u) {
        return 0;
    }
    width = aai_read_u32_le(bytes);
    height = aai_read_u32_le(bytes + 4u);
    if (width == 0u || height == 0u || width > 100000u || height > 100000u) {
        return 0;
    }
    if ((size_t)width > SIZE_MAX / (size_t)height) {
        return 0;
    }
    return 8u + (size_t)width * (size_t)height * 4u == size;
}

int qwimage_aai_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;
    size_t pixel;

    if (!out_page || !qwimage_aai_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = aai_read_u32_le(bytes);
    height = aai_read_u32_le(bytes + 4u);
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixel_count = (size_t)width * (size_t)height;
    if (pixel_count > SIZE_MAX / 3u) {
        return QW_STATUS_ERR_FORMAT;
    }
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        const uint8_t *source = bytes + 8u + pixel * 4u;
        unsigned blue = source[0];
        unsigned green = source[1];
        unsigned red = source[2];
        /* ImageMagick ignores the fourth sample when reading AAI. */
        rgb[pixel * 3u] = (uint8_t)red;
        rgb[pixel * 3u + 1u] = (uint8_t)green;
        rgb[pixel * 3u + 2u] = (uint8_t)blue;
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}

int qwimage_aai_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size)
{
    size_t pixel_count;
    size_t total;
    uint8_t *data;
    size_t pixel;

    if (!image || !image->pixels || !image->width || !image->height ||
        (image->format != QWIMAGE_PIXEL_GRAY8 &&
         image->format != QWIMAGE_PIXEL_RGB24) ||
        !out_data || !out_size) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if ((size_t)image->width > SIZE_MAX / (size_t)image->height) {
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixel_count = (size_t)image->width * (size_t)image->height;
    if (pixel_count > (SIZE_MAX - 8u) / 4u) {
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    total = 8u + pixel_count * 4u;
    data = (uint8_t *)calloc(1u, total);
    if (data == NULL) {
        return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    aai_write_u32_le(data, image->width);
    aai_write_u32_le(data + 4u, image->height);
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        uint8_t red;
        uint8_t green;
        uint8_t blue;
        uint8_t *target = data + 8u + pixel * 4u;
        if (image->format == QWIMAGE_PIXEL_RGB24) {
            const uint8_t *source = image->pixels + pixel * 3u;
            red = source[0];
            green = source[1];
            blue = source[2];
        } else {
            red = green = blue = image->pixels[pixel];
        }
        target[0] = blue;
        target[1] = green;
        target[2] = red;
        target[3] = 0xFFu;
    }
    *out_data = data;
    *out_size = total;
    return (int)QW_STATUS_OK;
}