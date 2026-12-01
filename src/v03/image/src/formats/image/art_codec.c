#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int qwimage_art_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    size_t stride;
    if (data == NULL || size < 8u) {
        return 0;
    }
    /* The size field (octets) sits in the first two octets. */
    {
        size_t declared = (size_t)bytes[0] | ((size_t)bytes[1] << 8);
        if (declared != 0u && declared != size) {
            return 0;
        }
    }
    width = (uint32_t)bytes[2] | ((uint32_t)bytes[3] << 8);
    height = (uint32_t)bytes[6] | ((uint32_t)bytes[7] << 8);
    if (width == 0u || height == 0u) {
        return 0;
    }
    stride = (((size_t)width + 7u) / 8u + 1u) & ~(size_t)1u;
    return size >= 8u + stride * height;
}

int qwimage_art_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    size_t stride;
    size_t pixel_count;
    uint8_t *rgb;
    size_t index;

    if (!out_page || !qwimage_art_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = (uint32_t)bytes[2] | ((uint32_t)bytes[3] << 8);
    height = (uint32_t)bytes[6] | ((uint32_t)bytes[7] << 8);
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    stride = (((size_t)width + 7u) / 8u + 1u) & ~(size_t)1u;
    pixel_count = (size_t)width * (size_t)height;
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (index = 0u; index < pixel_count; ++index) {
        size_t row = index / width;
        size_t column = index % width;
        const uint8_t *line = bytes + 8u + row * stride;
        unsigned bit = (unsigned)((line[column / 8u] >>
                                   (7u - (unsigned)(column % 8u))) &
                                  1u);
        uint8_t value = bit ? 255u : 0u;
        rgb[index * 3u] = value;
        rgb[index * 3u + 1u] = value;
        rgb[index * 3u + 2u] = value;
    }
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}