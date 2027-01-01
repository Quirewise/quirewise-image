/*
 * TGA adapter for the standalone quirewise-tga package.
 *
 * The package owns TGA header/palette/RLE/origin decoding and the historical
 * uncompressed 24-bit writer. Image maps the decoded RGB24 page and packs
 * padded encode rows for the package's tight-raster contract.
 */

#include "adapters.h"
#include "adapter_encode.h"
#include "image_internal.h"

#include "quirewise/tga/tga.h"

#include <stdlib.h>
#include <string.h>

int qwimage_tga_probe(const void *data, size_t size)
{
    return qwtga_probe(data, size);
}

int qwimage_tga_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwTgaImage decoded;
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));
    status = qwtga_decode(data, size, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    if (decoded.format != QW_TGA_PIXEL_RGB24) {
        qwtga_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = decoded.pixels;
    out_page->size = decoded.size;
    out_page->width = decoded.width;
    out_page->height = decoded.height;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    decoded.pixels = NULL;
    qwtga_image_free(&decoded);
    return QW_STATUS_OK;
}

int qwimage_tga_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size)
{
    QwTgaImage source;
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
                        ? QW_TGA_PIXEL_GRAY8 : QW_TGA_PIXEL_RGB24;
    status = qwtga_encode(&source, out_data, out_size);
    if (owned) free(tight);
    return (int)status;
}
