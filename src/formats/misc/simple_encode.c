/* Uncompressed image writers: MTV, AVS and MIFF.
 *
 * TGA, QOI, PPM and PAM moved to the standalone quirewise-tga/qoi/pnm
 * packages; only the remaining in-tree writers stay here.
 */

#include "quirewise/image/pixels.h"

#include "encode_prototypes.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QW_SIMPLE_ENCODE_LIMIT ((size_t)128u * 1024u * 1024u / 4u)

static int simple_channels(const QwImagePixels *image)
{
    return image->format == QWIMAGE_PIXEL_RGB24 ? 3 : 1;
}

static int simple_validate(const QwImagePixels *image, uint8_t **out_data,
                           size_t *out_size)
{
    if (!image || !image->pixels || !image->width || !image->height ||
        (image->format != QWIMAGE_PIXEL_GRAY8 &&
         image->format != QWIMAGE_PIXEL_RGB24))
        return 0;
    if (!out_data || !out_size) return 0;
    if (image->width > QW_SIMPLE_ENCODE_LIMIT / 4u ||
        image->height > QW_SIMPLE_ENCODE_LIMIT / 4u)
        return 0;
    return 1;
}

static void simple_sample(const QwImagePixels *image, size_t pixel, uint8_t *red,
                          uint8_t *green, uint8_t *blue)
{
    if (simple_channels(image) == 3) {
        const uint8_t *source = image->pixels + pixel * 3u;
        *red = source[0];
        *green = source[1];
        *blue = source[2];
    } else {
        *red = image->pixels[pixel];
        *green = *red;
        *blue = *red;
    }
}

int qwimage_mtv_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    char header[48];
    int header_size;
    size_t pixel_count;
    size_t total;
    uint8_t *data;
    size_t row;

    if (!simple_validate(image, out_data, out_size))
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    if (image->width > SIZE_MAX / image->height)
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    pixel_count = (size_t)image->width * image->height;
    header_size = snprintf(header, sizeof(header), "%u %u\n",
                           (unsigned)image->width,
                           (unsigned)image->height);
    if (header_size <= 0 || (size_t)header_size >= sizeof(header))
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    if (pixel_count > (QW_SIMPLE_ENCODE_LIMIT - (size_t)header_size) / 3u)
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    total = (size_t)header_size + pixel_count * 3u;
    data = (uint8_t *)malloc(total);
    if (!data) return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    memcpy(data, header, (size_t)header_size);
    for (row = 0u; row < image->height; ++row) {
        size_t column;
        uint8_t *line = data + (size_t)header_size +
                        row * (size_t)image->width * 3u;
        for (column = 0u; column < image->width; ++column) {
            size_t pixel = row * image->width + column;
            uint8_t red;
            uint8_t green;
            uint8_t blue;
            simple_sample(image, pixel, &red, &green, &blue);
            line[column * 3u] = red;
            line[column * 3u + 1u] = green;
            line[column * 3u + 2u] = blue;
        }
    }
    *out_data = data;
    *out_size = total;
    return (int)QW_STATUS_OK;
}

int qwimage_avs_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    size_t pixel_count;
    size_t total;
    uint8_t *data;
    size_t pixel;

    if (!simple_validate(image, out_data, out_size))
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    if (image->width > SIZE_MAX / image->height)
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    pixel_count = (size_t)image->width * image->height;
    if (pixel_count > (QW_SIMPLE_ENCODE_LIMIT - 8u) / 4u)
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    total = 8u + pixel_count * 4u;
    data = (uint8_t *)malloc(total);
    if (!data) return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    data[0] = (uint8_t)((image->width >> 24) & 0xFFu);
    data[1] = (uint8_t)((image->width >> 16) & 0xFFu);
    data[2] = (uint8_t)((image->width >> 8) & 0xFFu);
    data[3] = (uint8_t)(image->width & 0xFFu);
    data[4] = (uint8_t)((image->height >> 24) & 0xFFu);
    data[5] = (uint8_t)((image->height >> 16) & 0xFFu);
    data[6] = (uint8_t)((image->height >> 8) & 0xFFu);
    data[7] = (uint8_t)(image->height & 0xFFu);
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        uint8_t red;
        uint8_t green;
        uint8_t blue;
        uint8_t *target = data + 8u + pixel * 4u;
        simple_sample(image, pixel, &red, &green, &blue);
        target[0] = 255u;
        target[1] = red;
        target[2] = green;
        target[3] = blue;
    }
    *out_data = data;
    *out_size = total;
    return (int)QW_STATUS_OK;
}

int qwimage_miff_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    char header[192];
    int header_size;
    size_t pixel_count;
    size_t total;
    uint8_t *data;
    size_t pixel;

    if (!simple_validate(image, out_data, out_size))
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    if (image->width > SIZE_MAX / image->height)
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    pixel_count = (size_t)image->width * image->height;
    if (simple_channels(image) == 3) {
        header_size = snprintf(header, sizeof(header),
                               "id=ImageMagick  version=1.0\n"
                               "class=DirectClass  colors=0  matte=False\n"
                               "columns=%u  rows=%u\n"
                               "depth=8\n"
                               "number-channels=3\n"
                               "alpha-trait=Undefined\n"
                               "colorspace=sRGB\n"
                               "compression=None\n"
                               ":\x1a",
                               (unsigned)image->width,
                               (unsigned)image->height);
    } else {
        header_size = snprintf(header, sizeof(header),
                               "id=ImageMagick  version=1.0\n"
                               "class=DirectClass  colors=0  matte=False\n"
                               "columns=%u  rows=%u\n"
                               "depth=8\n"
                               "number-channels=1\n"
                               "alpha-trait=Undefined\n"
                               "colorspace=Gray\n"
                               "compression=None\n"
                               ":\x1a",
                               (unsigned)image->width,
                               (unsigned)image->height);
    }
    if (header_size <= 0 || (size_t)header_size >= sizeof(header))
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    {
        size_t bytes_per_pixel = (size_t)simple_channels(image);
        if (pixel_count > (QW_SIMPLE_ENCODE_LIMIT - (size_t)header_size) /
                             bytes_per_pixel)
            return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
        total = (size_t)header_size + pixel_count * bytes_per_pixel;
    }
    data = (uint8_t *)malloc(total);
    if (!data) return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    memcpy(data, header, (size_t)header_size);
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        uint8_t red;
        uint8_t green;
        uint8_t blue;
        uint8_t *target = data + (size_t)header_size +
                          pixel * (size_t)simple_channels(image);
        simple_sample(image, pixel, &red, &green, &blue);
        if (simple_channels(image) == 3) {
            target[0] = red;
            target[1] = green;
            target[2] = blue;
        } else {
            target[0] = red;
        }
    }
    *out_data = data;
    *out_size = total;
    return (int)QW_STATUS_OK;
}
