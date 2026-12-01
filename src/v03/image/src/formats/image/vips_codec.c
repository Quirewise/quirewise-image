#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define VIPS_HEADER_SIZE 64u

int qwimage_vips_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return data != NULL && size >= VIPS_HEADER_SIZE && bytes[0] == 0x08u &&
           bytes[1] == 0xF2u && bytes[2] == 0xA6u && bytes[3] == 0xB6u;
}

static uint32_t vips_read_u32_be(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

int qwimage_vips_decode_page(const void *data, size_t size,
                             QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint32_t bands;
    uint32_t format;
    uint32_t coding;
    size_t pixel_count;
    size_t sample_bytes;
    const uint8_t *pixels;
    uint8_t *rgb;
    size_t index;

    if (!out_page || !qwimage_vips_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = vips_read_u32_be(bytes + 4u);
    height = vips_read_u32_be(bytes + 8u);
    bands = vips_read_u32_be(bytes + 12u);
    format = vips_read_u32_be(bytes + 16u);
    coding = vips_read_u32_be(bytes + 20u);
    /* Only the uncompressed native format with uchar samples is decoded. */
    if (coding != 0u || format != 0u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (bands != 1u && bands != 3u && bands != 4u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (width == 0u || height == 0u ||
        !qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    sample_bytes = 1u;
    pixel_count = (size_t)width * (size_t)height;
    if (pixel_count > (SIZE_MAX - VIPS_HEADER_SIZE) / bands ||
        size - VIPS_HEADER_SIZE < pixel_count * bands * sample_bytes) {
        return QW_STATUS_ERR_FORMAT;
    }
    pixels = bytes + VIPS_HEADER_SIZE;
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (index = 0u; index < pixel_count; ++index) {
        if (bands == 1u) {
            uint8_t gray = pixels[index];
            rgb[index * 3u] = gray;
            rgb[index * 3u + 1u] = gray;
            rgb[index * 3u + 2u] = gray;
        } else {
            rgb[index * 3u] = pixels[index * bands];
            rgb[index * 3u + 1u] = pixels[index * bands + 1u];
            rgb[index * 3u + 2u] = pixels[index * bands + 2u];
        }
    }
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}