/*
 * JPEG XL adapter for the standalone quirewise-jxl package.
 *
 * The package owns container parsing, the lossless Modular decoder and the
 * lossless Modular encoder. This file only maps its public entry points onto
 * Image's internal QwPageImage contract and QwStatus vocabulary:
 *
 *   qwimage_jxl_probe       -> qwjxl_probe
 *   qwimage_jxl_decode_page -> qwjxl_decode_rgb8
 *
 * Image's pixel contract is 8-bit output only, so decode uses the package's
 * legacy-compatible RGB24 wrapper: grayscale samples are replicated to R=G=B
 * and >8-bit samples are scaled down by the package's documented rounding
 * rule. The package's native GRAY8/RGB8/GRAY16/RGB16 output and its lossless
 * encoder remain available through quirewise/jxl/jxl.h; Image has no
 * QwImageEncodeFormat write target for JPEG XL and keeps its 20-target write
 * table unchanged.
 *
 * Streams outside the supported lossless Modular subset (VarDCT/lossy, alpha
 * or other extra channels, ICC/XYB, LZ77, palette/squeeze, weighted or
 * unverified predictors, multi-group/multi-pass, animation/preview, crops,
 * blends, loop filters, orientation != 1) are rejected with UNSUPPORTED;
 * malformed/truncated input yields FORMAT. No best-effort or placeholder
 * success path exists.
 */

#include "adapters.h"

#include "image_internal.h"
#include "quirewise/jxl/jxl.h"

#include <string.h>

static int jxl_status_to_image(QwJxlStatus status)
{
    switch (status) {
    case QWJXL_OK:
        return QW_STATUS_OK;
    case QWJXL_ERR_INVALID_ARGUMENT:
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    case QWJXL_ERR_OUT_OF_MEMORY:
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    case QWJXL_ERR_BUFFER_TOO_SMALL:
        /* Not reachable from the decode path; treat as a decode failure. */
        return QW_STATUS_ERR_DECODE;
    case QWJXL_ERR_MALFORMED:
        return QW_STATUS_ERR_FORMAT;
    case QWJXL_ERR_UNSUPPORTED:
        return QW_STATUS_ERR_UNSUPPORTED;
    case QWJXL_ERR_RESOURCE_LIMIT:
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    case QWJXL_ERR_INTERNAL:
    default:
        return QW_STATUS_ERR_INTERNAL;
    }
}

int qwimage_jxl_probe(const void *data, size_t size)
{
    if (data == NULL || size == 0u) {
        return 0;
    }
    return qwjxl_probe((const uint8_t *)data, size);
}

int qwimage_jxl_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    uint8_t *pixels = NULL;
    uint32_t width = 0u;
    uint32_t height = 0u;
    size_t pixel_count;
    size_t expected_size;
    QwJxlStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (!qwjxl_probe((const uint8_t *)data, size)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    status = qwjxl_decode_rgb8((const uint8_t *)data, size, &pixels, &width,
                               &height);
    if (status != QWJXL_OK) {
        qwjxl_free(pixels);
        return jxl_status_to_image(status);
    }
    if (pixels == NULL || width == 0u || height == 0u ||
        !qwimage_dimensions_within_limits(width, height) ||
        !qwimage_checked_size_mul((size_t)width, (size_t)height,
                                  &pixel_count) ||
        !qwimage_checked_size_mul(pixel_count, 3u, &expected_size)) {
        qwjxl_free(pixels);
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = pixels;
    out_page->size = expected_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}
