#include "quirewise/jp2/jp2.h"

#include "image_internal.h"

/* The JPEG 2000 decoder lives in the standalone quirewise-jp2 package; the
 * image package keeps only this shim so its decode dispatch and DICOM reader
 * can keep using the qwimage_jp2_* names and the base page view. */

/* Fills the base page view from a decoded image. Ownership of the pixel buffer
 * transfers to the caller (the base page contract frees it with free()). */
static int qwimage_jp2_fill_page(QwJp2Image *image, QwPageImage *out_page)
{
    memset(out_page, 0, sizeof(*out_page));
    if (image->pixels == NULL || image->width == 0u || image->height == 0u) {
        qwjp2_free(image);
        return QW_STATUS_ERR_DECODE;
    }
    out_page->data = image->pixels;
    out_page->size = image->size;
    out_page->kind = image->channels == QWJP2_CHANNELS_RGB24
                         ? QW_PAGE_IMAGE_RGB24
                         : QW_PAGE_IMAGE_GRAY8;
    out_page->width = image->width;
    out_page->height = image->height;
    image->pixels = NULL;
    return QW_STATUS_OK;
}

int qwimage_jp2_probe(const void *data, size_t size)
{
    return qwjp2_probe(data, size) == QW_STATUS_OK;
}

int qwimage_jp2_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwJp2Image image;
    if (out_page == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    {
        QwStatus rc = qwjp2_decode(data, size, &image);
        if (rc != QW_STATUS_OK) return rc;
    }
    return qwimage_jp2_fill_page(&image, out_page);
}

int qwimage_jp2_validate_structure(const void *data, size_t size)
{
    return qwjp2_validate_structure(data, size) == QW_STATUS_OK;
}

int qwimage_jp2_decode_internal_gray8(const void *data, size_t size,
                                      QwPageImage *out_page)
{
    QwJp2Image image;
    if (out_page == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    {
        QwStatus rc = qwjp2_decode(data, size, &image);
        if (rc != QW_STATUS_OK) return rc;
    }
    return qwimage_jp2_fill_page(&image, out_page);
}

int qwimage_jp2_decode_internal_gray8_reduced(const void *data, size_t size,
                                              uint8_t resolution_reduction,
                                              QwPageImage *out_page)
{
    QwJp2Image image;
    if (out_page == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    {
        QwStatus rc = qwjp2_decode_reduced(data, size, resolution_reduction,
                                           &image);
        if (rc != QW_STATUS_OK) return rc;
    }
    return qwimage_jp2_fill_page(&image, out_page);
}
