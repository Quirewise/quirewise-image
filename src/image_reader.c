/*
 * The only translation unit that includes the restored v0.3 image header.
 * Everything crossing back into the v0.4 provider is plain C data.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/internal/image.h"

#include "image_reader.h"

static int qwlegacy_encode_format(const char *target) {
    if (target == NULL) {
        return 0;
    }
    if (strcmp(target, "png") == 0) {
        return QWIMAGE_ENCODE_PNG;
    }
    if (strcmp(target, "bmp") == 0) {
        return QWIMAGE_ENCODE_BMP;
    }
    if (strcmp(target, "tiff") == 0 || strcmp(target, "tif") == 0) {
        return QWIMAGE_ENCODE_TIFF;
    }
    if (strcmp(target, "jpg") == 0 || strcmp(target, "jpeg") == 0) {
        return QWIMAGE_ENCODE_JPEG;
    }
    if (strcmp(target, "webp") == 0) {
        return QWIMAGE_ENCODE_WEBP;
    }
    if (strcmp(target, "tga") == 0) {
        return QWIMAGE_ENCODE_TGA;
    }
    if (strcmp(target, "qoi") == 0) {
        return QWIMAGE_ENCODE_QOI;
    }
    if (strcmp(target, "ppm") == 0 || strcmp(target, "pnm") == 0) {
        return QWIMAGE_ENCODE_PPM;
    }
    if (strcmp(target, "pam") == 0) {
        return QWIMAGE_ENCODE_PAM;
    }
    if (strcmp(target, "mtv") == 0) {
        return QWIMAGE_ENCODE_MTV;
    }
    if (strcmp(target, "avs") == 0) {
        return QWIMAGE_ENCODE_AVS;
    }
    if (strcmp(target, "dds") == 0) {
        return QWIMAGE_ENCODE_DDS;
    }
    if (strcmp(target, "ff") == 0 || strcmp(target, "farbfeld") == 0) {
        return QWIMAGE_ENCODE_FARBFELD;
    }
    if (strcmp(target, "aai") == 0) {
        return QWIMAGE_ENCODE_AAI;
    }
    if (strcmp(target, "ras") == 0 || strcmp(target, "sun") == 0) {
        return QWIMAGE_ENCODE_RAS;
    }
    if (strcmp(target, "miff") == 0) {
        return QWIMAGE_ENCODE_MIFF;
    }
    if (strcmp(target, "gif") == 0) {
        return QWIMAGE_ENCODE_GIF;
    }
    if (strcmp(target, "hdr") == 0) {
        return QWIMAGE_ENCODE_HDR;
    }
    if (strcmp(target, "sgi") == 0) {
        return QWIMAGE_ENCODE_SGI;
    }
    if (strcmp(target, "pcx") == 0) {
        return QWIMAGE_ENCODE_PCX;
    }
    return 0;
}

int qwimage_reader_info(const void *data, size_t size, uint32_t *width,
                        uint32_t *height) {
    QwImage image;
    int status;

    if (data == NULL || size == 0 || width == NULL || height == NULL) {
        return QWIMAGE_ERR_INVALID_ARGUMENT;
    }
    memset(&image, 0, sizeof(image));
    status = qwimage_decode(data, size, &image);
    if (status != QWIMAGE_OK) {
        return status;
    }
    *width = image.width;
    *height = image.height;
    qwimage_free(&image);
    return 0;
}

int qwimage_reader_transcode(const void *data, size_t size, const char *target,
                             uint8_t **out, size_t *out_size) {
    QwImage image;
    int encode_format;
    int status;

    if (data == NULL || size == 0 || target == NULL || out == NULL ||
        out_size == NULL) {
        return QWIMAGE_ERR_INVALID_ARGUMENT;
    }
    encode_format = qwlegacy_encode_format(target);
    if (encode_format == 0) {
        return QWIMAGE_ERR_UNSUPPORTED;
    }
    memset(&image, 0, sizeof(image));
    status = qwimage_decode(data, size, &image);
    if (status != QWIMAGE_OK) {
        return status;
    }
    *out = NULL;
    *out_size = 0;
    status = qwimage_encode(&image, (QwImageEncodeFormat)encode_format, out,
                             out_size);
    qwimage_free(&image);
    return status;
}

int qwimage_reader_raster(const char *target, uint32_t width,
                          uint32_t height,
                          const QwImageRasterBlock *blocks,
                          size_t block_count, uint8_t **out,
                          size_t *out_size) {
    uint8_t *canvas;
    size_t pixel_count;
    size_t index;
    QwImage image;
    int encode_format;
    int status;

    if (target == NULL || out == NULL || out_size == NULL || width == 0 ||
        height == 0 || width > 20000u || height > 20000u ||
        (uint64_t)width * height > 64u * 1024u * 1024u) {
        return QWIMAGE_ERR_INVALID_ARGUMENT;
    }
    encode_format = qwlegacy_encode_format(target);
    if (encode_format == 0) {
        return QWIMAGE_ERR_UNSUPPORTED;
    }
    pixel_count = (size_t)width * height;
    canvas = (uint8_t *)malloc(pixel_count * 3u);
    if (canvas == NULL) {
        return QWIMAGE_ERR_OUT_OF_MEMORY;
    }
    memset(canvas, 255, pixel_count * 3u);
    for (index = 0; index < block_count; ++index) {
        const QwImageRasterBlock *block = &blocks[index];
        QwImage source;
        int64_t x0;
        int64_t y0;
        int64_t x1;
        int64_t y1;
        size_t source_bpp;
        if (block->data == NULL || block->size == 0) continue;
        memset(&source, 0, sizeof(source));
        if (qwimage_decode(block->data, block->size, &source) != QWIMAGE_OK) {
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
        source_bpp = source.format == QWIMAGE_PIXEL_RGB24 ? 3u : 1u;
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
                          (size_t)sx * source_bpp;
                    p01 = p00 + source_bpp;
                    p10 = p00 + source.stride;
                    p11 = p10 + source_bpp;
                    dest = canvas + ((size_t)dy * width + (size_t)dx) * 3u;
                    for (channel = 0; channel < 3; ++channel) {
                        double v00;
                        double v01;
                        double v10;
                        double v11;
                        double top;
                        double bottom;
                        double value;
                        if (source_bpp == 3u) {
                            v00 = (double)p00[channel];
                            v01 = fx > 0.0 ? (double)p01[channel] : v00;
                            v10 = fy > 0.0 ? (double)p10[channel] : v00;
                            v11 = (fx > 0.0 && fy > 0.0)
                                      ? (double)p11[channel]
                                      : (fx > 0.0 ? v01 : v10);
                        } else {
                            v00 = (double)p00[0];
                            v01 = fx > 0.0 ? (double)p01[0] : v00;
                            v10 = fy > 0.0 ? (double)p10[0] : v00;
                            v11 = (fx > 0.0 && fy > 0.0)
                                      ? (double)p11[0]
                                      : (fx > 0.0 ? v01 : v10);
                        }
                        top = v00 * (1.0 - fx) + v01 * fx;
                        bottom = v10 * (1.0 - fx) + v11 * fx;
                        value = top * (1.0 - fy) + bottom * fy;
                        dest[channel] = (uint8_t)(value + 0.5);
                    }
                }
            }
        }
        qwimage_free(&source);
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
    status = qwimage_encode(&image, (QwImageEncodeFormat)encode_format, out,
                             out_size);
    free(canvas);
    return status;
}

void qwimage_reader_free_buffer(void *buffer) {
    qwimage_buffer_free(buffer);
}

