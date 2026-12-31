/*
 * Provider-facing reader operations: dimensions, transcode and rasterised
 * page composition. Everything crossing back into the provider is plain C
 * data. Target-name mapping comes from the registry so the writer and reader
 * share one target list.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/pixels.h"

#include "image_registry.h"
#include "image_reader.h"
#include "image_sequence.h"
#include "image_format_stubs.h"

QwStatus qwimage_reader_info(const void *data, size_t size, uint32_t *width,
                             uint32_t *height) {
    QwImagePixels image;
    QwStatus status;

    if (data == NULL || size == 0 || width == NULL || height == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(data, size, &image);
    if (status != QW_STATUS_OK) {
        /* Animated WebP has no default still image: the still verb reports
         * UNSUPPORTED by design (so no frame is silently dropped), while the
         * provider still needs the animation canvas dimensions to expose its
         * indexed pages. */
        QwImageWebpAnimation *animation = NULL;
        size_t frames = 0u;
        if (qwimage_webp_animation_create_borrowed(data, size, &animation,
                                                   &frames) ==
            QW_STATUS_OK) {
            uint32_t canvas_width = 0u;
            uint32_t canvas_height = 0u;
            int rc = qwimage_webp_animation_canvas(animation, &canvas_width,
                                                   &canvas_height);
            qwimage_webp_animation_free(animation);
            if (rc == QW_STATUS_OK) {
                *width = canvas_width;
                *height = canvas_height;
                return QW_STATUS_OK;
            }
        } else {
            qwimage_webp_animation_free(animation);
        }
        return status;
    }
    *width = image.width;
    *height = image.height;
    qwimage_pixels_release(&image);
    return QW_STATUS_OK;
}

