#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SF3_HEADER_SIZE 16u
#define SF3_IMAGE_ID 0x03u

int qwimage_sf3_probe(const void *data, size_t size)
{
    static const uint8_t magic[11] = {0x81u, 'S', 'F', '3', 0x00u, 0xE0u,
                                      0xD0u, 0x0Du, 0x0Au, 0x0Au, 0x00u};
    const uint8_t *bytes = (const uint8_t *)data;
    if (data == NULL || size < SF3_HEADER_SIZE) {
        return 0;
    }
    /* The identifier is ten octets followed by the format id. */
    return memcmp(bytes, magic, 10u) == 0 && bytes[10] == SF3_IMAGE_ID;
}

static uint32_t sf3_read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static unsigned sf3_channel_count(unsigned channels)
{
    switch (channels) {
    case 0x01: return 1u; /* V */
    case 0x02: return 2u; /* VA */
    case 0x03: return 3u; /* RGB */
    case 0x04: return 4u; /* RGBA */
    case 0x12: return 2u; /* AV */
    case 0x13: return 3u; /* BGR */
    case 0x14: return 4u; /* ABGR */
    case 0x24: return 4u; /* ARGB */
    case 0x34: return 4u; /* BGRA */
    case 0x44: return 4u; /* CMYK */
    case 0x54: return 4u; /* KYMC */
    default: return 0u;
    }
}

/* Returns the byte size of one channel sample for the given format, or 0. */
static size_t sf3_sample_size(unsigned format)
{
    switch (format) {
    case 0x01: return 1u;
    case 0x02: return 2u;
    case 0x04: return 4u;
    case 0x08: return 8u;
    case 0x11: return 1u;
    case 0x12: return 2u;
    case 0x14: return 4u;
    case 0x18: return 8u;
    case 0x22: return 2u;
    case 0x24: return 4u;
    case 0x28: return 8u;
    default: return 0u;
    }
}

int qwimage_sf3_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    unsigned channels;
    unsigned format;
    size_t channel_count;
    size_t sample_size;
    size_t pixel_count;
    size_t payload_offset;
    size_t payload_size;
    const uint8_t *payload;
    uint8_t *rgb;
    size_t index;

    if (!out_page || !qwimage_sf3_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = sf3_read_u32(bytes + SF3_HEADER_SIZE);
    height = sf3_read_u32(bytes + SF3_HEADER_SIZE + 4u);
    depth = sf3_read_u32(bytes + SF3_HEADER_SIZE + 8u);
    channels = bytes[SF3_HEADER_SIZE + 12u];
    format = bytes[SF3_HEADER_SIZE + 13u];
    if (width == 0u || height == 0u || depth != 1u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    channel_count = sf3_channel_count(channels);
    sample_size = sf3_sample_size(format);
    if (channel_count == 0u || sample_size == 0u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    /* 8-bit integers, 16-bit integers and 32-bit floats are decoded. */
    if (format != 0x11u && format != 0x12u && format != 0x24u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (channel_count != 1u && channel_count != 3u && channel_count != 4u) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    payload_offset = SF3_HEADER_SIZE + 14u;
    pixel_count = (size_t)width * (size_t)height;
    if (pixel_count > SIZE_MAX / (channel_count * sample_size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    payload_size = pixel_count * channel_count * sample_size;
    if (size - payload_offset < payload_size) {
        return QW_STATUS_ERR_FORMAT;
    }
    payload = bytes + payload_offset;
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (index = 0u; index < pixel_count; ++index) {
        const uint8_t *sample = payload + index * channel_count * sample_size;
        unsigned red;
        unsigned green;
        unsigned blue;
        if (format == 0x12u) {
            unsigned values[4] = {0u, 0u, 0u, 0u};
            size_t channel;
            for (channel = 0u; channel < channel_count && channel < 4u;
                 ++channel) {
                values[channel] = (unsigned)sample[channel * 2u] |
                                  ((unsigned)sample[channel * 2u + 1u] << 8u);
                values[channel] >>= 8u;
            }
            if (channel_count == 1u) {
                red = green = blue = values[0];
            } else if (channels == 0x13u) {
                red = values[2];
                green = values[1];
                blue = values[0];
            } else if (channels == 0x34u) {
                red = values[2];
                green = values[1];
                blue = values[0];
            } else {
                red = values[0];
                green = values[1];
                blue = values[2];
            }
        } else if (format == 0x11u) {
            if (channel_count == 1u) {
                red = green = blue = sample[0];
            } else if (channel_count == 3u) {
                if (channels == 0x13u) {
                    red = sample[2];
                    green = sample[1];
                    blue = sample[0];
                } else {
                    red = sample[0];
                    green = sample[1];
                    blue = sample[2];
                }
            } else {
                if (channels == 0x34u) {
                    red = sample[2];
                    green = sample[1];
                    blue = sample[0];
                } else {
                    red = sample[0];
                    green = sample[1];
                    blue = sample[2];
                }
            }
        } else {
            float values[3] = {0.0f, 0.0f, 0.0f};
            size_t channel;
            for (channel = 0u; channel < 3u && channel < channel_count;
                 ++channel) {
                float value;
                memcpy(&value, sample + channel * 4u, 4u);
                if (!(value > 0.0f)) {
                    value = 0.0f;
                } else if (value > 1.0f) {
                    value = 1.0f;
                }
                values[channel] = value;
            }
            if (channel_count == 1u) {
                values[1] = values[0];
                values[2] = values[0];
            }
            red = (unsigned)(values[0] * 255.0f + 0.5f);
            green = (unsigned)(values[1] * 255.0f + 0.5f);
            blue = (unsigned)(values[2] * 255.0f + 0.5f);
        }
        rgb[index * 3u] = (uint8_t)red;
        rgb[index * 3u + 1u] = (uint8_t)green;
        rgb[index * 3u + 2u] = (uint8_t)blue;
    }
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}