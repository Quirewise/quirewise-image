/* First-party CALS (Type 1) decoder: a 2048-byte ASCII header followed by a
 * CCITT Group 4 bilevel raster. The raster size comes from the "rpelcnt"
 * field; the Group 4 codec already lives in quirewise-base. */

#include "image_internal.h"

#include "quirewise/ccitt/ccitt.h"
#include "quirewise/types/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CALS_HEADER_SIZE 2048u
#define CALS_MAX_PIXELS 20000000u

int qwimage_cals_probe(const void *data, size_t size)
{
    return data != NULL && size > CALS_HEADER_SIZE &&
           memcmp(data, "srcdocid:", 9u) == 0;
}

/* Finds "key:" in the fixed-size header slots and returns the value start. */
static const char *cals_field(const uint8_t *bytes, size_t size,
                              const char *key)
{
    size_t key_length = strlen(key);
    size_t slot;
    for (slot = 0u; slot + 64u <= size; slot += 64u) {
        if (memcmp(bytes + slot, key, key_length) == 0 &&
            bytes[slot + key_length] == ':') {
            return (const char *)bytes + slot + key_length + 1u;
        }
    }
    return NULL;
}

static int cals_unsigned(const char **text, uint32_t *out)
{
    const char *p = *text;
    uint32_t value = 0u;
    int digits = 0;
    while (*p == ' ') p++;
    while (*p >= '0' && *p <= '9') {
        unsigned digit = (unsigned)(*p - '0');
        if (value > (UINT32_MAX - digit) / 10u) return 0;
        value = value * 10u + digit;
        digits++;
        p++;
    }
    if (!digits) return 0;
    *text = p;
    *out = value;
    return 1;
}

int qwimage_cals_decode_page(const void *data, size_t size,
                             QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    const char *field;
    uint32_t width = 0u;
    uint32_t height = 0u;
    size_t stride;
    size_t bits_size;
    uint8_t *bits;
    uint8_t *rgb;
    size_t pixel_count;
    size_t output_size;
    size_t x;
    size_t y;

    if (!out_page || !qwimage_cals_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    field = cals_field(bytes, CALS_HEADER_SIZE, "rpelcnt");
    if (field == NULL || !cals_unsigned(&field, &width) || *field != ',') {
        return QW_STATUS_ERR_FORMAT;
    }
    field++;
    if (!cals_unsigned(&field, &height)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (width == 0u || height == 0u ||
        (uint64_t)width * height > CALS_MAX_PIXELS ||
        !qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    stride = qwccitt_row_bytes(width);
    bits_size = stride * (size_t)height;
    if (bits_size == 0u) {
        return QW_STATUS_ERR_FORMAT;
    }
    bits = (uint8_t *)calloc(bits_size ? bits_size : 1u, 1u);
    if (bits == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    if (qwccitt_g4_decode(bytes + CALS_HEADER_SIZE,
                                size - CALS_HEADER_SIZE, width, height, bits,
                                bits_size) != QW_STATUS_OK) {
        free(bits);
        return QW_STATUS_ERR_DECODE;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / 3u) {
        free(bits);
        return QW_STATUS_ERR_FORMAT;
    }
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size);
    if (rgb == NULL) {
        free(bits);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (y = 0u; y < height; ++y) {
        const uint8_t *row = bits + y * stride;
        for (x = 0u; x < width; ++x) {
            uint8_t white =
                (uint8_t)((row[x >> 3] >> (7u - (x & 7u))) & 1u);
            uint8_t gray = white ? 255u : 0u;
            size_t out = (y * width + x) * 3u;
            rgb[out] = gray;
            rgb[out + 1u] = gray;
            rgb[out + 2u] = gray;
        }
    }
    free(bits);
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}