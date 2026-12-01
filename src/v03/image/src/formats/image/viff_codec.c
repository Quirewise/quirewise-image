#include "image_internal.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define VIFF_HEADER_SIZE 1024u
#define VIFF_MAX_PIXELS 20000000u

static uint32_t viff_u32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24u) | ((uint32_t)bytes[1] << 16u) |
           ((uint32_t)bytes[2] << 8u) | (uint32_t)bytes[3];
}

static float viff_float(const uint8_t *bytes)
{
    uint32_t bits = viff_u32(bytes);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static double viff_double(const uint8_t *bytes)
{
    uint64_t bits = ((uint64_t)viff_u32(bytes) << 32u) |
                    (uint64_t)viff_u32(bytes + 4u);
    double value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

int qwimage_viff_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return bytes != NULL && size >= VIFF_HEADER_SIZE && bytes[0] == 0xabu &&
           bytes[1] == 0x01u;
}

int qwimage_viff_decode_page(const void *data, size_t size,
                             QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint32_t bands;
    uint32_t storage;
    size_t sample_bytes;
    size_t plane_size;
    size_t pixel_count;
    uint8_t *pixels;
    size_t index;
    if (!out_page || !qwimage_viff_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = viff_u32(bytes + 520u);
    height = viff_u32(bytes + 524u);
    bands = viff_u32(bytes + 560u);
    storage = viff_u32(bytes + 564u);
    if (storage == 0u) {
        sample_bytes = 1u;
    } else if (storage == 1u) {
        sample_bytes = 1u;
    } else if (storage == 2u) {
        sample_bytes = 2u;
    } else if (storage == 3u || storage == 4u) {
        sample_bytes = 4u;
    } else if (storage == 5u) {
        sample_bytes = 8u;
    } else {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (storage == 0u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (width == 0u || height == 0u || width > 65535u || height > 65535u ||
        (uint64_t)width * height > VIFF_MAX_PIXELS) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (bands != 1u && bands != 3u && bands != 4u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / sample_bytes) {
        return QW_STATUS_ERR_FORMAT;
    }
    plane_size = pixel_count * sample_bytes;
    if (plane_size > size - VIFF_HEADER_SIZE ||
        (size_t)bands > (size - VIFF_HEADER_SIZE) / plane_size) {
        return QW_STATUS_ERR_FORMAT;
    }
    pixels = (uint8_t *)malloc(pixel_count * 3u);
    if (pixels == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (index = 0u; index < pixel_count; ++index) {
        uint8_t *out = pixels + index * 3u;
        size_t band;
        double values[4] = {0.0, 0.0, 0.0, 0.0};
        for (band = 0u; band < bands; ++band) {
            const uint8_t *sample = bytes + VIFF_HEADER_SIZE +
                                    band * plane_size + index * sample_bytes;
            double value;
            if (storage == 1u) {
                value = (double)sample[0] / 255.0;
            } else if (storage == 2u) {
                uint32_t raw = ((uint32_t)sample[0] << 8u) | sample[1];
                value = (double)raw / 65535.0;
            } else if (storage == 3u) {
                value = (double)(int32_t)viff_u32(sample) / 4294967295.0;
            } else if (storage == 4u) {
                value = (double)viff_float(sample);
            } else {
                value = viff_double(sample);
            }
            values[band] = value;
        }
        if (bands == 1u) {
            double gray = values[0];
            uint8_t level;
            if (gray < 0.0) gray = 0.0;
            if (gray > 1.0) gray = 1.0;
            level = (uint8_t)(gray * 255.0 + 0.5);
            out[0] = out[1] = out[2] = level;
        } else {
            int channel;
            for (channel = 0; channel < 3; ++channel) {
                double value = values[channel];
                if (value < 0.0) value = 0.0;
                if (value > 1.0) value = 1.0;
                out[channel] = (uint8_t)(value * 255.0 + 0.5);
            }
        }
    }
    out_page->data = pixels;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}