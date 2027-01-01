/*
 * BMP/DIB adapter for the standalone quirewise-bmp package.
 *
 * All BMP header parsing, palette/RLE/bitfield decoding, DIB wrapping rules
 * and the historical 24-bit BMP writer now live in quirewise-bmp. This file
 * only maps Image's internal QwPageImage/QwImagePixels entry points onto the
 * public library API. The BMP and DIB paths both use the library's IMAGE
 * compatibility profile; PDF's strict profile is a separate consumer.
 */

#include "adapters.h"
#include "image_internal.h"

#include "quirewise/bmp/bmp.h"

#include <stdlib.h>
#include <string.h>

int qwimage_bmp_probe(const void *data, size_t size)
{
    return qwbmp_probe(data, size);
}

static int bmp_page_from_library(const QwBmpImage *decoded,
                                 QwPageImage *out_page)
{
    if (out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    out_page->data = decoded->pixels;
    out_page->size = decoded->size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = decoded->width;
    out_page->height = decoded->height;
    return QW_STATUS_OK;
}

int qwimage_bmp_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwBmpImage decoded;
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));
    status = qwbmp_decode((const uint8_t *)data, size, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    bmp_page_from_library(&decoded, out_page);
    /* Ownership moves to the Image page; release the (now empty) lib image. */
    decoded.pixels = NULL;
    qwbmp_image_release(&decoded);
    return QW_STATUS_OK;
}

int qwimage_dib_probe(const void *data, size_t size)
{
    return qwbmp_dib_probe(data, size);
}

int qwimage_dib_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwBmpImage decoded;
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));
    status = qwbmp_dib_decode((const uint8_t *)data, size, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    bmp_page_from_library(&decoded, out_page);
    decoded.pixels = NULL;
    qwbmp_image_release(&decoded);
    return QW_STATUS_OK;
}

int qwimage_bmp_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size)
{
    QwBmpImage source;

    if (image == NULL || out_data == NULL || out_size == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&source, 0, sizeof(source));
    if (image->format == QWIMAGE_PIXEL_GRAY8) {
        source.format = QW_BMP_PIXEL_GRAY8;
    } else if (image->format == QWIMAGE_PIXEL_RGB24) {
        source.format = QW_BMP_PIXEL_RGB24;
    } else {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    source.pixels = image->pixels;
    source.size = image->size;
    source.stride = image->stride;
    source.width = image->width;
    source.height = image->height;
    return (int)qwbmp_encode(&source, out_data, out_size);
}
