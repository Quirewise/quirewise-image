/* First-party ImageMagick TXT pixel-enumeration decoder: parses the
 * "# ImageMagick pixel enumeration: W,H,D,max,colorspace" header and the
 * "x,y: (v1,v2,...)" lines, scaling samples by the declared maximum. */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TXT_MAX_PIXELS 20000000u
#define TXT_MAX_LINE 512u

int qwimage_txt_probe(const void *data, size_t size)
{
    static const char prefix[] = "# ImageMagick pixel enumeration:";
    return data != NULL && size > sizeof(prefix) - 1u &&
           memcmp(data, prefix, sizeof(prefix) - 1u) == 0;
}

static const uint8_t *txt_find(const uint8_t *bytes, size_t size,
                               size_t *position, const char *needle)
{
    size_t length = strlen(needle);
    while (*position + length <= size) {
        if (memcmp(bytes + *position, needle, length) == 0) {
            *position += length;
            return bytes + *position;
        }
        (*position)++;
    }
    return NULL;
}

static int txt_uint(const uint8_t *bytes, size_t size, size_t *position,
                    uint32_t *out)
{
    uint32_t value = 0u;
    int digits = 0;
    while (*position < size && bytes[*position] >= '0' &&
           bytes[*position] <= '9') {
        value = value * 10u + (uint32_t)(bytes[*position] - '0');
        if (value > 100000000u) return 0;
        digits++;
        (*position)++;
    }
    if (!digits) return 0;
    *out = value;
    return 1;
}

int qwimage_txt_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t depth = 0u;
    uint32_t maximum = 0u;
    char colorspace[16];
    size_t colorspace_length = 0u;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;

    if (!out_page || !qwimage_txt_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (txt_find(bytes, size, &position, "enumeration:") == NULL) {
        return QW_STATUS_ERR_FORMAT;
    }
    while (position < size && bytes[position] == ' ') position++;
    if (!txt_uint(bytes, size, &position, &width) || position >= size ||
        bytes[position] != ',') {
        return QW_STATUS_ERR_FORMAT;
    }
    position++;
    if (!txt_uint(bytes, size, &position, &height) || position >= size ||
        bytes[position] != ',') {
        return QW_STATUS_ERR_FORMAT;
    }
    position++;
    if (!txt_uint(bytes, size, &position, &depth) || position >= size ||
        bytes[position] != ',') {
        return QW_STATUS_ERR_FORMAT;
    }
    position++;
    if (!txt_uint(bytes, size, &position, &maximum) || position >= size ||
        bytes[position] != ',') {
        return QW_STATUS_ERR_FORMAT;
    }
    position++;
    while (position < size && bytes[position] != '\n' &&
           colorspace_length + 1u < sizeof(colorspace)) {
        char c = (char)bytes[position];
        if (c != '\r' && c != ' ') colorspace[colorspace_length++] = c;
        position++;
    }
    colorspace[colorspace_length] = '\0';
    /* Consume the rest of the header line. */
    while (position < size && bytes[position] != '\n') position++;
    if (position < size) position++;
    if (width == 0u || height == 0u || maximum == 0u || depth > 64u) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (!qwimage_dimensions_within_limits(width, height) ||
        (uint64_t)width * height > TXT_MAX_PIXELS) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)calloc(output_size ? output_size : 1u, 1u);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    {
        int components = (strcmp(colorspace, "gray") == 0) ? 1 : 3;
        int has_alpha = (strstr(colorspace, "a") != NULL) &&
                        components == 3;
        while (position < size) {
            uint32_t x = 0u;
            uint32_t y = 0u;
            while (position < size &&
                   (bytes[position] == '\n' || bytes[position] == '\r' ||
                    bytes[position] == ' ' || bytes[position] == '\t')) {
                position++;
            }
            if (position >= size) break;
            uint32_t values[5] = {0u, 0u, 0u, 0u, 255u};
            int count = 0;
            if (!txt_uint(bytes, size, &position, &x) ||
                position >= size || bytes[position] != ',') {
                break;
            }
            position++;
            if (!txt_uint(bytes, size, &position, &y) ||
                position >= size || bytes[position] != ':') {
                break;
            }
            position++;
            while (position < size && bytes[position] != '(') position++;
            if (position >= size) break;
            position++;
            while (count < 5) {
                uint32_t value = 0u;
                if (!txt_uint(bytes, size, &position, &value)) break;
                values[count++] = value;
                if (position < size && bytes[position] == ',') {
                    position++;
                    continue;
                }
                break;
            }
            while (position < size && bytes[position] != '\n') position++;
            if (position < size) position++;
            if (x >= width || y >= height || count == 0) continue;
            {
                size_t out = ((size_t)y * width + x) * 3u;
                double scale = 255.0 / (double)maximum;
                uint8_t first = (uint8_t)((double)values[0] * scale + 0.5);
                uint8_t second = count > 1
                    ? (uint8_t)((double)values[1] * scale + 0.5) : first;
                uint8_t third = count > 2
                    ? (uint8_t)((double)values[2] * scale + 0.5) : first;
                if (components == 1 || count == 1) {
                    rgb[out] = first;
                    rgb[out + 1u] = first;
                    rgb[out + 2u] = first;
                } else if (has_alpha && count >= 4) {
                    uint32_t alpha = (uint32_t)((double)values[3] * scale +
                                                0.5);
                    rgb[out] = (uint8_t)(((uint32_t)first * alpha +
                                          255u * (255u - alpha) + 127u) / 255u);
                    rgb[out + 1u] = (uint8_t)(((uint32_t)second * alpha +
                                               255u * (255u - alpha) + 127u) /
                                              255u);
                    rgb[out + 2u] = (uint8_t)(((uint32_t)third * alpha +
                                               255u * (255u - alpha) + 127u) /
                                              255u);
                } else {
                    rgb[out] = first;
                    rgb[out + 1u] = second;
                    rgb[out + 2u] = third;
                }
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