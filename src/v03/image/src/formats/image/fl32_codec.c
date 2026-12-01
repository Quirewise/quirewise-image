#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define FL32_HEADER_SIZE 16u

int qwimage_fl32_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return data != NULL && size >= FL32_HEADER_SIZE + 4u &&
           bytes[0] == 'F' && bytes[1] == 'L' && bytes[2] == '3' &&
           bytes[3] == '2';
}

static uint32_t fl32_read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static float fl32_read_float(const uint8_t *bytes)
{
    float value;
    memcpy(&value, bytes, 4u);
    return value;
}

int qwimage_fl32_decode_page(const void *data, size_t size,
                             QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t height;
    uint32_t width;
    uint32_t channels;
    size_t pixel_count;
    size_t sample_count;
    const uint8_t *payload;
    uint8_t *rgb;
    size_t index;

    if (!out_page || !qwimage_fl32_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    height = fl32_read_u32(bytes + 4u);
    width = fl32_read_u32(bytes + 8u);
    channels = fl32_read_u32(bytes + 12u);
    if (width == 0u || height == 0u || channels != 3u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * (size_t)height;
    if (pixel_count > (SIZE_MAX - FL32_HEADER_SIZE) / (3u * 4u)) {
        return QW_STATUS_ERR_FORMAT;
    }
    sample_count = pixel_count * 3u;
    if (size - FL32_HEADER_SIZE < sample_count * 4u) {
        return QW_STATUS_ERR_FORMAT;
    }
    payload = bytes + FL32_HEADER_SIZE;
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (index = 0u; index < pixel_count; ++index) {
        size_t channel;
        for (channel = 0u; channel < 3u; ++channel) {
            float value =
                fl32_read_float(payload + (index * 3u + channel) * 4u);
            if (!(value > 0.0f)) {
                value = 0.0f;
            } else if (value > 1.0f) {
                value = 1.0f;
            }
            rgb[index * 3u + channel] = (uint8_t)(value * 255.0f + 0.5f);
        }
    }
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}