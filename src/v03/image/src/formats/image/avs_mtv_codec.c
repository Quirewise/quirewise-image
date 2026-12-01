/* First-party AVS X image decoder: 8-byte big-endian header (width, height)
 * followed by 4-byte RGBA pixels. Alpha is composited over white. */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define AVS_MAX_PIXELS 20000000u

int qwimage_avs_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    uint64_t expected;
    if (bytes == NULL || size < 8u) return 0;
    width = qwimage_read_u32_be(bytes);
    height = qwimage_read_u32_be(bytes + 4u);
    if (width == 0u || height == 0u || width > AVS_MAX_PIXELS ||
        height > AVS_MAX_PIXELS) {
        return 0;
    }
    expected = 8u + (uint64_t)width * height * 4u;
    return expected == size;
}

int qwimage_avs_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t width;
    uint32_t height;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;
    size_t pixel;

    if (!out_page || !qwimage_avs_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    width = qwimage_read_u32_be(bytes);
    height = qwimage_read_u32_be(bytes + 4u);
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        const uint8_t *source = bytes + 8u + pixel * 4u;
        uint32_t alpha = source[0];
        uint32_t red = source[1];
        uint32_t green = source[2];
        uint32_t blue = source[3];
        rgb[pixel * 3u] = (uint8_t)((red * alpha +
                                     255u * (255u - alpha) + 127u) / 255u);
        rgb[pixel * 3u + 1u] = (uint8_t)((green * alpha +
                                          255u * (255u - alpha) + 127u) / 255u);
        rgb[pixel * 3u + 2u] = (uint8_t)((blue * alpha +
                                          255u * (255u - alpha) + 127u) / 255u);
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}

/* First-party MTV (ray tracing) decoder: an ASCII "width height\n" header
 * followed by packed RGB bytes. */

int qwimage_mtv_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 0u;
    uint64_t width = 0u;
    uint64_t height = 0u;
    int digits = 0;
    if (bytes == NULL || size < 4u) return 0;
    while (position < size && bytes[position] >= '0' &&
           bytes[position] <= '9') {
        width = width * 10u + (bytes[position] - '0');
        digits++;
        position++;
        if (width > AVS_MAX_PIXELS) return 0;
    }
    if (!digits || position >= size || bytes[position] != ' ') return 0;
    position++;
    digits = 0;
    while (position < size && bytes[position] >= '0' &&
           bytes[position] <= '9') {
        height = height * 10u + (bytes[position] - '0');
        digits++;
        position++;
        if (height > AVS_MAX_PIXELS) return 0;
    }
    if (!digits || position >= size ||
        (bytes[position] != '\n' && bytes[position] != '\r')) {
        return 0;
    }
    if (bytes[position] == '\r') {
        position++;
        if (position >= size || bytes[position] != '\n') return 0;
    }
    position++;
    if (width == 0u || height == 0u) return 0;
    return (uint64_t)size == position + width * height * 3u;
}

int qwimage_mtv_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;

    if (!out_page || !qwimage_mtv_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    while (position < size && bytes[position] >= '0' &&
           bytes[position] <= '9') {
        width = width * 10u + (bytes[position] - '0');
        position++;
    }
    position++; /* space */
    while (position < size && bytes[position] >= '0' &&
           bytes[position] <= '9') {
        height = height * 10u + (bytes[position] - '0');
        position++;
    }
    if (position < size && bytes[position] == '\r') position++;
    position++; /* newline */
    if (!qwimage_dimensions_within_limits(width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    memcpy(rgb, bytes + position, output_size);
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}