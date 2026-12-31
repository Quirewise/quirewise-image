/*
 * Sequence module: frame/page counting, indexed frame decode and per-page PNG
 * emission.
 *
 * Index domains (also documented in include/quirewise/image/pixels.h and
 * docs/format-families.md):
 *
 *   - APNG: animation frame index 0..acTL num_frames-1; when the first fcTL
 *     precedes IDAT the default image is frame 0, otherwise the default image
 *     stays a static PNG and index 0 is the first fdAT frame;
 *   - WebP animation: display-order frame index 0..frame_count-1 (no separate
 *     default image);
 *   - GIF: animation frame index (independent frames against the screen
 *     background; no cross-frame composition);
 *   - TIFF: page index (IFD chain order);
 *   - DICOM: frame index;
 *   - DCX: page index;
 *   - PSD/PSB: index 0 is the composite, 1..layer_count are layers;
 *   - every other format: one image, index 0.
 *
 * APNG and animated WebP composition is owned by the format/sequence adapters
 * (apng_codec.c and image_webp_animation.c); this file only dispatches and
 * emits PNG. Page-count errors for APNG and animated WebP are propagated
 * rather than being reported as a single still page; the provider turns any
 * per-page failure into a read error instead of silently dropping pages.
 */

#include "image_sequence.h"

#include "adapters.h"
#include "image_internal.h"
#include "image_format_stubs.h"

#if QWIMAGE_ENABLE_FORMAT_PNG
#include "quirewise/png/png.h"
#endif

#include <stdlib.h>
#include <string.h>

int qwimage_sequence_frame_zero_is_animated(const void *data, size_t size)
{
    if (data == NULL || size == 0u) {
        return 0;
    }
    if (qwimage_apng_probe(data, size)) {
        return 1;
    }
    if (qwimage_webp_probe(data, size)) {
        QwImageWebpAnimation *animation = NULL;
        size_t frames = 0u;
        int rc = qwimage_webp_animation_create_borrowed(data, size, &animation,
                                                        &frames);
        qwimage_webp_animation_free(animation);
        if (rc == QW_STATUS_OK) {
            return 1;
        }
    }
    return 0;
}

