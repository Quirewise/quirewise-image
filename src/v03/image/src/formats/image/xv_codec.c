#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int qwimage_xv_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return data != NULL && size >= 1024u && bytes[0] == 0xABu &&
           bytes[1] == 0x01u;
}

static uint32_t xv_read_u32_be(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

int qwimage_xv_decode_page(const void *data, size_t size,
                           QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    size_t pixel_count;
    const uint8_t *pixels;
    uint8_t *rgb;
    size_t index;

    if (!out_page || !qwimage_xv_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    /* Xv thumbnails keep the dimensions as big-endian 32-bit values at
     * offset 520 (width) and 524 (height) inside the 1024-byte header. */
    width = xv_read_u32_be(bytes + 520u);
    height = xv_read_u32_be(bytes + 524u);
    if (width == 0u || height == 0u ||
        !qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * (size_t)height;
    if (size - 1024u < pixel_count * 3u) {
        return QW_STATUS_ERR_FORMAT;
    }
    pixels = bytes + 1024u;
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    /* The Xv thumbnail stores one 8-bit plane per colour channel. */
    for (index = 0u; index < pixel_count; ++index) {
        rgb[index * 3u] = pixels[index];
        rgb[index * 3u + 1u] = pixels[pixel_count + index];
        rgb[index * 3u + 2u] = pixels[pixel_count * 2u + index];
    }
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}