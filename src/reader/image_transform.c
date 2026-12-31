/* ALG3 Image Phase A: generic pixel rotation owned by Image, implemented by
 * Quirewise::ImgProc (qwimg_rotate90) over QwImagePixels rasters. */
#include "quirewise/image/transform.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/imgproc/imgproc.h"

void qwimage_pixels_rotate_options_init(QwImagePixelsRotateOptions *options)
{
    if (options == NULL) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

static QwStatus image_rotate_map_status(QwiStatus st)
{
    switch (st) {
        case QWI_OK: return QW_STATUS_OK;
        case QWI_ERR_INVALID_ARGUMENT: return QW_STATUS_ERR_INVALID_ARGUMENT;
        case QWI_ERR_OUT_OF_MEMORY: return QW_STATUS_ERR_OUT_OF_MEMORY;
        case QWI_ERR_UNSUPPORTED: return QW_STATUS_ERR_UNSUPPORTED;
        case QWI_ERR_RESOURCE_LIMIT:
        case QWI_ERR_WORKSPACE:
        case QWI_ERR_OVERFLOW: return QW_STATUS_ERR_RESOURCE_LIMIT;
        case QWI_ERR_CANCELLED: return QW_STATUS_ERR_CANCELLED;
        case QWI_ERR_INTERNAL:
        default: return QW_STATUS_ERR_INTERNAL;
    }
}

QwStatus qwimage_pixels_rotate_quarter(const QwImagePixels *src,
                                       int quarter_turns,
                                       const QwImagePixelsRotateOptions *options,
                                       QwImagePixels *out)
{
    uint32_t channels;
    QwiAlphaMode alpha;
    int turns;
    uint32_t out_w, out_h;
    size_t out_stride, out_size;
    uint8_t *out_pixels;
    QwiView sv;
    QwiView dv;
    QwiOptions qo;
    QwiDiagnostic diag;
    QwiStatus st;

    if (out == NULL || (const void *)out == (const void *)src) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    if (src == NULL || src->pixels == NULL || src->width == 0u ||
        src->height == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    switch (src->format) {
        case QWIMAGE_PIXEL_GRAY8:
            channels = 1u; alpha = QWI_ALPHA_NONE; break;
        case QWIMAGE_PIXEL_RGB24:
            channels = 3u; alpha = QWI_ALPHA_NONE; break;
        case QWIMAGE_PIXEL_RGBA32:
            channels = 4u; alpha = QWI_ALPHA_STRAIGHT; break;
        default:
            return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (src->stride < (size_t)src->width * channels ||
        src->height > SIZE_MAX / src->stride ||
        src->size < src->stride * src->height) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL) {
        if ((options->struct_size != 0u &&
             options->struct_size != sizeof(*options)) ||
            options->flags != 0u || options->reserved0 != 0u ||
            options->reserved64[0] != 0u || options->reserved64[1] != 0u) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
    }
    turns = quarter_turns % 4;
    if (turns < 0) {
        turns += 4;
    }
    if ((turns & 1) != 0) {
        out_w = src->height;
        out_h = src->width;
    } else {
        out_w = src->width;
        out_h = src->height;
    }
    if ((uint64_t)out_w > SIZE_MAX / channels ||
        (uint64_t)out_h > SIZE_MAX / ((size_t)out_w * channels)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    out_stride = (size_t)out_w * channels;
    out_size = out_stride * out_h;
    if (options != NULL && options->max_output_bytes != 0u &&
        (uint64_t)out_size > options->max_output_bytes) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (options != NULL && options->cancel != NULL &&
        options->cancel(options->cancel_context) != 0) {
        return QW_STATUS_ERR_CANCELLED;
    }
    out_pixels = (uint8_t *)malloc(out_size != 0u ? out_size : 1u);
    if (out_pixels == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(&sv, 0, sizeof(sv));
    sv.data = src->pixels;
    sv.stride = src->stride;
    sv.size = src->stride * (size_t)src->height;
    sv.width = src->width;
    sv.height = src->height;
    sv.channels = channels;
    sv.type = QWI_TYPE_U8;
    sv.alpha = alpha;
    memset(&dv, 0, sizeof(dv));
    dv.data = out_pixels;
    dv.stride = out_stride;
    dv.size = out_size;
    dv.width = out_w;
    dv.height = out_h;
    dv.channels = channels;
    dv.type = QWI_TYPE_U8;
    dv.alpha = alpha;
    qwimg_options_init(&qo);
    if (options != NULL) {
        qo.cancel = options->cancel;
        qo.cancel_context = options->cancel_context;
        qo.max_workspace_bytes = (size_t)options->max_workspace_bytes;
        if (qo.max_workspace_bytes == 0u) {
            qo.max_workspace_bytes = 0u;
        }
    }
    qwimg_diagnostic_init(&diag);
    st = qwimg_rotate90(&sv, &dv, turns, &qo, &diag);
    if (st != QWI_OK) {
        free(out_pixels);
        return image_rotate_map_status(st);
    }
    out->pixels = out_pixels;
    out->size = out_size;
    out->stride = out_stride;
    out->width = out_w;
    out->height = out_h;
    out->format = src->format;
    return QW_STATUS_OK;
}