QwStatus qwimage_sequence_page_count(const void *data, size_t size,
                                     size_t *out_count)
{
    size_t count = 0u;
    if (data == NULL || size == 0u || out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    /* APNG: acTL num_frames must agree with the fcTL chunks and each frame
     * must carry data. An inconsistent animation is a page-count failure, not
     * a one-page still. */
    if (qwimage_apng_probe(data, size)) {
        int rc = qwimage_apng_frame_count((const uint8_t *)data, size, &count);
        if (rc != QW_STATUS_OK) {
            return (QwStatus)rc;
        }
        if (count == 0u) {
            return QW_STATUS_ERR_FORMAT;
        }
        *out_count = count;
        return QW_STATUS_OK;
    }
    if (qwimage_tiff_probe(data, size)) {
        if (qwimage_tiff_page_count((const uint8_t *)data, size, &count) ==
                QW_STATUS_OK &&
            count > 1u) {
            *out_count = count;
            return QW_STATUS_OK;
        }
    } else if (qwimage_gif_probe(data, size)) {
        if (qwimage_gif_frame_count((const uint8_t *)data, size, &count) ==
                QW_STATUS_OK &&
            count > 1u) {
            *out_count = count;
            return QW_STATUS_OK;
        }
    } else if (qwimage_dcm_probe(data, size)) {
        if (qwimage_dcm_frame_count((const uint8_t *)data, size, &count) ==
                QW_STATUS_OK &&
            count > 1u) {
            *out_count = count;
            return QW_STATUS_OK;
        }
    } else if (qwimage_dcx_probe(data, size)) {
        if (qwimage_dcx_page_count((const uint8_t *)data, size, &count) ==
                QW_STATUS_OK &&
            count > 1u) {
            *out_count = count;
            return QW_STATUS_OK;
        }
    } else if (qwimage_webp_probe(data, size)) {
        QwImageWebpAnimation *animation = NULL;
        size_t frames = 0u;
        int rc = qwimage_webp_animation_create_borrowed(data, size, &animation,
                                                        &frames);
        qwimage_webp_animation_free(animation);
        if (rc == QW_STATUS_OK) {
            if (frames == 0u) {
                return QW_STATUS_ERR_FORMAT;
            }
            *out_count = frames;
            return QW_STATUS_OK;
        }
        if (rc != QW_STATUS_ERR_UNSUPPORTED) {
            /* Malformed/resource-limited WebP must not silently report one
             * page. */
            return (QwStatus)rc;
        }
    } else {
        int layers = qwimage_psd_layer_count(data, size);
        if (layers > 0) {
            *out_count = 1u + (size_t)layers;
            return QW_STATUS_OK;
        }
    }
    *out_count = 1u;
    return QW_STATUS_OK;
}

QwStatus qwimage_sequence_decode_frame(const void *data, size_t size,
                                       size_t index, QwPageImage *out_page)
{
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (qwimage_psd_probe(data, size) || qwimage_psb_probe(data, size)) {
        int layers = qwimage_psd_layer_count(data, size);
        if (layers < 0 || index > (size_t)layers) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        if (index == 0u) {
            status = (QwStatus)(qwimage_psb_probe(data, size)
                                    ? qwimage_psb_decode_page(data, size,
                                                              out_page)
                                    : qwimage_psd_decode_page(data, size,
                                                              out_page));
        } else {
            status = (QwStatus)qwimage_psd_decode_layer(
                data, size, index - 1u, out_page);
        }
    } else if (qwimage_apng_probe(data, size)) {
        status = (QwStatus)qwimage_apng_decode_frame(data, size, index,
                                                     out_page);
    } else if (qwimage_tiff_probe(data, size)) {
        status = (QwStatus)qwimage_tiff_decode_page((const uint8_t *)data,
                                                    size, index, out_page);
    } else if (qwimage_gif_probe(data, size)) {
        status = (QwStatus)qwimage_gif_decode_frame(data, size, index,
                                                    out_page);
    } else if (qwimage_dcm_probe(data, size)) {
        status = (QwStatus)qwimage_dcm_decode_frame(data, size, index,
                                                    out_page);
    } else if (qwimage_dcx_probe(data, size)) {
        status = (QwStatus)qwimage_dcx_decode_page(data, size, index,
                                                   out_page);
    } else if (qwimage_webp_probe(data, size)) {
        status = (QwStatus)qwimage_webp_animation_frame_page(data, size, index,
                                                             out_page);
    } else {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (status != QW_STATUS_OK) {
        qwimage_release_page(out_page);
        memset(out_page, 0, sizeof(*out_page));
    }
    return status;
}

/* Decodes one page/frame/layer into `page`. Formats with local frame data
 * (APNG, WebP animation) use their composition path; the other multi-image
 * formats dispatch to their own indexed decoders. */
static QwStatus sequence_decode_page(const void *data, size_t size,
                                     size_t index, QwPageImage *page)
{
    QwStatus status;
    memset(page, 0, sizeof(*page));
    if (qwimage_tiff_probe(data, size)) {
        return (QwStatus)qwimage_tiff_decode_page((const uint8_t *)data, size,
                                                  index, page);
    }
    if (qwimage_apng_probe(data, size)) {
        return (QwStatus)qwimage_apng_decode_frame(data, size, index, page);
    }
    if (qwimage_webp_probe(data, size)) {
        return (QwStatus)qwimage_webp_animation_frame_page(data, size, index,
                                                           page);
    }
    if (qwimage_psd_probe(data, size) || qwimage_psb_probe(data, size)) {
        int psd_layers = qwimage_psd_layer_count(data, size);
        int rc;
        if (psd_layers < 0 || index > (size_t)psd_layers) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        if (index == 0u) {
            rc = qwimage_psb_probe(data, size)
                     ? qwimage_psb_decode_page(data, size, page)
                     : qwimage_psd_decode_page(data, size, page);
        } else {
            rc = qwimage_psd_decode_layer(data, size, index - 1u, page);
        }
        status = (QwStatus)rc;
        if (status != QW_STATUS_OK) {
            memset(page, 0, sizeof(*page));
        }
        return status;
    }
    if (qwimage_gif_probe(data, size)) {
        return (QwStatus)qwimage_gif_decode_frame(data, size, index, page);
    }
    if (qwimage_dcm_probe(data, size)) {
        return (QwStatus)qwimage_dcm_decode_frame(data, size, index, page);
    }
    if (qwimage_dcx_probe(data, size)) {
        return (QwStatus)qwimage_dcx_decode_page(data, size, index, page);
    }
    return QW_STATUS_ERR_FORMAT;
}

QwStatus qwimage_sequence_page_png(const void *data, size_t size, size_t index,
                                   uint8_t **out, size_t *out_size,
                                   uint32_t *out_width, uint32_t *out_height)
{
#if !QWIMAGE_ENABLE_FORMAT_PNG
    (void)data;
    (void)size;
    (void)index;
    if (out != NULL) *out = NULL;
    if (out_size != NULL) *out_size = 0u;
    if (out_width != NULL) *out_width = 0u;
    if (out_height != NULL) *out_height = 0u;
    return QW_STATUS_ERR_UNSUPPORTED;
#else
    QwPageImage page;
    uint8_t *png;
    size_t bound;
    size_t png_size = 0u;
    QwStatus status;
    if (data == NULL || size == 0u || out == NULL || out_size == NULL ||
        out_width == NULL || out_height == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&page, 0, sizeof(page));
    status = sequence_decode_page(data, size, index, &page);
    if (status != QW_STATUS_OK) {
        memset(&page, 0, sizeof(page));
        return status;
    }
    if ((page.kind != QW_PAGE_IMAGE_GRAY8 &&
         page.kind != QW_PAGE_IMAGE_RGB24 &&
         page.kind != QW_PAGE_IMAGE_RGBA32) ||
        page.width == 0u || page.height == 0u) {
        qwimage_release_page(&page);
        return QW_STATUS_ERR_FORMAT;
    }
    if (page.kind == QW_PAGE_IMAGE_GRAY8) {
        bound = qwpng_gray8_bound(page.width, page.height);
    } else if (page.kind == QW_PAGE_IMAGE_RGB24) {
        bound = qwpng_rgb8_bound(page.width, page.height);
    } else {
        bound = qwpng_rgba8_bound(page.width, page.height);
    }
    if (bound == 0u) {
        qwimage_release_page(&page);
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    png = (uint8_t *)malloc(bound);
    if (png == NULL) {
        qwimage_release_page(&page);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    {
        QwStatus encode_status;
        if (page.kind == QW_PAGE_IMAGE_GRAY8) {
            encode_status = qwpng_encode_gray8(page.data, page.width,
                                               page.height, png, bound,
                                               &png_size);
        } else if (page.kind == QW_PAGE_IMAGE_RGB24) {
            encode_status = qwpng_encode_rgb8(page.data, page.width,
                                              page.height, png, bound,
                                              &png_size);
        } else {
            encode_status = qwpng_encode_rgba8(page.data, page.width,
                                               page.height, png, bound,
                                               &png_size);
        }
        if (encode_status != QW_STATUS_OK) {
            free(png);
            qwimage_release_page(&page);
            return encode_status == QW_STATUS_ERR_RESOURCE_LIMIT
                       ? QW_STATUS_ERR_RESOURCE_LIMIT
                       : QW_STATUS_ERR_DECODE;
        }
    }
    *out_width = page.width;
    *out_height = page.height;
    qwimage_release_page(&page);
    *out = png;
    *out_size = png_size;
    return QW_STATUS_OK;
#endif
}
