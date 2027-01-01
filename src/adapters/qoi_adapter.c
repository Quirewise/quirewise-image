/*
 * QOI adapter for the standalone quirewise-qoi package.
 *
 * Decode and the historical default literal-only writer (Image's default
 * qwimage_qoi_encode behaviour) come from quirewise-qoi. The historical
 * optimized page encoder is kept in the package as an explicit alternative
 * API and is not wired into Image's default write path.
 */

#include "adapters.h"
#include "adapter_encode.h"
#include "image_internal.h"

#include "quirewise/qoi/qoi.h"

#include <stdlib.h>
#include <string.h>

int qwimage_qoi_probe(const void *data, size_t size)
{
    return qwqoi_probe(data, size);
}

int qwimage_qoi_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwQoiImage decoded;
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));
    status = qwqoi_decode(data, size, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    if (decoded.format != QW_QOI_PIXEL_RGB24) {
        qwqoi_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = decoded.pixels;
    out_page->size = decoded.size;
    out_page->width = decoded.width;
    out_page->height = decoded.height;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    decoded.pixels = NULL;
    qwqoi_image_free(&decoded);
    return QW_STATUS_OK;
}

int qwimage_qoi_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size)
{
    QwQoiImage source;
    uint8_t *tight = NULL;
    size_t tight_size = 0u;
    int owned = 0;
    QwStatus status;

    if (image == NULL || out_data == NULL || out_size == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!qwimage_adapter_tight_copy(image, &tight, &tight_size, &owned)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&source, 0, sizeof(source));
    source.pixels = tight;
    source.size = tight_size;
    source.width = image->width;
    source.height = image->height;
    source.format = image->format == QWIMAGE_PIXEL_GRAY8
                        ? QW_QOI_PIXEL_GRAY8 : QW_QOI_PIXEL_RGB24;
    status = qwqoi_encode(&source, out_data, out_size);
    if (owned) free(tight);
    return (int)status;
}
