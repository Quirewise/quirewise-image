/*
 * ICO/CUR adapter for the standalone quirewise-ico package.
 *
 * Directory validation, entry selection, embedded-PNG dispatch, icon-DIB
 * decoding (through quirewise-bmp) and result composition now live in
 * quirewise-ico. Image only maps the resulting raster onto QwPageImage.
 */

#include "adapters.h"
#include "image_internal.h"

#include "quirewise/ico/ico.h"

#include <stdlib.h>
#include <string.h>

static int ico_page_from_library(const QwIcoImage *decoded,
                                 QwPageImage *out_page)
{
    if (out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (decoded->format == QW_ICO_PIXEL_RGB24) {
        out_page->kind = QW_PAGE_IMAGE_RGB24;
    } else if (decoded->format == QW_ICO_PIXEL_RGBA32) {
        out_page->kind = QW_PAGE_IMAGE_RGBA32;
    } else {
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = decoded->pixels;
    out_page->size = decoded->size;
    out_page->width = decoded->width;
    out_page->height = decoded->height;
    return QW_STATUS_OK;
}

int qwimage_ico_probe(const void *data, size_t size)
{
    return qwico_probe((const uint8_t *)data, size, QW_ICO_KIND_ICO);
}

int qwimage_cur_probe(const void *data, size_t size)
{
    return qwico_probe((const uint8_t *)data, size, QW_ICO_KIND_CUR);
}

int qwimage_icon_page_count(const void *data, size_t size, int kind,
                            size_t *out_count)
{
    if (kind != QW_ICON_CONTAINER_ICO && kind != QW_ICON_CONTAINER_CUR) {
        if (out_count != NULL) *out_count = 0u;
        return QW_STATUS_ERR_FORMAT;
    }
    return (int)qwico_page_count((const uint8_t *)data, size,
                                 (QwIcoKind)kind, out_count);
}

int qwimage_icon_decode_page(const void *data, size_t size, int kind,
                             size_t page_index, QwPageImage *out_page)
{
    QwIcoImage decoded;
    QwStatus status;

    if (data == NULL || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (kind != QW_ICON_CONTAINER_ICO && kind != QW_ICON_CONTAINER_CUR) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(&decoded, 0, sizeof(decoded));
    status = qwico_decode_page((const uint8_t *)data, size,
                               (QwIcoKind)kind, page_index, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    status = (QwStatus)ico_page_from_library(&decoded, out_page);
    if (status == QW_STATUS_OK) {
        decoded.pixels = NULL;
    }
    qwico_image_release(&decoded);
    return (int)status;
}

int qwimage_icon_decode_best(const void *data, size_t size, int kind,
                             QwPageImage *out_page)
{
    QwIcoImage decoded;
    QwStatus status;

    if (data == NULL || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (kind != QW_ICON_CONTAINER_ICO && kind != QW_ICON_CONTAINER_CUR) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(&decoded, 0, sizeof(decoded));
    status = qwico_decode_best((const uint8_t *)data, size,
                               (QwIcoKind)kind, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    status = (QwStatus)ico_page_from_library(&decoded, out_page);
    if (status == QW_STATUS_OK) {
        decoded.pixels = NULL;
    }
    qwico_image_release(&decoded);
    return (int)status;
}
