/*
 * Quirewise::Image -> Quirewise::Pixel (Quirewise Pixel) adapter.
 *
 * Generic pixel algorithms are owned by Quirewise Pixel; this file only maps Image's
 * public QwImagePixels storage contract (8-bit GRAY8/RGB24/RGBA32 straight,
 * row-major top-down, arbitrary stride) onto Quirewise Pixel's zero-copy view and maps
 * Quirewise Pixel statuses/policies back.  No PDF, codec or document semantics live here.
 */

#include "internal/image_pixel_adapter.h"

#include <quirewise/pixel/pixel.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint32_t qw_image_pixel_channels(QwImagePixelFormat format) {
    switch (format) {
    case QWIMAGE_PIXEL_GRAY8:
        return 1u;
    case QWIMAGE_PIXEL_RGB24:
        return 3u;
    case QWIMAGE_PIXEL_RGBA32:
        return 4u;
    default:
        return 0u;
    }
}

static int qw_image_pixel_format_ok(QwImagePixelFormat format) {
    return qw_image_pixel_channels(format) != 0u;
}

static QwPixelFormat qw_image_pixel_to_c01(QwImagePixelFormat format) {
    switch (format) {
    case QWIMAGE_PIXEL_GRAY8:
        return QW_PIXEL_GRAY8;
    case QWIMAGE_PIXEL_RGB24:
        return QW_PIXEL_RGB24;
    case QWIMAGE_PIXEL_RGBA32:
        return QW_PIXEL_RGBA32;
    default:
        return QW_PIXEL_GRAY8;
    }
}

static QwStatus qw_image_pixel_from_c01(QwPixelStatus status) {
    switch (status) {
    case QW_PIXEL_OK:
        return QW_STATUS_OK;
    case QW_PIXEL_ERR_INVALID_ARGUMENT:
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    case QW_PIXEL_ERR_OUT_OF_MEMORY:
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    case QW_PIXEL_ERR_UNSUPPORTED:
        return QW_STATUS_ERR_UNSUPPORTED;
    case QW_PIXEL_ERR_RESOURCE_LIMIT:
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    case QW_PIXEL_ERR_CANCELLED:
        return QW_STATUS_ERR_CANCELLED;
    case QW_PIXEL_ERR_INTERNAL:
    default:
        return QW_STATUS_ERR_INTERNAL;
    }
}

static void qw_image_pixel_view(const QwImagePixels *image, QwPixelImage *view) {
    memset(view, 0, sizeof(*view));
    view->pixels = image->pixels;
    view->size = image->size;
    view->stride = image->stride;
    view->width = image->width;
    view->height = image->height;
    view->format = qw_image_pixel_to_c01(image->format);
}

/* Allocate a tightly packed Image-owned raster.  Applies the Image built-in
 * decode ceilings (dimension/pixels/bytes) because the buffer is allocated on
 * behalf of the caller; Sample uses the caller's effective Quirewise Pixel budgets. */
