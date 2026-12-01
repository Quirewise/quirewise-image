#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint32_t apng_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t index;
    for (index = 0u; index < size; ++index) {
        unsigned bit;
        crc ^= data[index];
        for (bit = 0u; bit < 8u; ++bit) {
            crc = (crc >> 1u) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t apng_read_u32_be(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

static void apng_write_u32_be(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)((value >> 24) & 0xFFu);
    bytes[1] = (uint8_t)((value >> 16) & 0xFFu);
    bytes[2] = (uint8_t)((value >> 8) & 0xFFu);
    bytes[3] = (uint8_t)(value & 0xFFu);
}

int qwimage_apng_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 8u;
    if (data == NULL || size < 16u ||
        memcmp(bytes, "\x89PNG\r\n\x1a\n", 8u) != 0) {
        return 0;
    }
    while (position + 12u <= size) {
        uint32_t length = apng_read_u32_be(bytes + position);
        const uint8_t *type = bytes + position + 4u;
        if (memcmp(type, "IDAT", 4u) == 0 || memcmp(type, "IEND", 4u) == 0) {
            return 0;
        }
        if (memcmp(type, "acTL", 4u) == 0) {
            return 1;
        }
        if ((size_t)length > size - position - 12u) {
            return 0;
        }
        position += 12u + (size_t)length;
    }
    return 0;
}

int qwimage_apng_frame_count(const uint8_t *data, size_t size,
                             size_t *out_count)
{
    const uint8_t *bytes = data;
    size_t position = 8u;
    if (!qwimage_apng_probe(data, size) || out_count == NULL) {
        return QW_STATUS_ERR_FORMAT;
    }
    while (position + 12u <= size) {
        uint32_t length = apng_read_u32_be(bytes + position);
        const uint8_t *type = bytes + position + 4u;
        if (memcmp(type, "acTL", 4u) == 0 && length >= 4u) {
            *out_count = apng_read_u32_be(bytes + position + 8u);
            return *out_count > 0u ? QW_STATUS_OK : QW_STATUS_ERR_FORMAT;
        }
        if ((size_t)length > size - position - 12u) {
            break;
        }
        position += 12u + (size_t)length;
    }
    return QW_STATUS_ERR_FORMAT;
}

/* Writes one PNG chunk into the buffer at *position. */
static void apng_put_chunk(uint8_t *buffer, size_t *position,
                           const char *type, const uint8_t *payload,
                           size_t payload_size)
{
    uint32_t crc;
    apng_write_u32_be(buffer + *position, (uint32_t)payload_size);
    memcpy(buffer + *position + 4u, type, 4u);
    if (payload_size > 0u) {
        memcpy(buffer + *position + 8u, payload, payload_size);
    }
    crc = apng_crc32(buffer + *position + 4u, 4u + payload_size);
    apng_write_u32_be(buffer + *position + 8u + payload_size, crc);
    *position += 12u + payload_size;
}

int qwimage_apng_decode_frame(const void *data, size_t size, size_t index,
                              QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 8u;
    uint8_t ihdr[13];
    int have_ihdr = 0;
    const uint8_t *palette = NULL;
    size_t palette_size = 0u;
    const uint8_t *transparency = NULL;
    size_t transparency_size = 0u;
    const uint8_t *frame_data = NULL;
    size_t frame_size = 0u;
    size_t frame_number = 0u;
    size_t target = index;
    size_t frame_w = 0u;
    size_t frame_h = 0u;
    size_t width = 0u;
    size_t height = 0u;
    size_t out_size;
    uint8_t *assembled;
    size_t assembled_size;
    size_t write_position = 0u;
    int rc;

    if (!out_page || !qwimage_apng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    /* First pass: header, palette and the requested frame payload. */
    while (position + 12u <= size) {
        uint32_t length = apng_read_u32_be(bytes + position);
        const uint8_t *type = bytes + position + 4u;
        const uint8_t *payload = bytes + position + 8u;
        if ((size_t)length > size - position - 12u) {
            return QW_STATUS_ERR_FORMAT;
        }
        if (memcmp(type, "IHDR", 4u) == 0 && length >= 13u) {
            memcpy(ihdr, payload, 13u);
            have_ihdr = 1;
            width = apng_read_u32_be(ihdr);
            height = apng_read_u32_be(ihdr + 4u);
        } else if (memcmp(type, "PLTE", 4u) == 0) {
            palette = payload;
            palette_size = length;
        } else if (memcmp(type, "tRNS", 4u) == 0) {
            transparency = payload;
            transparency_size = length;
        } else if (memcmp(type, "fcTL", 4u) == 0) {
            if (frame_number == target) {
                frame_size = 0u;
                frame_data = NULL;
                if (length >= 12u) {
                    frame_w = apng_read_u32_be(payload + 4u);
                    frame_h = apng_read_u32_be(payload + 8u);
                }
            }
            frame_number++;
        } else if (memcmp(type, "IDAT", 4u) == 0 ||
                   memcmp(type, "fdAT", 4u) == 0) {
            size_t data_offset =
                memcmp(type, "fdAT", 4u) == 0 ? 4u : 0u;
            if (length >= data_offset && frame_number - 1u == target &&
                frame_data == NULL) {
                frame_data = payload + data_offset;
                frame_size = (size_t)length - data_offset;
            }
        } else if (memcmp(type, "IEND", 4u) == 0) {
            break;
        }
        position += 12u + (size_t)length;
    }
    if (!have_ihdr || width == 0u || height == 0u || frame_data == NULL ||
        frame_size == 0u) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (palette_size > SIZE_MAX - 4096u ||
        frame_size > SIZE_MAX - palette_size - 4096u) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    assembled_size = 8u + 25u + 12u + palette_size + 12u +
                     transparency_size + 12u + frame_size + 12u;
    assembled = (uint8_t *)malloc(assembled_size);
    if (assembled == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(assembled, "\x89PNG\r\n\x1a\n", 8u);
    write_position = 8u;
    if (frame_w > 0u && frame_h > 0u) {
        apng_write_u32_be(ihdr, (uint32_t)frame_w);
        apng_write_u32_be(ihdr + 4u, (uint32_t)frame_h);
    }
    apng_put_chunk(assembled, &write_position, "IHDR", ihdr, 13u);
    if (palette != NULL && palette_size > 0u) {
        apng_put_chunk(assembled, &write_position, "PLTE", palette,
                       palette_size);
    }
    if (transparency != NULL && transparency_size > 0u) {
        apng_put_chunk(assembled, &write_position, "tRNS", transparency,
                       transparency_size);
    }
    apng_put_chunk(assembled, &write_position, "IDAT", frame_data, frame_size);
    apng_put_chunk(assembled, &write_position, "IEND", NULL, 0u);
    out_size = write_position;
    rc = qwimage_png_decode_page(assembled, out_size, out_page);
    free(assembled);
    return rc;
}