QwStatus qwimage_reader_transcode(const void *data, size_t size,
                                  const char *target, uint8_t **out,
                                  size_t *out_size) {
    QwImagePixels image;
    int encode_format;
    QwStatus status;

    if (data == NULL || size == 0 || target == NULL || out == NULL ||
        out_size == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    encode_format = qwimage_registry_encode_format(target);
    if (encode_format == 0) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(data, size, &image);
    if (status != QW_STATUS_OK) {
        return status;
    }
    *out = NULL;
    *out_size = 0;
    status = qwimage_pixels_encode(&image, (QwImageEncodeFormat)encode_format, out,
                             out_size);
    qwimage_pixels_release(&image);
    return status;
}

/* Legacy raster output composited alpha-bearing sources onto a white canvas
 * before sampling (the old PNG decoder flattened alpha to RGB24 here). Keep
 * that PDF/raster policy while PNG/JP2 decoders now return straight RGBA32:
 * each tap is composited per pixel before interpolation, which reproduces the
 * previous white-canvas values. */
static double raster_source_component(const uint8_t *pixel, size_t channels,
                                      size_t channel) {
    if (channels == 4u) {
        unsigned alpha = pixel[3];
        return (double)(((unsigned)pixel[channel] * alpha +
                         255u * (255u - alpha) + 127u) /
                        255u);
    }
    if (channels == 3u) {
        return (double)pixel[channel];
    }
    return (double)pixel[0];
}

QwStatus qwimage_reader_raster(const char *target, uint32_t width,
                               uint32_t height,
                               const QwImageRasterBlock *blocks,
                               size_t block_count, uint8_t **out,
                               size_t *out_size) {
    uint8_t *canvas;
    size_t pixel_count;
    size_t index;
    QwImagePixels image;
    int encode_format;
    QwStatus status;

    if (target == NULL || out == NULL || out_size == NULL || width == 0 ||
        height == 0 || width > 20000u || height > 20000u ||
        (uint64_t)width * height > 64u * 1024u * 1024u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    encode_format = qwimage_registry_encode_format(target);
    if (encode_format == 0) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * height;
    canvas = (uint8_t *)malloc(pixel_count * 3u);
    if (canvas == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(canvas, 255, pixel_count * 3u);
    for (index = 0; index < block_count; ++index) {
        const QwImageRasterBlock *block = &blocks[index];
        QwImagePixels source;
        int64_t x0;
        int64_t y0;
        int64_t x1;
        int64_t y1;
        size_t source_channels;
        if (block->data == NULL || block->size == 0) continue;
        memset(&source, 0, sizeof(source));
        if (qwimage_pixels_decode(block->data, block->size, &source) != QW_STATUS_OK) {
            continue;
        }
        x0 = (int64_t)(block->x0 + 0.5);
        y0 = (int64_t)(block->y0 + 0.5);
        x1 = (int64_t)(block->x1 + 0.5);
        y1 = (int64_t)(block->y1 + 0.5);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > (int64_t)width) x1 = (int64_t)width;
        if (y1 > (int64_t)height) y1 = (int64_t)height;
        source_channels = source.format == QWIMAGE_PIXEL_RGBA32
                              ? 4u
                              : (source.format == QWIMAGE_PIXEL_RGB24 ? 3u
                                                                      : 1u);
        if (x1 > x0 && y1 > y0 && source.width && source.height) {
            int rotation = block->rotation % 360;
            int bilinear_x = (x1 - x0) < (int64_t)source.width;
            int bilinear_y = (y1 - y0) < (int64_t)source.height;
            int64_t dy;
            if (rotation < 0) rotation += 360;
            for (dy = y0; dy < y1; ++dy) {
                double v = ((double)(dy - y0) + 0.5) /
                           (double)(y1 - y0);
                int64_t dx;
                for (dx = x0; dx < x1; ++dx) {
                    double u = ((double)(dx - x0) + 0.5) /
                               (double)(x1 - x0);
                    double su;
                    double sv;
                    double src_x;
                    double src_y;
                    int64_t sx;
                    int64_t sy;
                    double fx;
                    double fy;
                    const uint8_t *p00;
                    const uint8_t *p01;
                    const uint8_t *p10;
                    const uint8_t *p11;
                    uint8_t *dest;
                    int channel;
                    switch (rotation) {
                    case 90: su = v; sv = 1.0 - u; break;
                    case 180: su = 1.0 - u; sv = 1.0 - v; break;
                    case 270: su = 1.0 - v; sv = u; break;
                    default: su = u; sv = v; break;
                    }
                    src_x = su * (double)source.width - 0.5;
                    src_y = sv * (double)source.height - 0.5;
                    sx = bilinear_x ? (int64_t)floor(src_x)
                                    : (int64_t)(su * (double)source.width);
                    sy = bilinear_y ? (int64_t)floor(src_y)
                                    : (int64_t)(sv * (double)source.height);
                    fx = bilinear_x ? src_x - (double)sx : 0.0;
                    fy = bilinear_y ? src_y - (double)sy : 0.0;
                    if (sx < 0) { sx = 0; fx = 0.0; }
                    if (sy < 0) { sy = 0; fy = 0.0; }
                    if (sx >= (int64_t)source.width - 1) {
                        sx = (int64_t)source.width - 1;
                        fx = 0.0;
                    }
                    if (sy >= (int64_t)source.height - 1) {
                        sy = (int64_t)source.height - 1;
                        fy = 0.0;
                    }
                    p00 = source.pixels + (size_t)sy * source.stride +
                          (size_t)sx * source_channels;
                    p01 = p00 + source_channels;
                    p10 = p00 + source.stride;
                    p11 = p10 + source_channels;
                    dest = canvas + ((size_t)dy * width + (size_t)dx) * 3u;
                    for (channel = 0; channel < 3; ++channel) {
                        double v00;
                        double v01;
                        double v10;
                        double v11;
                        double top;
                        double bottom;
                        double value;
                        v00 = raster_source_component(
                            p00, source_channels, (size_t)channel);
                        v01 = fx > 0.0
                                  ? raster_source_component(
                                        p01, source_channels, (size_t)channel)
                                  : v00;
                        v10 = fy > 0.0
                                  ? raster_source_component(
                                        p10, source_channels, (size_t)channel)
                                  : v00;
                        v11 = (fx > 0.0 && fy > 0.0)
                                  ? raster_source_component(
                                        p11, source_channels, (size_t)channel)
                                  : (fx > 0.0 ? v01 : v10);
                        top = v00 * (1.0 - fx) + v01 * fx;
                        bottom = v10 * (1.0 - fx) + v11 * fx;
                        value = top * (1.0 - fy) + bottom * fy;
                        dest[channel] = (uint8_t)(value + 0.5);
                    }
                }
            }
        }
        qwimage_pixels_release(&source);
    }
    memset(&image, 0, sizeof(image));
    image.pixels = canvas;
    image.size = pixel_count * 3u;
    image.stride = (size_t)width * 3u;
    image.width = width;
    image.height = height;
    image.format = QWIMAGE_PIXEL_RGB24;
    *out = NULL;
    *out_size = 0;
    status = qwimage_pixels_encode(&image, (QwImageEncodeFormat)encode_format, out,
                             out_size);
    free(canvas);
    return status;
}

void qwimage_reader_free_buffer(void *buffer) {
    qwimage_pixels_buffer_release(buffer);
}
