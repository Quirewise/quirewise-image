/*
 * The only translation unit that includes the restored v0.3 image header.
 * Everything crossing back into the v0.4 provider is plain C data.
 */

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

void qwimage_reader_free_buffer(void *buffer) {
    qwimage_buffer_free(buffer);
}

