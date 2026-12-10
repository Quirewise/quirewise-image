#include "quirewise/image/internal/image.h"
#include "quirewise/jpeg/jpeg.h"
#include "quirewise/jp2/jp2.h"

#include "image_internal.h"
#include "tiff_decode.h"

#include <stdlib.h>
#include <string.h>

uint32_t qwimage_abi_version(void)
{
    return QUIREWISE_IMAGE_IMAGE_ABI_VERSION;
}

int qwimage_probe(const void *data, size_t size)
{
    uint32_t webp_width;
    uint32_t webp_height;
    int webp_has_animation;

    if (!data || !size) {
        return 0;
    }
    if (qwjpeg_probe(data, size)) {
        uint32_t jpeg_width;
        uint32_t jpeg_height;
        return qwjpeg_parse_dimensions(data, size, &jpeg_width, &jpeg_height) == QW_STATUS_OK;
    }
    if (qwimage_webp_probe(data, size)) {
        return qwimage_webp_parse(data, size, &webp_width, &webp_height,
                             &webp_has_animation) == QW_STATUS_OK;
    }
    return qwimage_png_probe(data, size) || qwimage_bmp_probe(data, size) ||
           qwimage_gif_probe(data, size) || qwjp2_probe(data, size) == QW_STATUS_OK ||
           qwimage_pcx_probe(data, size) || qwimage_pfm_probe(data, size) ||
           qwimage_dds_probe(data, size) || qwimage_xpm_probe(data, size) ||
           qwimage_sgi_probe(data, size) || qwimage_ras_probe(data, size) ||
           qwimage_apng_probe(data, size) || qwimage_dcm_probe(data, size) ||
           qwimage_psd_probe(data, size) || qwimage_psb_probe(data, size) ||
           qwimage_exr_probe(data, size) || qwimage_miff_probe(data, size) ||
           qwimage_mng_probe(data, size) || qwimage_xcf_probe(data, size) ||
           qwimage_pcd_probe(data, size) || qwimage_tga_probe(data, size) ||
           qwimage_hdr_probe(data, size) || qwimage_pic_probe(data, size) ||
           qwimage_raw_probe(data, size) || qwimage_pam_probe(data, size) ||
           qwimage_pnm_probe(data, size) || qwimage_qoi_probe(data, size) ||
           qwimage_wbmp_probe(data, size) || qwimage_tiff_probe(data, size) ||
           qwimage_ico_probe(data, size) || qwimage_cur_probe(data, size);
}

int qwimage_decode(const void *data, size_t size, QwImage *out_image)
{
    QwPageImage page = {0};
    size_t channels;
    size_t stride;
    size_t expected_size;
    QwImagePixelFormat format;
    int rc;

    if (!out_image) {
        return QWIMAGE_ERR_INVALID_ARGUMENT;
    }
    memset(out_image, 0, sizeof(*out_image));
    if (!data || !size) {
        return QWIMAGE_ERR_INVALID_ARGUMENT;
    }

    rc = qwimage_decode_page(data, size, &page);
    if (rc != QWIMAGE_OK) {
        return rc;
    }
    if (!page.data || !page.size || !page.width || !page.height) {
        qwimage_release_page(&page);
        return QWIMAGE_ERR_FORMAT;
    }
    if (page.kind == QW_PAGE_IMAGE_GRAY8) {
        channels = 1u;
        format = QWIMAGE_PIXEL_GRAY8;
    } else if (page.kind == QW_PAGE_IMAGE_RGB24) {
        channels = 3u;
        format = QWIMAGE_PIXEL_RGB24;
    } else if (page.kind == QW_PAGE_IMAGE_RGBA32) {
        channels = 4u;
        format = QWIMAGE_PIXEL_RGBA32;
    } else {
        qwimage_release_page(&page);
        return QWIMAGE_ERR_UNSUPPORTED;
    }
    if ((size_t)page.width > SIZE_MAX / channels) {
        qwimage_release_page(&page);
        return QWIMAGE_ERR_FORMAT;
    }
    stride = (size_t)page.width * channels;
    if ((size_t)page.height > SIZE_MAX / stride) {
        qwimage_release_page(&page);
        return QWIMAGE_ERR_FORMAT;
    }
    expected_size = stride * (size_t)page.height;
    if (page.size != expected_size) {
        qwimage_release_page(&page);
        return QWIMAGE_ERR_FORMAT;
    }

    out_image->pixels = (uint8_t *)page.data;
    out_image->size = page.size;
    out_image->stride = stride;
    out_image->width = page.width;
    out_image->height = page.height;
    out_image->format = format;
    page.data = NULL;
    qwimage_release_page(&page);
    return QWIMAGE_OK;
}

void qwimage_free(QwImage *image)
{
    if (!image) {
        return;
    }
    free(image->pixels);
    memset(image, 0, sizeof(*image));
}

const char *qwimage_status_string(int status)
{
    switch (status) {
    case QWIMAGE_OK: return "success";
    case QWIMAGE_ERR_INVALID_ARGUMENT: return "invalid argument";
    case QWIMAGE_ERR_OUT_OF_MEMORY: return "out of memory";
    case QWIMAGE_ERR_IO: return "I/O error";
    case QWIMAGE_ERR_FORMAT: return "invalid image format";
    case QWIMAGE_ERR_UNSUPPORTED: return "unsupported image feature";
    case QWIMAGE_ERR_DECODE: return "image decode failed";
    case QWIMAGE_ERR_EXTERNAL_DECODER_REQUIRED:
        return "an external decoder is required";
    case QWIMAGE_ERR_RESOURCE_LIMIT: return "image exceeds resource limits";
    default: return "unknown image error";
    }
}
