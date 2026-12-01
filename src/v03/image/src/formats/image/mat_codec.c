#include "image_internal.h"

#include "quirewise/base/compression.h"
#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAT_HEADER_SIZE 128u
#define MAT_MAX_PIXELS 20000000u

static uint32_t mat_u32(const uint8_t *bytes, int little_endian)
{
    if (little_endian) {
        return ((uint32_t)bytes[3] << 24u) | ((uint32_t)bytes[2] << 16u) |
               ((uint32_t)bytes[1] << 8u) | (uint32_t)bytes[0];
    }
    return ((uint32_t)bytes[0] << 24u) | ((uint32_t)bytes[1] << 16u) |
           ((uint32_t)bytes[2] << 8u) | (uint32_t)bytes[3];
}

static double mat_sample(const uint8_t *bytes, uint32_t type,
                         int little_endian)
{
    if (type == 2u) {
        return (double)bytes[0] / 255.0;
    }
    if (type == 8u) {
        return ((double)(int8_t)bytes[0] + 128.0) / 255.0;
    }
    if (type == 10u) {
        uint32_t value = little_endian
            ? ((uint32_t)bytes[1] << 8u | bytes[0])
            : ((uint32_t)bytes[0] << 8u | bytes[1]);
        return (double)value / 65535.0;
    }
    if (type == 11u) {
        int32_t value = little_endian
            ? (int16_t)((uint32_t)bytes[1] << 8u | bytes[0])
            : (int16_t)((uint32_t)bytes[0] << 8u | bytes[1]);
        return ((double)value + 32768.0) / 65535.0;
    }
    if (type == 12u || type == 13u) {
        uint32_t value = mat_u32(bytes, little_endian);
        if (type == 13u) {
            return ((double)(int32_t)value + 2147483648.0) / 4294967295.0;
        }
        return (double)value / 4294967295.0;
    }
    if (type == 7u) {
        uint32_t bits = mat_u32(bytes, little_endian);
        float value;
        memcpy(&value, &bits, sizeof(value));
        return (double)value;
    }
    if (type == 9u) {
        uint64_t low = mat_u32(bytes, little_endian);
        uint64_t high = mat_u32(bytes + 4u, little_endian);
        uint64_t bits = little_endian ? (high << 32u) | low
                                      : (low << 32u) | high;
        double value;
        memcpy(&value, &bits, sizeof(value));
        return value;
    }
    return 0.0;
}

static size_t mat_sample_bytes(uint32_t type)
{
    switch (type) {
    case 2u:
    case 8u:
        return 1u;
    case 10u:
    case 11u:
        return 2u;
    case 9u:
        return 8u;
    default:
        return 4u;
    }
}

int qwimage_mat_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return bytes != NULL && size > MAT_HEADER_SIZE &&
           memcmp(bytes, "MATLAB 5.0 MAT-file", 18u) == 0;
}

