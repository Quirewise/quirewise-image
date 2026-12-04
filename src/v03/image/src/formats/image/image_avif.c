/* AVIF (AV1 still image) decoder front end.
 *
 * Decodes the primary 'av01' item of an ISO BMFF/HEIF container with the
 * first-party AV1 intra decoder and converts the reconstructed planes to
 * packed RGB24.  Streams that use the identity matrix (gbrp) map the planes
 * directly: plane 0 is green, plane 1 blue and plane 2 red.
 */
#include "image_internal.h"
#include "av1_internal.h"
#include "heif_item.h"

#include <stdlib.h>
#include <string.h>

static int avif_clip(int value)
{
    if (value < 0) return 0;
    if (value > 255) return 255;
    return value;
}

static void avif_convert_identity(const QwAv1Image *image, uint8_t *rgb)
{
    size_t width = (size_t)image->width;
    for (int y = 0; y < image->height; ++y) {
        const uint16_t *g = image->planes[0].data + (size_t)y * image->planes[0].stride;
        const uint16_t *b = image->planes[1].data + (size_t)y * image->planes[1].stride;
        const uint16_t *r = image->planes[2].data + (size_t)y * image->planes[2].stride;
        uint8_t *out = rgb + (size_t)y * width * 3u;
        for (size_t x = 0; x < width; ++x) {
            out[x * 3u + 0u] = (uint8_t)r[x];
            out[x * 3u + 1u] = (uint8_t)g[x];
            out[x * 3u + 2u] = (uint8_t)b[x];
        }
    }
}

static int avif_matrix_709(int matrix)
{
    return matrix == 1 || matrix == 9 || matrix == 10;
}

#include <math.h>

static void avif_convert_yuv(const QwAv1Image *image, uint8_t *rgb)
{
    int full = image->full_range != 0;
    int limited = !full;
    int is_709 = avif_matrix_709(image->matrix_coefficients);
    /* swscale stores 13-bit fixed point coefficients. */
    double crv = is_709 ? 1.5748 : 1.402;
    double cbu = is_709 ? 1.8556 : 1.772;
    double cgu = is_709 ? -0.187324 : -0.344136;
    double cgv = is_709 ? -0.468124 : -0.714136;
    const int32_t crv16 = is_709 ? 117489 : 104597;
    const int32_t cbu16 = is_709 ? 138438 : 132201;
    const int32_t cgu16 = is_709 ? -13975 : -25675;
    const int32_t cgv16 = is_709 ? -34925 : -53279;
    int crv13 = (int)floor(crv * 8192.0 + 0.5);
    int cbu13 = (int)floor(cbu * 8192.0 + 0.5);
    int cgu13 = (int)floor(cgu * 8192.0 + 0.5);
    int cgv13 = (int)floor(cgv * 8192.0 + 0.5);
    int tu[256];
    int tv[256];
    int tlu[256];
    int tlv[256];
    int cgu_l = (int)floor((double)cgu13 * 255.0 / 224.0 + 0.5);
    int cgv_l = (int)floor((double)cgv13 * 255.0 / 224.0 + 0.5);
    for (int i = 0; i < 256; ++i) {
        tu[i] = (int)floor((double)cgu13 * (double)(i - 128) / 8192.0);
        tv[i] = (int)floor((double)cgv13 * (double)(i - 128) / 8192.0);
        tlu[i] = (int)floor((double)cgu_l * (double)(i - 128) / 8192.0);
        tlv[i] = (int)floor((double)cgv_l * (double)(i - 128) / 8192.0);
    }
    for (int y = 0; y < image->height; ++y) {
        const uint16_t *yp = image->planes[0].data +
                             (size_t)y * image->planes[0].stride;
        const uint16_t *up = image->planes[1].data +
                             (size_t)(y >> image->subsampling_y) *
                                 image->planes[1].stride;
        const uint16_t *vp = image->planes[2].data +
                             (size_t)(y >> image->subsampling_y) *
                                 image->planes[2].stride;
        uint8_t *out = rgb + (size_t)y * (size_t)image->width * 3u;
        for (int x = 0; x < image->width; ++x) {
            int yy = yp[x];
            int uu = up[x >> image->subsampling_x];
            int vv = vp[x >> image->subsampling_x];
            int r, g, b;
            if (limited && (image->subsampling_x || image->subsampling_y)) {
                /* Subsampled limited-range input: swscale's 8-bit table path
                 * (13-bit coefficients, truncated chroma tables). */
                int ylin = (int)(((yy - 16) * 255) / 219.0);
                r = (int)((double)ylin +
                          (double)crv13 * (double)(vv - 128) * 255.0 / 224.0 /
                              8192.0);
                b = (int)((double)ylin +
                          (double)cbu13 * (double)(uu - 128) * 255.0 / 224.0 /
                              8192.0);
                g = ylin + tlu[uu] + tlv[vv];
            } else if (limited) {
                /* 4:4:4 limited-range input: swscale's Q13 path.  The 16.16
                 * coefficients are taken from swscale (601/709), scaled to
                 * Q13 exactly as swscale does: ((c << 13) + 0x8000) >> 16. */
                const int32_t cy13 = 9539;
                const int32_t rv13 = (int32_t)((crv16 * 8192 + 32768) >> 16);
                const int32_t bu13 = (int32_t)((cbu16 * 8192 + 32768) >> 16);
                const int32_t gu13 = (int32_t)((cgu16 * 8192 + 32768) >> 16);
                const int32_t gv13 = (int32_t)((cgv16 * 8192 + 32768) >> 16);
                int64_t rgb_r = (int64_t)cy13 * (yy - 16) +
                                (int64_t)rv13 * (vv - 128);
                int64_t rgb_b = (int64_t)cy13 * (yy - 16) +
                                (int64_t)bu13 * (uu - 128);
                int64_t rgb_g = (int64_t)cy13 * (yy - 16) +
                                (int64_t)gu13 * (uu - 128) +
                                (int64_t)gv13 * (vv - 128);
                r = (int)((rgb_r + 4096) >> 13);
                b = (int)((rgb_b + 4096) >> 13);
                g = (int)((rgb_g + 4096) >> 13);
            } else {
                r = (int)((double)yy +
                          (double)crv13 * (double)(vv - 128) / 8192.0);
                b = (int)((double)yy +
                          (double)cbu13 * (double)(uu - 128) / 8192.0);
                g = yy + tu[uu] + tv[vv];
            }
            out[x * 3u + 0u] = (uint8_t)avif_clip(r);
            out[x * 3u + 1u] = (uint8_t)avif_clip(g);
            out[x * 3u + 2u] = (uint8_t)avif_clip(b);
        }
    }
}

