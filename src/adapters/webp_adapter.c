/*
 * WebP adapter for the standalone quirewise-webp package.
 *
 * All RIFF/WebP container parsing, VP8/VP8L/ALPH decoding, lossless VP8L
 * encoding and animated-frame compositing live in the standalone package.
 * This file only maps the package's public API onto Image's internal
 * QwPageImage/QwImagePixels contract and QwStatus vocabulary:
 *
 *   qwimage_webp_probe       -> qwwebp_probe      (cheap RIFF/WEBP signature)
 *   qwimage_webp_decode_page -> qwwebp_decode_*   (still WebP only)
 *   qwimage_webp_encode      -> qwwebp_encode_lossless
 *
 * Still decode preserves transparency: when the container reports alpha the
 * page is straight RGBA32 (alpha never composited onto white here); opaque
 * still images are RGB24. Animated input is rejected with UNSUPPORTED by the
 * still path so no frame is silently dropped; frame access goes through the
 * sequence hooks in src/sequence/image_webp_animation.c.
 *
 * Memory: buffers returned by the package are malloc-owned; they are adopted
 * by Image and released through the normal page / encode-buffer lifecycle
 * (qwimage_release_page / qwimage_pixels_buffer_release), matching the other
 * package adapters.
 */

#include "adapters.h"

#include "core/byte_utils.h"
#include "image_internal.h"
#include "quirewise/webp/webp.h"

#include <stdlib.h>
#include <string.h>

static int webp_status_to_image(QwWebPStatus status)
{
    switch (status) {
    case QW_WEBP_OK:
        return QW_STATUS_OK;
    case QW_WEBP_ERR_INVALID_ARGUMENT:
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    case QW_WEBP_ERR_OUT_OF_MEMORY:
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    case QW_WEBP_ERR_IO:
        return QW_STATUS_ERR_IO;
    case QW_WEBP_ERR_FORMAT:
        return QW_STATUS_ERR_FORMAT;
    case QW_WEBP_ERR_UNSUPPORTED:
        return QW_STATUS_ERR_UNSUPPORTED;
    case QW_WEBP_ERR_DECODE:
        return QW_STATUS_ERR_DECODE;
    case QW_WEBP_ERR_EMPTY:
        /* An empty payload is a malformed container for Image. */
        return QW_STATUS_ERR_FORMAT;
    case QW_WEBP_ERR_RESOURCE_LIMIT:
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    case QW_WEBP_ERR_INTERNAL:
    default:
        return QW_STATUS_ERR_INTERNAL;
    }
}

int qwimage_webp_probe(const void *data, size_t size)
{
    return qwwebp_probe(data, size);
}

int qwimage_webp_decode_page(const void *data, size_t size,
                             QwPageImage *out_page)
{
    QwWebPInfo info;
    uint8_t *pixels = NULL;
    uint32_t width = 0u;
    uint32_t height = 0u;
    size_t pixel_count;
    size_t channels;
    size_t expected_size;
    QwWebPStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (!qwwebp_probe(data, size)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    memset(&info, 0, sizeof(info));
    status = qwwebp_parse(data, size, &info);
    if (status != QW_WEBP_OK) {
        return webp_status_to_image(status);
    }
    /* Animated containers are routed by the sequence layer, never decoded as
     * a still image. The still verb reports UNSUPPORTED explicitly instead of
     * dropping frames. */
    if (info.has_animation) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qwimage_dimensions_within_limits(info.width, info.height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    channels = info.has_alpha ? 4u : 3u;
    if (!qwimage_checked_size_mul((size_t)info.width, (size_t)info.height,
                                  &pixel_count) ||
        !qwimage_checked_size_mul(pixel_count, channels, &expected_size)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (info.has_alpha) {
        status = qwwebp_decode_rgba(data, size, &pixels, &width, &height);
    } else {
        status = qwwebp_decode_rgb24(data, size, &pixels, &width, &height);
    }
    if (status != QW_WEBP_OK) {
        qwwebp_free(pixels);
        return webp_status_to_image(status);
    }
    if (pixels == NULL || width != info.width || height != info.height) {
        qwwebp_free(pixels);
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = pixels;
    out_page->size = expected_size;
    out_page->kind = info.has_alpha ? QW_PAGE_IMAGE_RGBA32
                                    : QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}

int qwimage_webp_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    QwWebPPixelFormat format;
    QwWebPStatus status;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    size_t channels;
    size_t row_bytes;
    const uint8_t *pixels;
    uint8_t *packed = NULL;
    size_t row;

    if (image == NULL || image->pixels == NULL || out_data == NULL ||
        out_size == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_data = NULL;
    *out_size = 0u;
    if (image->width == 0u || image->height == 0u) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    switch (image->format) {
    case QWIMAGE_PIXEL_GRAY8:
        format = QW_WEBP_PIXEL_GRAY8;
        channels = 1u;
        break;
    case QWIMAGE_PIXEL_RGB24:
        format = QW_WEBP_PIXEL_RGB24;
        channels = 3u;
        break;
    case QWIMAGE_PIXEL_RGBA32:
        format = QW_WEBP_PIXEL_RGBA8;
        channels = 4u;
        break;
    default:
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (image->width > QW_WEBP_MAX_ENCODE_DIMENSION ||
        image->height > QW_WEBP_MAX_ENCODE_DIMENSION ||
        (size_t)image->width > SIZE_MAX / channels) {
        return (int)QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    row_bytes = (size_t)image->width * channels;
    if (image->stride < row_bytes ||
        (size_t)image->height > SIZE_MAX / image->stride) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (image->size < image->stride * (size_t)image->height) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    pixels = image->pixels;
    if (image->stride != row_bytes) {
        size_t packed_size = row_bytes * (size_t)image->height;
        packed = (uint8_t *)malloc(packed_size ? packed_size : 1u);
        if (packed == NULL) {
            return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (row = 0u; row < (size_t)image->height; ++row) {
            memcpy(packed + row * row_bytes,
                   image->pixels + row * image->stride, row_bytes);
        }
        pixels = packed;
    }
    status = qwwebp_encode_lossless(pixels, image->width, image->height,
                                    format, &encoded, &encoded_size);
    free(packed);
    if (status != QW_WEBP_OK) {
        qwwebp_free(encoded);
        return webp_status_to_image(status);
    }
    if (encoded == NULL || encoded_size == 0u) {
        qwwebp_free(encoded);
        return (int)QW_STATUS_ERR_FORMAT;
    }
    *out_data = encoded;
    *out_size = encoded_size;
    return (int)QW_STATUS_OK;
}
