#include "quirewise/image/pixels.h"

#include "encode_prototypes.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t ff_signature[8] = {'f', 'a', 'r', 'b', 'f', 'e', 'l',
                                        'd'};

static uint32_t ff_read_u32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

int qwimage_farbfeld_probe(const void *data, size_t size)
{
    return data != NULL && size >= 16u &&
           memcmp(data, ff_signature, 8u) == 0;
}

int qwimage_farbfeld_decode_page(const void *data, size_t size,
                                 QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    size_t pixel_count;
    size_t expected;
    size_t output_size;
    uint8_t *rgb;
    size_t pixel;

    if (!out_page || !qwimage_farbfeld_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = ff_read_u32(bytes + 8u);
    height = ff_read_u32(bytes + 12u);
    if (width == 0u || height == 0u ||
        !qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if ((size_t)width > SIZE_MAX / (size_t)height) {
        return QW_STATUS_ERR_FORMAT;
    }
    pixel_count = (size_t)width * (size_t)height;
    if (pixel_count > (SIZE_MAX - 16u) / 8u) {
        return QW_STATUS_ERR_FORMAT;
    }
    expected = pixel_count * 8u;
    if (size - 16u < expected) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (pixel_count > SIZE_MAX / 3u) {
        return QW_STATUS_ERR_FORMAT;
    }
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        const uint8_t *source = bytes + 16u + pixel * 8u;
        /* 16-bit samples scaled with rounding, like ImageMagick. */
        unsigned red;
        unsigned green;
        unsigned blue;
        unsigned alpha;
        red = (((unsigned)source[0] << 8) | source[1]) * 255u + 32767u;
        red /= 65535u;
        green = (((unsigned)source[2] << 8) | source[3]) * 255u + 32767u;
        green /= 65535u;
        blue = (((unsigned)source[4] << 8) | source[5]) * 255u + 32767u;
        blue /= 65535u;
        alpha = (((unsigned)source[6] << 8) | source[7]) * 255u + 32767u;
        alpha /= 65535u;
        {
            unsigned inverse = 255u - alpha;
            rgb[pixel * 3u] =
                (uint8_t)((red * alpha + 255u * inverse) / 255u);
            rgb[pixel * 3u + 1u] =
                (uint8_t)((green * alpha + 255u * inverse) / 255u);
            rgb[pixel * 3u + 2u] =
                (uint8_t)((blue * alpha + 255u * inverse) / 255u);
        }
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}

int qwimage_farbfeld_encode(const QwImagePixels *image, uint8_t **out_data,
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
    if (pixel_count > (SIZE_MAX - 16u) / 8u) {
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    total = 16u + pixel_count * 8u;
    data = (uint8_t *)calloc(1u, total);
    if (data == NULL) {
        return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(data, ff_signature, 8u);
    data[8] = (uint8_t)((image->width >> 24) & 0xFFu);
    data[9] = (uint8_t)((image->width >> 16) & 0xFFu);
    data[10] = (uint8_t)((image->width >> 8) & 0xFFu);
    data[11] = (uint8_t)(image->width & 0xFFu);
    data[12] = (uint8_t)((image->height >> 24) & 0xFFu);
    data[13] = (uint8_t)((image->height >> 16) & 0xFFu);
    data[14] = (uint8_t)((image->height >> 8) & 0xFFu);
    data[15] = (uint8_t)(image->height & 0xFFu);
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        uint8_t red;
        uint8_t green;
        uint8_t blue;
        uint8_t *target = data + 16u + pixel * 8u;
        if (image->format == QWIMAGE_PIXEL_RGB24) {
            const uint8_t *source = image->pixels + pixel * 3u;
            red = source[0];
            green = source[1];
            blue = source[2];
        } else {
            red = green = blue = image->pixels[pixel];
        }
        target[0] = red;
        target[1] = red;
        target[2] = green;
        target[3] = green;
        target[4] = blue;
        target[5] = blue;
        target[6] = 0xFFu;
        target[7] = 0xFFu;
    }
    *out_data = data;
    *out_size = total;
    return (int)QW_STATUS_OK;
}