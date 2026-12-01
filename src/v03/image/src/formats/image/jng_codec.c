/* First-party JNG decoder: JPEG Network Graphics container.
 *
 * JNG carries a JPEG datastream (JDAT) plus an optional JPEG alpha channel
 * (JDAA). The JPEG payload is decoded with the first-party JPEG decoder and the
 * alpha channel is composited over white so the result fits the RGB24 page
 * model. Colour types 8 (grayscale), 10 (colour), 12 (grayscale+alpha) and 14
 * (colour+alpha) are handled; only 8-bit, non-interlaced JPEG payloads are
 * accepted. */

#include "image_internal.h"
#include "jpeg_decoder.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JNG_MAX_PIXELS 20000000u

static const uint8_t jng_signature[8] = {0x8Bu, 'J', 'N', 'G',
                                         0x0Du, 0x0Au, 0x1Au, 0x0Au};

int qwimage_jng_probe(const void *data, size_t size)
{
    return data != NULL && size >= 8u &&
           memcmp(data, jng_signature, 8u) == 0;
}

static int jng_append(uint8_t **buffer, size_t *size, const uint8_t *data,
                      size_t length)
{
    uint8_t *grown;
    if (length == 0u) return 1;
    if (*size > SIZE_MAX - length) return 0;
    grown = (uint8_t *)realloc(*buffer, *size + length);
    if (grown == NULL) return 0;
    memcpy(grown + *size, data, length);
    *buffer = grown;
    *size += length;
    return 1;
}

int qwimage_jng_decode_page(const void *data, size_t size, QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position;
    int have_header = 0;
    uint32_t width = 0u;
    uint32_t height = 0u;
    int color_type = 0;
    uint8_t *jpeg_data = NULL;
    size_t jpeg_size = 0u;
    uint8_t *alpha_data = NULL;
    size_t alpha_size = 0u;
    QwJpegImage image;
    QwJpegImage alpha;
    uint8_t *rgb = NULL;
    size_t pixel_count;
    size_t output_size;

    if (!out_page || !qwimage_jng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(&image, 0, sizeof(image));
    memset(&alpha, 0, sizeof(alpha));
    memset(out_page, 0, sizeof(*out_page));
    position = 8u;
    while (position + 12u <= size) {
        uint32_t length = ((uint32_t)bytes[position] << 24) |
                          ((uint32_t)bytes[position + 1u] << 16) |
                          ((uint32_t)bytes[position + 2u] << 8) |
                          (uint32_t)bytes[position + 3u];
        const uint8_t *type = bytes + position + 4u;
        const uint8_t *payload = bytes + position + 8u;
        if ((size_t)length > size - position - 12u) {
            return QW_STATUS_ERR_FORMAT;
        }
        if (memcmp(type, "IHDR", 4u) == 0 ||
            memcmp(type, "JHDR", 4u) == 0) {
            if (length < 16u) return QW_STATUS_ERR_FORMAT;
            width = ((uint32_t)payload[0] << 24) |
                    ((uint32_t)payload[1] << 16) |
                    ((uint32_t)payload[2] << 8) | payload[3];
            height = ((uint32_t)payload[4] << 24) |
                     ((uint32_t)payload[5] << 16) |
                     ((uint32_t)payload[6] << 8) | payload[7];
            color_type = payload[8];
            /* Sample depth and compression must be 8-bit JPEG. */
            if (payload[9] != 8u || payload[10] != 8u) {
                return QW_STATUS_ERR_UNSUPPORTED;
            }
            if (payload[11] != 0u) {
                return QW_STATUS_ERR_UNSUPPORTED;
            }
            have_header = 1;
        } else if (memcmp(type, "JDAT", 4u) == 0) {
            if (!jng_append(&jpeg_data, &jpeg_size, payload, length)) {
                free(jpeg_data);
                free(alpha_data);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        } else if (memcmp(type, "JDAA", 4u) == 0) {
            if (!jng_append(&alpha_data, &alpha_size, payload, length)) {
                free(jpeg_data);
                free(alpha_data);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        } else if (memcmp(type, "IEND", 4u) == 0) {
            break;
        }
        position += 12u + (size_t)length;
    }
    if (!have_header || jpeg_size == 0u || width == 0u || height == 0u ||
        (uint64_t)width * height > JNG_MAX_PIXELS) {
        free(jpeg_data);
        free(alpha_data);
        return QW_STATUS_ERR_FORMAT;
    }
    if (qwimage_jpeg_decode(jpeg_data, jpeg_size, &image) != QW_STATUS_OK) {
        free(jpeg_data);
        free(alpha_data);
        return QW_STATUS_ERR_DECODE;
    }
    free(jpeg_data);
    if ((uint32_t)image.width != width || (uint32_t)image.height != height ||
        (image.channels != 1 && image.channels != 3)) {
        qwimage_jpeg_image_free(&image);
        free(alpha_data);
        return QW_STATUS_ERR_FORMAT;
    }
    if ((color_type == 12 || color_type == 14) && alpha_size != 0u) {
        if (qwimage_jpeg_decode(alpha_data, alpha_size, &alpha) !=
                QW_STATUS_OK ||
            alpha.width != image.width || alpha.height != image.height) {
            qwimage_jpeg_image_free(&alpha);
            qwimage_jpeg_image_free(&image);
            free(alpha_data);
            return QW_STATUS_ERR_DECODE;
        }
    }
    free(alpha_data);
    pixel_count = (size_t)image.width * (size_t)image.height;
    if (pixel_count > SIZE_MAX / 3u) {
        qwimage_jpeg_image_free(&alpha);
        qwimage_jpeg_image_free(&image);
        return QW_STATUS_ERR_FORMAT;
    }
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) {
        qwimage_jpeg_image_free(&alpha);
        qwimage_jpeg_image_free(&image);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    {
        size_t pixel;
        for (pixel = 0u; pixel < pixel_count; ++pixel) {
            uint8_t red;
            uint8_t green;
            uint8_t blue;
            uint8_t a = 255u;
            if (image.channels == 1) {
                red = green = blue = image.pixels[pixel];
            } else {
                red = image.pixels[pixel * 3u];
                green = image.pixels[pixel * 3u + 1u];
                blue = image.pixels[pixel * 3u + 2u];
            }
            if (alpha.pixels != NULL) {
                a = alpha.channels == 1 ? alpha.pixels[pixel]
                                        : alpha.pixels[pixel * 3u];
            }
            rgb[pixel * 3u] = (uint8_t)((red * a +
                                         255u * (255u - a) + 127u) / 255u);
            rgb[pixel * 3u + 1u] = (uint8_t)((green * a +
                                              255u * (255u - a) + 127u) / 255u);
            rgb[pixel * 3u + 2u] = (uint8_t)((blue * a +
                                              255u * (255u - a) + 127u) / 255u);
        }
    }
    qwimage_jpeg_image_free(&alpha);
    qwimage_jpeg_image_free(&image);
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}