#include "image_internal.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define OTB_MAX_PIXELS 20000000u

typedef struct QwOtbHeader {
    uint32_t width;
    uint32_t height;
    size_t header_size;
} QwOtbHeader;

static int otb_read_header(const uint8_t *bytes, size_t size, QwOtbHeader *h)
{
    if (bytes == NULL || h == NULL || size < 4u) {
        return 0;
    }
    if (bytes[0] == 0x00u) {
        /* Small header: type, 8-bit columns, 8-bit rows, depth. */
        h->width = bytes[1];
        h->height = bytes[2];
        h->header_size = 4u;
    } else if (bytes[0] == 0x10u && size >= 6u) {
        /* Large header: 16-bit big-endian columns and rows. */
        h->width = ((uint32_t)bytes[1] << 8u) | bytes[2];
        h->height = ((uint32_t)bytes[3] << 8u) | bytes[4];
        h->header_size = 6u;
    } else {
        return 0;
    }
    if (h->width == 0u || h->height == 0u ||
        (uint64_t)h->width * h->height > OTB_MAX_PIXELS) {
        return 0;
    }
    if (h->height > SIZE_MAX / (((size_t)h->width + 7u) / 8u)) {
        return 0;
    }
    return h->header_size +
               (size_t)h->height * (((size_t)h->width + 7u) / 8u) ==
           size;
}

int qwimage_otb_probe(const void *data, size_t size)
{
    QwOtbHeader header;
    return otb_read_header((const uint8_t *)data, size, &header);
}

int qwimage_otb_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwOtbHeader header;
    size_t row_bytes;
    size_t pixel_count;
    uint8_t *pixels;
    size_t y;
    if (!out_page || !otb_read_header(bytes, size, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(out_page, 0, sizeof(*out_page));
    row_bytes = ((size_t)header.width + 7u) / 8u;
    pixel_count = (size_t)header.width * header.height;
    pixels = (uint8_t *)malloc(pixel_count * 3u);
    if (pixels == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (y = 0u; y < header.height; ++y) {
        const uint8_t *row = bytes + header.header_size + y * row_bytes;
        size_t x;
        for (x = 0u; x < header.width; ++x) {
            /* 1 bits paint black. */
            uint8_t level =
                (row[x >> 3] & (0x80u >> (x & 7u))) ? 0u : 255u;
            uint8_t *out = pixels + (y * header.width + x) * 3u;
            out[0] = out[1] = out[2] = level;
        }
    }
    out_page->data = pixels;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = header.width;
    out_page->height = header.height;
    return QW_STATUS_OK;
}