int qwimage_mat_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    int little_endian;
    uint32_t type;
    uint32_t body_size;
    const uint8_t *body;
    size_t body_end;
    size_t position = 0u;
    uint32_t dims[4] = {0u, 0u, 0u, 0u};
    uint32_t dim_count = 0u;
    const uint8_t *sample_data = NULL;
    uint32_t sample_type = 0u;
    size_t sample_size = 0u;
    uint8_t *inflated = NULL;
    uint8_t *pixels = NULL;
    size_t channel_count;
    size_t pixel_count;
    size_t sample_bytes;
    size_t channel;

    if (!out_page || !qwimage_mat_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (bytes[126] == 'I' && bytes[127] == 'M') {
        little_endian = 1;
    } else if (bytes[126] == 'M' && bytes[127] == 'I') {
        little_endian = 0;
    } else {
        return QW_STATUS_ERR_FORMAT;
    }
    type = mat_u32(bytes + MAT_HEADER_SIZE, little_endian);
    body_size = mat_u32(bytes + MAT_HEADER_SIZE + 4u, little_endian);
    if (body_size > size - MAT_HEADER_SIZE - 8u) {
        return QW_STATUS_ERR_FORMAT;
    }
    body = bytes + MAT_HEADER_SIZE + 8u;
    body_end = (size_t)body_size;
    if (type == 15u) {
        size_t capacity = 65536u;
        while (capacity <= 64u * 1024u * 1024u) {
            uint8_t *candidate = (uint8_t *)malloc(capacity);
            size_t produced = 0u;
            QwBaseCompressionInflateStatus inflate_status;
            if (candidate == NULL) {
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            inflate_status = qwbase_compression_inflate_zlib_bounded(
                body, (size_t)body_size, candidate, capacity, &produced);
            if (inflate_status == QWBASE_COMPRESSION_INFLATE_OUTPUT_FULL) {
                free(candidate);
                capacity *= 2u;
                continue;
            }
            if (inflate_status != QWBASE_COMPRESSION_INFLATE_OK) {
                free(candidate);
                return QW_STATUS_ERR_FORMAT;
            }
            inflated = candidate;
            body = inflated;
            body_end = produced;
            type = mat_u32(body, little_endian);
            body_size = mat_u32(body + 4u, little_endian);
            if (type != 14u || body_size > body_end - 8u) {
                free(inflated);
                return QW_STATUS_ERR_FORMAT;
            }
            body_end = (size_t)body_size;
            body += 8u;
            break;
        }
        if (inflated == NULL) {
            return QW_STATUS_ERR_FORMAT;
        }
    } else if (type != 14u) {
        return QW_STATUS_ERR_FORMAT;
    }
    while (position + 8u <= body_end) {
        uint32_t tag = mat_u32(body + position, little_endian);
        uint32_t element_type;
        size_t element_size;
        const uint8_t *element_data;
        if ((tag & 0xffff0000u) != 0u) {
            element_type = tag & 0xffffu;
            element_size = (tag >> 16u) & 0xffffu;
            element_data = body + position + 4u;
            position += 8u;
        } else {
            element_type = tag;
            element_size = mat_u32(body + position + 4u, little_endian);
            element_data = body + position + 8u;
            position += 8u + ((element_size + 7u) / 8u) * 8u;
        }
        if ((size_t)(element_data - body) + element_size > body_end) {
            break;
        }
        if (element_type == 5u) {
            dim_count = (uint32_t)(element_size / 4u);
            if (dim_count > 4u) dim_count = 4u;
            for (uint32_t i = 0u; i < dim_count; ++i) {
                dims[i] = mat_u32(element_data + i * 4u, little_endian);
            }
        } else if (sample_data == NULL &&
                   (element_type == 2u || element_type == 9u ||
                    element_type == 7u || element_type == 8u ||
                    element_type == 10u || element_type == 11u ||
                    element_type == 12u || element_type == 13u)) {
            sample_data = element_data;
            sample_type = element_type;
            sample_size = element_size;
        }
    }
    if (dims[0] == 0u || dims[1] == 0u || sample_data == NULL) {
        free(inflated);
        return QW_STATUS_ERR_FORMAT;
    }
    channel_count = dim_count >= 3u && dims[2] != 0u ? dims[2] : 1u;
    if (channel_count > 4u ||
        (uint64_t)dims[0] * dims[1] > MAT_MAX_PIXELS) {
        free(inflated);
        return QW_STATUS_ERR_FORMAT;
    }
    pixel_count = (size_t)dims[0] * dims[1];
    sample_bytes = mat_sample_bytes(sample_type);
    if (pixel_count > SIZE_MAX / sample_bytes ||
        pixel_count * sample_bytes > sample_size ||
        (channel_count > 1u &&
         pixel_count * channel_count > sample_size / sample_bytes)) {
        free(inflated);
        return QW_STATUS_ERR_FORMAT;
    }
    pixels = (uint8_t *)malloc(pixel_count * 3u);
    if (pixels == NULL) {
        free(inflated);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (size_t index = 0u; index < pixel_count; ++index) {
        size_t row = index % dims[0];
        size_t column = index / dims[0];
        uint8_t *out = pixels + (row * dims[1] + column) * 3u;
        for (channel = 0u; channel < 3u; ++channel) {
            size_t sample_index = index;
            double value;
            if (channel < channel_count) {
                sample_index = index + channel * pixel_count;
            }
            value = mat_sample(sample_data + sample_index * sample_bytes,
                               sample_type, little_endian);
            if (value < 0.0) value = 0.0;
            if (value > 1.0) value = 1.0;
            out[channel] = (uint8_t)(value * 255.0 + 0.5);
        }
    }
    free(inflated);
    out_page->data = pixels;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = dims[1];
    out_page->height = dims[0];
    return QW_STATUS_OK;
}