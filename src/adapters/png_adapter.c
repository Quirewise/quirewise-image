/*
 * PNG adapter for the static image package.
 *
 * All PNG parsing, CRC validation, zlib inflation, unfiltering and colour
 * conversion now live in the standalone quirewise-png package. This file only
 * maps Image's internal QwPageImage entry points onto the public PNG API:
 *
 *   qwimage_png_probe      -> qwpng_probe
 *   qwimage_png_dimensions -> qwpng_peek_dimensions
 *   qwimage_png_decode_page-> qwpng_decode
 *
 * The previous in-tree decoder (PNG chunk parser, CRC checks, inflate,
 * unfilter, Adam7 and colour conversion) was removed after the standalone
 * package passed the equivalence and negative-path suites (the PNG migration). The output
 * kind follows the decoded PNG format: GRAY8, RGB24 or RGBA32 (straight
 * alpha). Alpha is never composited onto a background here.
 */

#include "adapters.h"
#include "image_internal.h"

#include "quirewise/png/png.h"

#include <stdlib.h>
#include <string.h>

int qwimage_png_probe(const void *data, size_t size)
{
    return qwpng_probe(data, size);
}

int qwimage_png_dimensions(const void *data,
                           size_t size,
                           uint32_t *out_width,
                           uint32_t *out_height)
{
    uint32_t width = 0u;
    uint32_t height = 0u;
    QwStatus status;

    if (out_width == NULL || out_height == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_width = 0u;
    *out_height = 0u;
    status = qwpng_peek_dimensions((const uint8_t *)data, size, &width,
                                   &height);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    *out_width = width;
    *out_height = height;
    return QW_STATUS_OK;
}

int qwimage_png_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwPngImage decoded;
    QwStatus status;
    int kind;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));
    /* Apply the caller's decoded budget when Image pushed one (M7 browse
     * fallback: the session budget, not the codec's edit-oriented default).
     * Otherwise keep the historical qwpng_decode defaults. */
    {
        size_t max_w = 0u, max_h = 0u, max_pixels = 0u, max_bytes = 0u;
        if (qwimage_decode_budget_get(&max_w, &max_h, &max_pixels,
                                      &max_bytes)) {
            QwPngDecodeLimits limits;
            qwpng_decode_limits_init(&limits);
            if (max_w != 0u) {
                limits.max_width = max_w > UINT32_MAX ? UINT32_MAX
                                                      : (uint32_t)max_w;
            }
            if (max_h != 0u) {
                limits.max_height = max_h > UINT32_MAX ? UINT32_MAX
                                                       : (uint32_t)max_h;
            }
            limits.max_pixels = max_pixels;
            limits.max_decoded_bytes = max_bytes;
            limits.max_inflated_bytes = 0u; /* derived from max_decoded_bytes */
            status = qwpng_decode_ex((const uint8_t *)data, size, &decoded,
                                     &limits);
        } else {
            status = qwpng_decode((const uint8_t *)data, size, &decoded);
        }
    }
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    switch (decoded.format) {
    case QW_PNG_PIXEL_GRAY8:
        kind = QW_PAGE_IMAGE_GRAY8;
        break;
    case QW_PNG_PIXEL_RGB24:
        kind = QW_PAGE_IMAGE_RGB24;
        break;
    case QW_PNG_PIXEL_RGBA32:
        kind = QW_PAGE_IMAGE_RGBA32;
        break;
    default:
        qwpng_image_release(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    /* Ownership: qwpng_decode allocates the pixel buffer on the C heap, the
     * same allocator Image's qwimage_release_page() uses for page->data. Move
     * the pointer into the page so the buffer is released exactly once through
     * the normal page lifecycle, then clear the decoded value. */
    out_page->data = decoded.pixels;
    out_page->size = decoded.size;
    out_page->width = decoded.width;
    out_page->height = decoded.height;
    out_page->kind = kind;
    decoded.pixels = NULL;
    qwpng_image_release(&decoded);
    return QW_STATUS_OK;
}
