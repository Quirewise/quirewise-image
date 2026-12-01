#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* IPL (Image Processing Lab) images: a 44-byte header followed by planar
 * 16-bit little-endian samples, one plane per channel. ImageMagick writes
 * 16-bit RGB; the 8-bit conversion drops the low byte. */

static uint32_t ipl_u32_le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

int qwimage_ipl_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint32_t channels;
    if (data == NULL || size < 44u) {
        return 0;
    }
    if (bytes[0] != 'i' || bytes[1] != 'i' || bytes[2] != 'i' ||
        bytes[3] != 'i') {
        return 0;
    }
    width = ipl_u32_le(bytes + 20u);
    height = ipl_u32_le(bytes + 24u);
    channels = ipl_u32_le(bytes + 28u);
    return width > 0u && height > 0u && channels >= 1u && channels <= 4u;
}

int qwimage_ipl_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint32_t channels;
    size_t pixel_count;
    size_t needed;
    uint8_t *rgb;
    size_t index;

    if (!out_page || !qwimage_ipl_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = ipl_u32_le(bytes + 20u);
    height = ipl_u32_le(bytes + 24u);
    channels = ipl_u32_le(bytes + 28u);
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * (size_t)height;
    if (channels > 4u || pixel_count > (SIZE_MAX / channels) / 2u) {
        return QW_STATUS_ERR_FORMAT;
    }
    needed = pixel_count * channels * 2u;
    if (size - 44u < needed) {
        return QW_STATUS_ERR_FORMAT;
    }
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (index = 0u; index < pixel_count; ++index) {
        size_t channel;
        for (channel = 0u; channel < 3u; ++channel) {
            size_t plane = channel < channels ? channel : channels - 1u;
            const uint8_t *sample =
                bytes + 44u + (plane * pixel_count + index) * 2u;
            rgb[index * 3u + channel] = sample[1];
        }
    }
    memset(out_page, 0, sizeof(*out_page));
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    return QW_STATUS_OK;
}