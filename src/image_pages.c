#include "image_reader.h"

#include "quirewise/png/png.h"

#include "image_internal.h"
#include "tiff_decode.h"

#include <stdlib.h>
#include <string.h>

int qwimage_reader_page_count(const void *data, size_t size,
                              size_t *out_count)
{
    size_t count = 0u;
    if (data == NULL || size == 0u || out_count == NULL) {
        return QWIMAGE_READER_ERR_INVALID_ARGUMENT;
    }
    if (qwimage_apng_frame_count((const uint8_t *)data, size, &count) ==
            QW_STATUS_OK &&
        count > 1u) {
        *out_count = count;
        return QWIMAGE_READER_OK;
    }
    if (qwimage_tiff_page_count((const uint8_t *)data, size, &count) ==
            QW_STATUS_OK &&
        count > 1u) {
        *out_count = count;
        return QWIMAGE_READER_OK;
    }
    if (qwimage_gif_frame_count((const uint8_t *)data, size, &count) ==
            QW_STATUS_OK &&
        count > 1u) {
        *out_count = count;
        return QWIMAGE_READER_OK;
    }
    if (qwimage_dcm_frame_count((const uint8_t *)data, size, &count) ==
            QW_STATUS_OK &&
        count > 1u) {
        *out_count = count;
        return QWIMAGE_READER_OK;
    }
    if (qwimage_dcx_page_count((const uint8_t *)data, size, &count) ==
            QW_STATUS_OK &&
        count > 1u) {
        *out_count = count;
        return QWIMAGE_READER_OK;
    }
    {
        int layers = qwimage_psd_layer_count(data, size);
        if (layers > 0) {
            *out_count = 1u + (size_t)layers;
            return QWIMAGE_READER_OK;
        }
    }
    *out_count = 1u;
    return QWIMAGE_READER_OK;
}

int qwimage_reader_page_png(const void *data, size_t size, size_t index,
                            uint8_t **out, size_t *out_size,
                            uint32_t *out_width, uint32_t *out_height)
{
    QwPageImage page;
    uint8_t *png;
    size_t bound;
    size_t png_size = 0u;
    if (data == NULL || size == 0u || out == NULL || out_size == NULL ||
        out_width == NULL || out_height == NULL) {
        return QWIMAGE_READER_ERR_INVALID_ARGUMENT;
    }
    memset(&page, 0, sizeof(page));
    {
        int psd_layers = qwimage_psd_layer_count(data, size);
        if (psd_layers > 0) {
            int status = index == 0u
                             ? qwimage_psd_decode_page(data, size, &page)
                             : qwimage_psd_decode_layer(
                                   data, size, index - 1u, &page);
            if (status != QW_STATUS_OK) {
                memset(&page, 0, sizeof(page));
            }
        }
    }
    if (page.data == NULL &&
        qwimage_apng_decode_frame(data, size, index, &page) != QW_STATUS_OK) {
        memset(&page, 0, sizeof(page));
    }
    if (page.data == NULL &&
        qwimage_tiff_decode_page((const uint8_t *)data, size, index,
                                 &page) != QW_STATUS_OK) {
        /* Not a TIFF page: try GIF animation frames. */
        memset(&page, 0, sizeof(page));
        if (qwimage_gif_decode_frame(data, size, index, &page) !=
            QW_STATUS_OK) {
            memset(&page, 0, sizeof(page));
            if (qwimage_dcm_decode_frame(data, size, index, &page) !=
                QW_STATUS_OK) {
                memset(&page, 0, sizeof(page));
                if (qwimage_dcx_decode_page(data, size, index, &page) !=
                    QW_STATUS_OK) {
                    return QWIMAGE_READER_ERR_FORMAT;
                }
            }
        }
    }
    if (page.kind != QW_PAGE_IMAGE_RGB24 || page.width == 0u ||
        page.height == 0u) {
        qwimage_release_page(&page);
        return QWIMAGE_READER_ERR_FORMAT;
    }
    bound = qwpng_rgb8_bound(page.width, page.height);
    if (bound == 0u) {
        qwimage_release_page(&page);
        return QWIMAGE_READER_ERR_RESOURCE_LIMIT;
    }
    png = (uint8_t *)malloc(bound);
    if (png == NULL) {
        qwimage_release_page(&page);
        return QWIMAGE_READER_ERR_OUT_OF_MEMORY;
    }
    if (qwpng_encode_rgb8(page.data, page.width, page.height, png,
                                bound, &png_size) != QW_STATUS_OK) {
        free(png);
        qwimage_release_page(&page);
        return QWIMAGE_READER_ERR_DECODE;
    }
    *out_width = page.width;
    *out_height = page.height;
    qwimage_release_page(&page);
    *out = png;
    *out_size = png_size;
    return QWIMAGE_READER_OK;
}