/*
 * PNM/PPM/PAM adapter for the standalone quirewise-pnm package.
 *
 * All Netpbm header/token/scaling/alpha/CMYK parsing and the PPM/PAM writers
 * now live in quirewise-pnm. Image only maps the decoded raster and borrowed
 * encode raster onto its internal page/pixel types, packing padded rows for
 * the library's tight-raster encode contract.
 */

#include "adapters.h"
#include "adapter_encode.h"
#include "image_internal.h"

#include "quirewise/pnm/pnm.h"

#include <stdlib.h>
#include <string.h>

int qwimage_pnm_probe(const void *data, size_t size)
{
    return qwpnm_probe(data, size);
}

int qwimage_pam_probe(const void *data, size_t size)
{
    return qwpnm_pam_probe(data, size);
}

int qwimage_pnm_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwPnmImage decoded;
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));
    status = qwpnm_decode(data, size, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    if (decoded.format == QW_PNM_PIXEL_GRAY8) {
        out_page->kind = QW_PAGE_IMAGE_GRAY8;
    } else if (decoded.format == QW_PNM_PIXEL_RGB24) {
        out_page->kind = QW_PAGE_IMAGE_RGB24;
    } else {
        qwpnm_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = decoded.pixels;
    out_page->size = decoded.size;
    out_page->width = decoded.width;
    out_page->height = decoded.height;
    decoded.pixels = NULL;
    qwpnm_image_free(&decoded);
    return QW_STATUS_OK;
}

static int pnm_encode(const QwImagePixels *image, QwPnmWriteFormat format,
                      uint8_t **out_data, size_t *out_size)
{
    QwPnmImage source;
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
                        ? QW_PNM_PIXEL_GRAY8 : QW_PNM_PIXEL_RGB24;
    status = qwpnm_encode(&source, format, out_data, out_size);
    if (owned) free(tight);
    return (int)status;
}

int qwimage_ppm_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size)
{
    return pnm_encode(image, QW_PNM_WRITE_PPM, out_data, out_size);
}

int qwimage_pam_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size)
{
    return pnm_encode(image, QW_PNM_WRITE_PAM, out_data, out_size);
}