static QwStatus qw_image_pixel_alloc(uint32_t width, uint32_t height,
                                     QwImagePixelFormat format,
                                     size_t max_pixels, size_t max_bytes,
                                     QwImagePixels *out) {
    uint32_t channels;
    size_t tight;
    size_t size;
    uint8_t *pixels;
    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    if (!qw_image_pixel_format_ok(format)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (width == 0u || height == 0u ||
        width > QWIMAGE_PIXELS_MAX_DIMENSION ||
        height > QWIMAGE_PIXELS_MAX_DIMENSION) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    channels = qw_image_pixel_channels(format);
    if ((size_t)width > SIZE_MAX / (size_t)channels) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    tight = (size_t)width * (size_t)channels;
    if ((size_t)height > SIZE_MAX / tight) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    size = tight * (size_t)height;
    if ((size_t)width * (size_t)height > max_pixels || size > max_bytes) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixels = (uint8_t *)malloc(size);
    if (pixels == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    out->pixels = pixels;
    out->size = size;
    out->stride = tight;
    out->width = width;
    out->height = height;
    out->format = format;
    return QW_STATUS_OK;
}

int qwimage_pixel_adapter_validate(const QwImagePixels *image) {
    uint32_t channels;
    size_t tight;
    if (image == NULL || image->pixels == NULL) {
        return 0;
    }
    if (image->width == 0u || image->height == 0u ||
        image->width > QWIMAGE_PIXELS_MAX_DIMENSION ||
        image->height > QWIMAGE_PIXELS_MAX_DIMENSION) {
        return 0;
    }
    channels = qw_image_pixel_channels(image->format);
    if (channels == 0u) {
        return 0;
    }
    if ((size_t)image->width > SIZE_MAX / (size_t)channels) {
        return 0;
    }
    tight = (size_t)image->width * (size_t)channels;
    if (image->stride < tight || image->stride == 0u) {
        return 0;
    }
    if ((size_t)image->height > SIZE_MAX / image->stride) {
        return 0;
    }
    return image->size == image->stride * (size_t)image->height;
}

void qwimage_pixel_sampling_options_init(QwImagePixelSamplingOptions *options) {
    if (options == NULL) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->policy = QWIMAGE_PIXEL_SAMPLING_EQUIVALENT;
    options->edge = QWIMAGE_PIXEL_EDGE_TRANSPARENT;
}

void qwimage_pixel_composite_options_init(
    QwImagePixelCompositeOptions *options) {
    if (options == NULL) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->opacity = 255u;
}

QwStatus qwimage_pixel_adapter_convert(const QwImagePixels *src,
                                       QwImagePixelFormat dst_format,
                                       QwImagePixels *out) {
    QwImagePixels result;
    QwPixelImage src_view;
    QwPixelImage dst_view;
    QwStatus status;
    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    if (!qwimage_pixel_adapter_validate(src) ||
        !qw_image_pixel_format_ok(dst_format)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_image_pixel_alloc(src->width, src->height, dst_format,
                                  QWIMAGE_PIXELS_MAX_DECODED_PIXELS,
                                  QWIMAGE_PIXELS_MAX_DECODED_BYTES, &result);
    if (status != QW_STATUS_OK) {
        return status;
    }
    qw_image_pixel_view(src, &src_view);
    qw_image_pixel_view(&result, &dst_view);
    status = qw_image_pixel_from_c01(qwpixel_convert(&src_view, &dst_view));
    if (status != QW_STATUS_OK) {
        qwimage_pixels_release(&result);
        return status;
    }
    *out = result;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixel_adapter_flatten_white(const QwImagePixels *src,
                                             QwImagePixels *out) {
    QwImagePixels result;
    QwPixelImage src_view;
    QwPixelImage dst_view;
    QwStatus status;
    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    if (!qwimage_pixel_adapter_validate(src)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_image_pixel_alloc(src->width, src->height, QWIMAGE_PIXEL_RGB24,
                                  QWIMAGE_PIXELS_MAX_DECODED_PIXELS,
                                  QWIMAGE_PIXELS_MAX_DECODED_BYTES, &result);
    if (status != QW_STATUS_OK) {
        return status;
    }
    memset(result.pixels, 255, result.size);
    qw_image_pixel_view(src, &src_view);
    qw_image_pixel_view(&result, &dst_view);
    status = qw_image_pixel_from_c01(
        qwpixel_composite(&dst_view, &src_view, 0, 0, NULL));
    if (status != QW_STATUS_OK) {
        qwimage_pixels_release(&result);
        return status;
    }
    *out = result;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixel_adapter_sample(const QwImagePixels *src,
                                      const QwImagePixelAffine *affine,
                                      uint32_t width, uint32_t height,
                                      QwImagePixelFormat dst_format,
                                      const QwImagePixelSamplingOptions *options,
                                      QwImagePixels *out) {
    QwImagePixels result;
    QwPixelImage src_view;
    QwPixelImage dst_view;
    QwPixelAffine c01_affine;
    QwPixelSampleOptions c01_options;
    QwImagePixelSamplingPolicy policy = QWIMAGE_PIXEL_SAMPLING_EQUIVALENT;
    QwImagePixelSamplingEdge edge = QWIMAGE_PIXEL_EDGE_TRANSPARENT;
    size_t max_pixels = QWIMAGE_PIXELS_MAX_DECODED_PIXELS;
    size_t max_bytes = QWIMAGE_PIXELS_MAX_DECODED_BYTES;
    uint32_t dst_channels;
    size_t dst_size;
    QwStatus status;
    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    if (!qwimage_pixel_adapter_validate(src) || affine == NULL ||
        !qw_image_pixel_format_ok(dst_format)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL) {
        if (options->struct_size != 0u &&
            options->struct_size != sizeof(*options)) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        if (options->policy != 0 &&
            options->policy != QWIMAGE_PIXEL_SAMPLING_EQUIVALENT &&
            options->policy != QWIMAGE_PIXEL_SAMPLING_BILINEAR &&
            options->policy != QWIMAGE_PIXEL_SAMPLING_NEAREST) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        if (options->edge != 0 &&
            options->edge != QWIMAGE_PIXEL_EDGE_CLAMP &&
            options->edge != QWIMAGE_PIXEL_EDGE_TRANSPARENT) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        if (options->policy != 0) {
            policy = options->policy;
        }
        if (options->edge != 0) {
            edge = options->edge;
        }
        if (options->max_pixels != 0u) {
            max_pixels = options->max_pixels;
        }
        if (options->max_bytes != 0u) {
            max_bytes = options->max_bytes;
        } else if (options->max_pixels != 0u) {
            max_bytes = options->max_pixels > SIZE_MAX / 4u
                            ? SIZE_MAX
                            : options->max_pixels * 4u;
        }
    }
    if (width == 0u || height == 0u ||
        width > QWIMAGE_PIXELS_MAX_DIMENSION ||
        height > QWIMAGE_PIXELS_MAX_DIMENSION) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    dst_channels = qw_image_pixel_channels(dst_format);
    if ((size_t)width > SIZE_MAX / (size_t)dst_channels) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if ((size_t)height > SIZE_MAX / ((size_t)width * dst_channels)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    dst_size = (size_t)width * (size_t)dst_channels * (size_t)height;
    if ((size_t)width * (size_t)height > max_pixels || dst_size > max_bytes) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (src->format == QWIMAGE_PIXEL_RGBA32 &&
        dst_format != QWIMAGE_PIXEL_RGBA32) {
        /* Quirewise Pixel rejects filtering an alpha source into a non-alpha destination
         * because filtering creates partial coverage; surface it before
         * allocating anything. */
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    status = qw_image_pixel_alloc(width, height, dst_format, max_pixels,
                                  max_bytes, &result);
    if (status != QW_STATUS_OK) {
        return status;
    }
    qw_image_pixel_view(src, &src_view);
    qw_image_pixel_view(&result, &dst_view);
    c01_affine.m00 = affine->m00;
    c01_affine.m01 = affine->m01;
    c01_affine.m02 = affine->m02;
    c01_affine.m10 = affine->m10;
    c01_affine.m11 = affine->m11;
    c01_affine.m12 = affine->m12;
    memset(&c01_options, 0, sizeof(c01_options));
    c01_options.struct_size = sizeof(c01_options);
    switch (policy) {
    case QWIMAGE_PIXEL_SAMPLING_BILINEAR:
        c01_options.mode = QW_PIXEL_SAMPLE_BILINEAR;
        break;
    case QWIMAGE_PIXEL_SAMPLING_NEAREST:
        c01_options.mode = QW_PIXEL_SAMPLE_NEAREST;
        break;
    case QWIMAGE_PIXEL_SAMPLING_EQUIVALENT:
    default:
        c01_options.mode = QW_PIXEL_SAMPLE_AREA;
        break;
    }
    c01_options.edge = edge == QWIMAGE_PIXEL_EDGE_CLAMP
                           ? QW_PIXEL_EDGE_CLAMP
                           : QW_PIXEL_EDGE_TRANSPARENT;
    c01_options.max_pixels = options != NULL ? options->max_pixels : 0u;
    c01_options.max_bytes = options != NULL ? options->max_bytes : 0u;
    c01_options.cancel = options != NULL ? options->cancel : NULL;
    c01_options.cancel_context = options != NULL ? options->cancel_context : NULL;
    status = qw_image_pixel_from_c01(
        qwpixel_sample_affine(&src_view, &dst_view, &c01_affine, &c01_options));
    if (status != QW_STATUS_OK) {
        qwimage_pixels_release(&result);
        return status;
    }
    *out = result;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixel_adapter_composite(
    QwImagePixels *dst, const QwImagePixels *src, int32_t x, int32_t y,
    const QwImagePixelCompositeOptions *options) {
    QwPixelImage dst_view;
    QwPixelImage src_view;
    QwPixelCompositeOptions c01_options;
    const QwPixelCompositeOptions *c01_options_ptr = NULL;
    if (!qwimage_pixel_adapter_validate(dst) ||
        !qwimage_pixel_adapter_validate(src)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL) {
        if (options->struct_size != 0u &&
            options->struct_size != sizeof(*options)) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        memset(&c01_options, 0, sizeof(c01_options));
        c01_options.struct_size = sizeof(c01_options);
        c01_options.opacity = options->opacity;
        c01_options.cancel = options->cancel;
        c01_options.cancel_context = options->cancel_context;
        c01_options_ptr = &c01_options;
    }
    qw_image_pixel_view(dst, &dst_view);
    qw_image_pixel_view(src, &src_view);
    return qw_image_pixel_from_c01(
        qwpixel_composite(&dst_view, &src_view, x, y, c01_options_ptr));
}
