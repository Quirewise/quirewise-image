#ifndef QUIREWISE_IMAGE_ADAPTER_ENCODE_H
#define QUIREWISE_IMAGE_ADAPTER_ENCODE_H

/*
 * Private helper shared by the standalone-package encoders that require a
 * tightly packed top-down raster. Image's public QwImagePixels permits padded
 * rows; this helper borrows a tight raster unchanged or allocates a packed
 * copy for padded input. The caller frees *out_pixels when *out_owned is 1.
 */

#include "quirewise/image/pixels.h"

#include <stdlib.h>
#include <string.h>

static int qwimage_adapter_tight_copy(const QwImagePixels *image,
                                      uint8_t **out_pixels,
                                      size_t *out_size, int *out_owned)
{
    size_t channels, row_bytes;
    uint8_t *copy;
    size_t row;

    if (image == NULL || out_pixels == NULL || out_size == NULL ||
        out_owned == NULL || image->pixels == NULL || image->width == 0u ||
        image->height == 0u) {
        return 0;
    }
    if (image->format == QWIMAGE_PIXEL_GRAY8) {
        channels = 1u;
    } else if (image->format == QWIMAGE_PIXEL_RGB24) {
        channels = 3u;
    } else {
        return 0;
    }
    if ((size_t)image->width > SIZE_MAX / channels) return 0;
    row_bytes = (size_t)image->width * channels;
    if (image->stride < row_bytes ||
        (size_t)image->height > SIZE_MAX / row_bytes) {
        return 0;
    }
    *out_size = row_bytes * (size_t)image->height;
    if (image->stride == row_bytes) {
        *out_pixels = image->pixels;
        *out_owned = 0;
        return 1;
    }
    copy = (uint8_t *)malloc(*out_size ? *out_size : 1u);
    if (copy == NULL) return 0;
    for (row = 0u; row < image->height; ++row) {
        memcpy(copy + row * row_bytes,
               image->pixels + row * image->stride, row_bytes);
    }
    *out_pixels = copy;
    *out_owned = 1;
    return 1;
}

#endif /* QUIREWISE_IMAGE_ADAPTER_ENCODE_H */
