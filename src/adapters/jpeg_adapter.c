/*
 * JPEG adapter for the standalone quirewise-jpeg package.
 *
 * The package owns all JPEG parsing and baseline decoding/encoding; this file
 * maps its results onto Image's internal QwPageImage/QwImagePixels contract and
 * QwStatus vocabulary. Alpha-bearing JPEG variants are not part of the
 * supported baseline; any extra channels returned by the package are composited
 * onto white exactly as the pre-layering decoder did.
 */

#include "adapters.h"

#include "core/byte_utils.h"
#include "image_internal.h"
#include "quirewise/jpeg/jpeg.h"

#include <stdlib.h>
#include <string.h>

int qwimage_jpeg_probe(const void *data, size_t size)
{
    uint32_t width = 0u;
    uint32_t height = 0u;

    if (data == NULL || size == 0u || !qwjpeg_probe(data, size)) {
        return 0;
    }
    return qwjpeg_parse_dimensions(data, size, &width, &height) ==
           QW_STATUS_OK;
}

int qwimage_jpeg_decode_page(const void *data, size_t size,
                             QwPageImage *out_page)
{
    QwJpegImage decoded;
    uint32_t header_width = 0u;
    uint32_t header_height = 0u;
    uint32_t width;
    uint32_t height;
    uint32_t channels;
    size_t pixel_count;
    size_t output_channels;
    size_t output_size;
    uint8_t *pixels;
    QwStatus status;
    size_t i;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (!qwjpeg_probe(data, size)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    status = qwjpeg_parse_dimensions(data, size, &header_width,
                                     &header_height);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    if (!qwimage_dimensions_within_limits(header_width, header_height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    memset(&decoded, 0, sizeof(decoded));
    if (qwjpeg_decode_image((const uint8_t *)data, size, &decoded) !=
        QW_STATUS_OK) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = decoded.width;
    height = decoded.height;
    channels = decoded.channels;
    if (decoded.pixels == NULL || width == 0u || height == 0u ||
        width != header_width || height != header_height ||
        (channels != 1u && channels != 2u && channels != 3u &&
         channels != 4u) ||
        !qwimage_dimensions_within_limits(width, height) ||
        !qwimage_checked_size_mul((size_t)width, (size_t)height,
                                  &pixel_count)) {
        qwjpeg_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    output_channels = (channels == 1u || channels == 2u) ? 1u : 3u;
    if (!qwimage_checked_size_mul(pixel_count, output_channels,
                                  &output_size)) {
        qwjpeg_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    pixels = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (pixels == NULL) {
        qwjpeg_image_free(&decoded);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (channels == 1u || channels == 3u) {
        memcpy(pixels, decoded.pixels, output_size);
    } else {
        for (i = 0u; i < pixel_count; ++i) {
            if (channels == 2u) {
                uint32_t gray = decoded.pixels[i * 2u];
                uint32_t alpha = decoded.pixels[i * 2u + 1u];
                pixels[i] = (uint8_t)((gray * alpha +
                                       255u * (255u - alpha) + 127u) /
                                      255u);
            } else {
                uint32_t alpha = decoded.pixels[i * 4u + 3u];
                size_t channel;
                for (channel = 0u; channel < 3u; ++channel) {
                    uint32_t color = decoded.pixels[i * 4u + channel];
                    pixels[i * 3u + channel] =
                        (uint8_t)((color * alpha +
                                   255u * (255u - alpha) + 127u) /
                                  255u);
                }
            }
        }
    }
    qwjpeg_image_free(&decoded);
    out_page->data = pixels;
    out_page->size = output_size;
    out_page->kind = output_channels == 1u ? QW_PAGE_IMAGE_GRAY8
                                            : QW_PAGE_IMAGE_RGB24;
    out_page->width = (uint32_t)width;
    out_page->height = (uint32_t)height;
    return QW_STATUS_OK;
}

int qwimage_jpeg_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    uint32_t channels;
    QwStatus status;

    if (image == NULL || image->pixels == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (image->format != QWIMAGE_PIXEL_GRAY8 &&
        image->format != QWIMAGE_PIXEL_RGB24) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    channels = image->format == QWIMAGE_PIXEL_RGB24 ? 3u : 1u;
    status = qwjpeg_encode_rgb8(image->pixels, image->width, image->height,
                                channels, out_data, out_size);
    switch (status) {
    case QW_STATUS_OK:
        return (int)QW_STATUS_OK;
    case QW_STATUS_ERR_INVALID_ARGUMENT:
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    case QW_STATUS_ERR_RESOURCE_LIMIT:
    case QW_STATUS_ERR_OUT_OF_MEMORY:
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    default:
        return (int)QW_STATUS_ERR_FORMAT;
    }
}
