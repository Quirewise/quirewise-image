/*
 * TIFF adapter for the standalone quirewise-tiff package.
 *
 * All TIFF/BigTIFF parsing, directory chains, strip/tile decoding, colour
 * conversion, compression and encoding now live in the standalone package.
 * This file only maps Image's internal entry points onto the public TIFF API:
 *
 *   qwimage_tiff_probe      -> qwtiff_probe
 *   qwimage_tiff_page_count -> qwtiff_page_count
 *   qwimage_tiff_page_info  -> qwtiff_page_info (private metadata bridge)
 *   qwimage_tiff_decode_page-> qwtiff_decode_page
 *   qwimage_tiff_encode     -> qwtiff_encode_image (default options)
 *
 * The previous in-tree TIFF reader/writer (tiff_parse.c, tiff_decode.c and the
 * TIFF block of image_encode.c) was removed after the standalone package
 * passed the equivalence and negative-path suites (the TIFF/format-family migration).
 *
 * Ownership: qwtiff_decode_page() returns a C-heap pixel buffer; it is moved
 * into QwPageImage and released exactly once by qwimage_release_page(). The
 * encoded stream returned by qwtiff_encode_image() is a C-heap buffer adopted
 * by the public encode contract and released by qwimage_pixels_buffer_release().
 * Both package paths use the normal C allocator (the same convention as the
 * PNG/JPEG/WebP adapters).
 *
 * Error contract: QwStatus values are passed through unchanged. Compared with
 * the removed in-tree decoder, corrupt/truncated headers and directories now
 * report FORMAT instead of the old catch-all DECODE, an out-of-range page
 * index reports INVALID_ARGUMENT, and the two documented TIFF-package corrections
 * (CCITT WhiteIsZero, CMYK+JPEG early return) apply.
 */

#include "adapters.h"
#include "tiff_adapter.h"

#include "quirewise/tiff/tiff.h"

#include <stdlib.h>
#include <string.h>

int qwimage_tiff_probe(const void *data, size_t size)
{
    return qwtiff_probe(data, size);
}

int qwimage_tiff_page_count(const uint8_t *data, size_t size,
                            size_t *out_count)
{
    size_t count = 0u;
    QwStatus status;

    if (out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (data == NULL || size == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qwtiff_page_count(data, size, &count);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    *out_count = count;
    return QW_STATUS_OK;
}

int qwimage_tiff_page_info(const uint8_t *data, size_t size, size_t page_index,
                           QwTiffPageInfo *out_info)
{
    if (out_info == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_info, 0, sizeof(*out_info));
    if (data == NULL || size == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return (int)qwtiff_page_info(data, size, page_index, out_info);
}

int qwimage_tiff_decode_page(const uint8_t *data, size_t size,
                             size_t page_index, QwPageImage *out_page)
{
    QwTiffImage decoded;
    QwStatus status;
    int kind;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));
    status = qwtiff_decode_page(data, size, page_index, &decoded);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    switch (decoded.format) {
    case QW_TIFF_PIXEL_GRAY8:
        kind = QW_PAGE_IMAGE_GRAY8;
        break;
    case QW_TIFF_PIXEL_RGB24:
        kind = QW_PAGE_IMAGE_RGB24;
        break;
    case QW_TIFF_PIXEL_RGBA32:
        kind = QW_PAGE_IMAGE_RGBA32;
        break;
    default:
        qwtiff_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    if (decoded.pixels == NULL || decoded.width == 0u || decoded.height == 0u ||
        decoded.size == 0u) {
        qwtiff_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = decoded.pixels;
    out_page->size = decoded.size;
    out_page->width = decoded.width;
    out_page->height = decoded.height;
    out_page->kind = kind;
    decoded.pixels = NULL;
    qwtiff_image_free(&decoded);
    return QW_STATUS_OK;
}

int qwimage_tiff_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    QwTiffImage page;
    QwTiffEncodeOptions options;
    QwStatus status;
    uint8_t *packed = NULL;
    const uint8_t *source;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    size_t channels;
    size_t row_bytes;
    size_t row;

    if (image == NULL || image->pixels == NULL || out_data == NULL ||
        out_size == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_data = NULL;
    *out_size = 0u;
    if (image->width == 0u || image->height == 0u) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (image->format == QWIMAGE_PIXEL_GRAY8) {
        channels = 1u;
    } else if (image->format == QWIMAGE_PIXEL_RGB24) {
        channels = 3u;
    } else {
        return (int)QW_STATUS_ERR_UNSUPPORTED;
    }
    if ((size_t)image->width > SIZE_MAX / channels) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    row_bytes = (size_t)image->width * channels;
    if (image->stride < row_bytes ||
        (size_t)image->height > SIZE_MAX / image->stride) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (image->size < image->stride * (size_t)image->height) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    source = image->pixels;
    if (image->stride != row_bytes) {
        size_t packed_size = row_bytes * (size_t)image->height;
        packed = (uint8_t *)malloc(packed_size ? packed_size : 1u);
        if (packed == NULL) {
            return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (row = 0u; row < (size_t)image->height; ++row) {
            memcpy(packed + row * row_bytes,
                   image->pixels + row * image->stride, row_bytes);
        }
        source = packed;
    }
    memset(&page, 0, sizeof(page));
    page.pixels = (uint8_t *)source;
    page.size = row_bytes * (size_t)image->height;
    page.width = image->width;
    page.height = image->height;
    page.channels = (uint32_t)channels;
    page.format = channels == 1u ? QW_TIFF_PIXEL_GRAY8 : QW_TIFF_PIXEL_RGB24;
    page.orientation = 1u;
    page.page_index = 0u;
    page.page_count = 1u;
    /* Default options reproduce the historical Image writer: classic TIFF,
     * little endian, one strip, Deflate when it shrinks the strip. */
    qwtiff_encode_options_default(&options);
    status = qwtiff_encode_image(&page, &options, &encoded, &encoded_size);
    free(packed);
    if (status != QW_STATUS_OK) {
        qwtiff_buffer_free(encoded);
        return (int)status;
    }
    if (encoded == NULL || encoded_size == 0u) {
        qwtiff_buffer_free(encoded);
        return (int)QW_STATUS_ERR_FORMAT;
    }
    *out_data = encoded;
    *out_size = encoded_size;
    return (int)QW_STATUS_OK;
}