int qwimage_avif_decode_yuv8(const void *data, size_t size, uint8_t **out,
                            size_t *out_size, uint32_t *out_width,
                            uint32_t *out_height)
{
    QwHeifImageInfo info;
    QwAv1Image image;
    uint8_t *buf;
    size_t total;
    int width, height, cw, ch, plane;

    if (!data || !size || !out || !out_size || !out_width || !out_height)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out = NULL;
    *out_size = 0;
    memset(&info, 0, sizeof(info));
    if (!qwimage_heif_extract(data, size, qwimage_heif_fourcc("av01"), &info))
        return QW_STATUS_ERR_FORMAT;
    if (!info.payload || !info.payload_size) return QW_STATUS_ERR_FORMAT;
    memset(&image, 0, sizeof(image));
    if (!qwav1_decode_image(info.payload, info.payload_size, &image))
        return QW_STATUS_ERR_FORMAT;
    if (image.bit_depth != 8 || image.num_planes < 1 || image.width <= 0 ||
        image.height <= 0) {
        qwav1_image_free(&image);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    width = image.width;
    height = image.height;
    cw = image.num_planes > 1 ? width >> image.subsampling_x : 0;
    ch = image.num_planes > 1 ? height >> image.subsampling_y : 0;
    total = (size_t)width * (size_t)height;
    if (image.num_planes > 1) {
        if (!qwimage_checked_size_mul((size_t)cw, (size_t)ch, &total)) {
            qwav1_image_free(&image);
            return QW_STATUS_ERR_FORMAT;
        }
        total = (size_t)width * (size_t)height + 2u * total;
    }
    buf = (uint8_t *)malloc(total ? total : 1u);
    if (!buf) {
        qwav1_image_free(&image);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    {
        size_t offset = 0;
        for (plane = 0; plane < image.num_planes; ++plane) {
            int pw = (plane == 0) ? width : cw;
            int ph = (plane == 0) ? height : ch;
            int row;
            for (row = 0; row < ph; ++row) {
                const uint16_t *src = image.planes[plane].data +
                                      (size_t)row * image.planes[plane].stride;
                int c;
                for (c = 0; c < pw; ++c) buf[offset++] = (uint8_t)src[c];
            }
        }
    }
    qwav1_image_free(&image);
    *out = buf;
    *out_size = total;
    *out_width = (uint32_t)width;
    *out_height = (uint32_t)height;
    return QW_STATUS_OK;
}

int qwimage_avif_decode_page(const void *data, size_t size,
                             QwBasePageImage *out_page)
{
    QwHeifImageInfo info;
    QwAv1Image image;
    uint8_t *rgb;
    size_t pixels;
    uint32_t out_width;
    uint32_t out_height;

    if (!data || !size || !out_page) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    memset(&info, 0, sizeof(info));
    if (!qwimage_heif_extract(data, size, qwimage_heif_fourcc("av01"), &info))
        return QW_STATUS_ERR_FORMAT;
    if (!info.payload || !info.payload_size) return QW_STATUS_ERR_FORMAT;
    memset(&image, 0, sizeof(image));
    if (!qwav1_decode_image(info.payload, info.payload_size, &image))
        return QW_STATUS_ERR_FORMAT;
    if (image.bit_depth != 8 || image.num_planes < 1 ||
        image.width <= 0 || image.height <= 0) {
        qwav1_image_free(&image);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qwimage_checked_size_mul((size_t)image.width, (size_t)image.height,
                              &pixels) ||
        pixels == 0) {
        qwav1_image_free(&image);
        return QW_STATUS_ERR_FORMAT;
    }
    out_width = (uint32_t)image.width;
    out_height = (uint32_t)image.height;
    rgb = (uint8_t *)malloc(pixels * 3u);
    if (!rgb) {
        qwav1_image_free(&image);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (image.num_planes == 3 && image.matrix_coefficients == 0) {
        avif_convert_identity(&image, rgb);
    } else if (image.num_planes == 3) {
        avif_convert_yuv(&image, rgb);
    } else {
        for (int y = 0; y < image.height; ++y) {
            const uint16_t *yp = image.planes[0].data +
                                 (size_t)y * image.planes[0].stride;
            uint8_t *out = rgb + (size_t)y * (size_t)image.width * 3u;
            for (int x = 0; x < image.width; ++x) {
                out[x * 3u + 0u] = (uint8_t)yp[x];
                out[x * 3u + 1u] = (uint8_t)yp[x];
                out[x * 3u + 2u] = (uint8_t)yp[x];
            }
        }
    }
    qwav1_image_free(&image);
    out_page->data = rgb;
    out_page->size = pixels * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = out_width;
    out_page->height = out_height;
    return QW_STATUS_OK;
}
