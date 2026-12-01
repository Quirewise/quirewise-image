/* First-party DPX (SMPTE 268M) decoder: file information header + image
 * element, supporting descriptor 50/51 (RGB/RGBA) and 1/2 (single channel) at
 * 8 and 16 bits per component, honouring the end-of-line padding. */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DPX_MAX_PIXELS 20000000u

int qwimage_dpx_probe(const void *data, size_t size)
{
    return data != NULL && size >= 2048u &&
           (memcmp(data, "SDPX", 4u) == 0 || memcmp(data, "XPDS", 4u) == 0);
}

static uint32_t dpx_read_u32(const uint8_t *bytes, int big_endian)
{
    return big_endian
        ? ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
              ((uint32_t)bytes[2] << 8) | bytes[3]
        : (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
              ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint16_t dpx_read_u16(const uint8_t *bytes, int big_endian)
{
    return big_endian ? (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1])
                      : (uint16_t)(((uint16_t)bytes[1] << 8) | bytes[0]);
}

int qwimage_dpx_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    int big_endian;
    uint32_t data_offset;
    uint32_t width;
    uint32_t height;
    uint16_t elements;
    uint8_t descriptor;
    uint8_t bit_size;
    uint32_t element_offset;
    uint32_t eol_padding;
    size_t components;
    size_t bytes_per_component;
    size_t pixel_count;
    size_t row_bytes;
    size_t output_size;
    uint8_t *rgb;
    uint32_t y;

    if (!out_page || !qwimage_dpx_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    big_endian = memcmp(bytes, "SDPX", 4u) == 0;
    data_offset = dpx_read_u32(bytes + 4u, big_endian);
    elements = dpx_read_u16(bytes + 770u, big_endian);
    width = dpx_read_u32(bytes + 772u, big_endian);
    height = dpx_read_u32(bytes + 776u, big_endian);
    descriptor = bytes[800];
    bit_size = bytes[803];
    element_offset = dpx_read_u32(bytes + 808u, big_endian);
    eol_padding = dpx_read_u32(bytes + 812u, big_endian);
    if (elements == 0u || width == 0u || height == 0u ||
        width > 1000000u || height > 1000000u ||
        !qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (descriptor == 50u || descriptor == 51u) {
        components = descriptor == 50u ? 3u : 4u;
    } else if (descriptor == 1u || descriptor == 2u || descriptor == 6u) {
        components = 1u;
    } else {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (bit_size != 8u && bit_size != 10u && bit_size != 12u &&
        bit_size != 16u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (bit_size == 10u && components != 3u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    bytes_per_component = bit_size / 8u;
    if (element_offset == 0u) element_offset = data_offset;
    if (element_offset >= size) return QW_STATUS_ERR_FORMAT;
    if (bit_size == 10u) {
        row_bytes = (size_t)width * 4u;
    } else if (bit_size == 12u) {
        row_bytes = (size_t)width * components * 2u;
    } else {
        row_bytes = (size_t)width * components * bytes_per_component;
    }
    if (row_bytes > SIZE_MAX - eol_padding) return QW_STATUS_ERR_FORMAT;
    if (height > SIZE_MAX / (row_bytes + eol_padding)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if ((uint64_t)height * (row_bytes + eol_padding) >
        (uint64_t)size - element_offset) {
        return QW_STATUS_ERR_FORMAT;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (y = 0u; y < height; ++y) {
        const uint8_t *row = bytes + element_offset +
                             (size_t)y * (row_bytes + eol_padding);
        uint32_t x;
        for (x = 0u; x < width; ++x) {
            uint8_t values[4] = {0u, 0u, 0u, 255u};
            size_t c;
            if (bit_size == 12u) {
                for (c = 0u; c < components; ++c) {
                    const uint8_t *sample =
                        row + ((size_t)x * components + c) * 2u;
                    uint32_t word = dpx_read_u16(sample, big_endian);
                    values[c] = (uint8_t)(((word >> 4u) * 255u + 2047u) /
                                          4095u);
                }
            } else if (bit_size == 10u) {
                uint32_t word = dpx_read_u32(row + (size_t)x * 4u,
                                             big_endian);
                values[0] = (uint8_t)((((word >> 22u) & 1023u) * 255u +
                                       511u) / 1023u);
                values[1] = (uint8_t)((((word >> 12u) & 1023u) * 255u +
                                       511u) / 1023u);
                values[2] = (uint8_t)((((word >> 2u) & 1023u) * 255u +
                                       511u) / 1023u);
            } else {
                for (c = 0u; c < components; ++c) {
                    const uint8_t *sample =
                        row + ((size_t)x * components + c) * bytes_per_component;
                    if (bit_size == 8u) {
                        values[c] = sample[0];
                    } else {
                        uint32_t value = dpx_read_u16(sample, big_endian);
                        values[c] = (uint8_t)((value * 255u + 32767u) / 65535u);
                    }
                }
            }
            {
                uint8_t alpha = components == 4u ? values[3] : 255u;
                size_t out = (size_t)y * width * 3u + (size_t)x * 3u;
                uint8_t red = values[0];
                uint8_t green = components == 1u ? values[0] : values[1];
                uint8_t blue = components == 1u ? values[0] : values[2];
                rgb[out] = (uint8_t)((red * alpha + 255u * (255u - alpha) +
                                      127u) / 255u);
                rgb[out + 1u] = (uint8_t)((green * alpha +
                                           255u * (255u - alpha) + 127u) / 255u);
                rgb[out + 2u] = (uint8_t)((blue * alpha +
                                           255u * (255u - alpha) + 127u) / 255u);
            }
        }
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}