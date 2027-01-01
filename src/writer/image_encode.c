/* Write-side public pixel API and target dispatch.
 *
 * This translation unit owns the public qwimage_pixels_encode() contract
 * (validation, budgets, cancellation, output ownership) and an explicit
 * target->encoder table over the 22 supported write targets. Encoders that
 * belong to the codec layer live in src/formats/image (or the
 * src/adapters JPEG/PNG/HEIF package bridges); the table is the only place
 * that maps a QwImageEncodeFormat to its implementation.
 *
 * Target support in this ABI version:
 * - PNG: standalone quirewise-png package (colour types 0/2/6, 8-bit, filter 0,
 *   one IDAT; straight alpha for RGBA32).
 * - JPEG: standalone quirewise-jpeg package (baseline 4:4:4 Q85).
 * - TIFF: standalone quirewise-tiff package (classic little-endian single
 *   strip; Deflate when it shrinks; historical Image defaults).
 * - WebP: standalone quirewise-webp package (static lossless VP8L from
 *   GRAY8/RGB24/RGBA32; straight alpha for RGBA32).
 * - AVIF: standalone quirewise-heif package (lossless AV1, exact RGB24).
 * - HEIC: standalone quirewise-heif package (8-bit 4:2:0 lossy, QP 26).
 *   Odd or sub-8 dimensions are padded to an even coded grid of at least
 *   8x8; a clean aperture restores the requested visible size on readback.
 * - BMP/TGA/QOI/PPM/GIF/HDR/SGI/PCX/PAM/MTV/AVS/DDS/farbfeld/AAI/RAS/MIFF:
 *   in-tree encoders, single static image.
 * RGBA32 is accepted only by the targets that can carry alpha (PNG and
 * WebP); every other target returns UNSUPPORTED instead of silently dropping
 * alpha. AVIF/HEIC accept GRAY8 or RGB24 only.
 */

#include "quirewise/image/pixels.h"

#include "adapters.h"
#include "encode_prototypes.h"

#include "image_build_features.h"
#include "image_format_stubs.h"

#if QWIMAGE_ENABLE_FORMAT_PNG
#include "quirewise/png/png.h"
#endif

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static QwStatus image_buffer_reset(QwStatus status, uint8_t **out_data,
                                   size_t *out_size)
{
    if (out_data) *out_data = NULL;
    if (out_size) *out_size = 0u;
    return status;
}

/* ------------------------------------------------------------------------- */
/* PNG                                                                       */
/* ------------------------------------------------------------------------- */

/* PNG encoding is owned by the standalone quirewise-png package. Image only
 * validates and packs the borrowed QwImagePixels into the row layout the PNG
 * encoder expects, allocates the output buffer (released by the caller through
 * qwimage_pixels_buffer_release) and maps the returned QwStatus. The PNG
 * package never returns ownership of an Image buffer and Image never frees a
 * PNG-owned temporary. */
#if QWIMAGE_ENABLE_FORMAT_PNG
static QwStatus image_encode_png(const QwImagePixels *image,
                                 uint8_t **out_data, size_t *out_size)
{
    size_t channels;
    size_t row_bytes;
    size_t bound;
    size_t encoded_size = 0u;
    uint8_t *packed = NULL;
    uint8_t *buffer = NULL;
    const uint8_t *source = image->pixels;
    QwStatus status;
    size_t row;

    if (image->format == QWIMAGE_PIXEL_GRAY8) channels = 1u;
    else if (image->format == QWIMAGE_PIXEL_RGB24) channels = 3u;
    else if (image->format == QWIMAGE_PIXEL_RGBA32) channels = 4u;
    else return QW_STATUS_ERR_INVALID_ARGUMENT;
    row_bytes = (size_t)image->width * channels;
    if (image->stride != row_bytes) {
        size_t packed_size;
        if ((size_t)image->height > SIZE_MAX / row_bytes)
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        packed_size = row_bytes * (size_t)image->height;
        packed = (uint8_t *)malloc(packed_size ? packed_size : 1u);
        if (!packed) return QW_STATUS_ERR_OUT_OF_MEMORY;
        for (row = 0u; row < (size_t)image->height; ++row) {
            memcpy(packed + row * row_bytes,
                   image->pixels + row * image->stride, row_bytes);
        }
        source = packed;
    }
    if (image->format == QWIMAGE_PIXEL_GRAY8)
        bound = qwpng_gray8_bound(image->width, image->height);
    else if (image->format == QWIMAGE_PIXEL_RGB24)
        bound = qwpng_rgb8_bound(image->width, image->height);
    else
        bound = qwpng_rgba8_bound(image->width, image->height);
    if (bound == 0u) {
        free(packed);
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    buffer = (uint8_t *)malloc(bound);
    if (!buffer) {
        free(packed);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (image->format == QWIMAGE_PIXEL_GRAY8)
        status = qwpng_encode_gray8(source, image->width, image->height,
                                    buffer, bound, &encoded_size);
    else if (image->format == QWIMAGE_PIXEL_RGB24)
        status = qwpng_encode_rgb8(source, image->width, image->height,
                                   buffer, bound, &encoded_size);
    else
        status = qwpng_encode_rgba8(source, image->width, image->height,
                                    buffer, bound, &encoded_size);
    free(packed);
    if (status != QW_STATUS_OK) {
        free(buffer);
        return status;
    }
    *out_data = buffer;
    *out_size = encoded_size;
    return QW_STATUS_OK;
}
#endif

typedef struct QwImageEncodeEntry {
    QwImageEncodeFormat format;
    int (*encode)(const QwImagePixels *image, uint8_t **out_data,
                  size_t *out_size);
} QwImageEncodeEntry;

/* Single target -> encoder mapping for the 22 supported write targets. */
static const QwImageEncodeEntry qw_image_encode_table[] = {
#if QWIMAGE_ENABLE_FORMAT_PNG
    {QWIMAGE_ENCODE_PNG, image_encode_png},
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    {QWIMAGE_ENCODE_BMP, qwimage_bmp_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    {QWIMAGE_ENCODE_TIFF, qwimage_tiff_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    {QWIMAGE_ENCODE_JPEG, qwimage_jpeg_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_WEBP
    {QWIMAGE_ENCODE_WEBP, qwimage_webp_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_TGA
    {QWIMAGE_ENCODE_TGA, qwimage_tga_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_QOI
    {QWIMAGE_ENCODE_QOI, qwimage_qoi_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_PPM
    {QWIMAGE_ENCODE_PPM, qwimage_ppm_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_GIF
    {QWIMAGE_ENCODE_GIF, qwimage_gif_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_HDR
    {QWIMAGE_ENCODE_HDR, qwimage_hdr_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_SGI
    {QWIMAGE_ENCODE_SGI, qwimage_sgi_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_PCX
    {QWIMAGE_ENCODE_PCX, qwimage_pcx_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_PAM
    {QWIMAGE_ENCODE_PAM, qwimage_pam_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_MTV
    {QWIMAGE_ENCODE_MTV, qwimage_mtv_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_AVS
    {QWIMAGE_ENCODE_AVS, qwimage_avs_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_DDS
    {QWIMAGE_ENCODE_DDS, qwimage_dds_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_FF
    {QWIMAGE_ENCODE_FARBFELD, qwimage_farbfeld_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_AAI
    {QWIMAGE_ENCODE_AAI, qwimage_aai_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_RAS
    {QWIMAGE_ENCODE_RAS, qwimage_ras_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_MIFF
    {QWIMAGE_ENCODE_MIFF, qwimage_miff_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_AVIF
    {QWIMAGE_ENCODE_AVIF, qwimage_avif_encode},
#endif
#if QWIMAGE_ENABLE_FORMAT_HEIC
    {QWIMAGE_ENCODE_HEIC, qwimage_heic_encode},
#endif
    {0, NULL}};

static const QwImageEncodeEntry *image_encode_entry(
    QwImageEncodeFormat format)
{
    size_t index;
    for (index = 0u; index < sizeof(qw_image_encode_table) /
                               sizeof(qw_image_encode_table[0]);
         ++index) {
        if (qw_image_encode_table[index].format == format) {
            return &qw_image_encode_table[index];
        }
    }
    return NULL;
}

static QwStatus image_encode_dispatch(const QwImagePixels *image,
                                      QwImageEncodeFormat format,
                                      uint8_t **out_data, size_t *out_size)
{
    const QwImageEncodeEntry *entry = image_encode_entry(format);
    if (entry == NULL) {
        return image_buffer_reset(QW_STATUS_ERR_INVALID_ARGUMENT, out_data,
                                  out_size);
    }
    return (QwStatus)entry->encode(image, out_data, out_size);
}

static int image_encode_format_valid(QwImageEncodeFormat format)
{
    return image_encode_entry(format) != NULL;
}

static QwStatus image_encode_validate(const QwImagePixels *image,
                                      size_t max_pixels)
{
    size_t channels;
    size_t row_bytes;
    size_t pixel_count;

    if (!image || !image->pixels || image->width == 0u || image->height == 0u)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (image->format == QWIMAGE_PIXEL_GRAY8) channels = 1u;
    else if (image->format == QWIMAGE_PIXEL_RGB24) channels = 3u;
    else if (image->format == QWIMAGE_PIXEL_RGBA32) channels = 4u;
    else return QW_STATUS_ERR_INVALID_ARGUMENT;
    if ((size_t)image->width > SIZE_MAX / channels)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    row_bytes = (size_t)image->width * channels;
    if (image->stride < row_bytes ||
        image->stride > SIZE_MAX / (size_t)image->height)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (image->size != image->stride * (size_t)image->height)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    pixel_count = (size_t)image->width * (size_t)image->height;
    if (pixel_count > max_pixels)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    return QW_STATUS_OK;
}

static int image_encode_options_valid(
    const QwImagePixelsEncodeOptions *options)
{
    return options == NULL || options->struct_size == 0u ||
           options->struct_size == sizeof(*options);
}

static int image_encode_cancelled(const QwImagePixelsEncodeOptions *options)
{
    return options != NULL && options->cancel != NULL &&
           options->cancel(options->cancel_context) != 0;
}

static QwStatus image_encode_impl(const QwImagePixels *image,
                                  QwImageEncodeFormat format,
                                  uint8_t **out_data, size_t *out_size,
                                  const QwImagePixelsEncodeOptions *options)
{
    size_t max_pixels;
    size_t max_encoded_bytes;
    QwStatus status;

    if (!out_data || !out_size) {
        if (out_data) *out_data = NULL;
        if (out_size) *out_size = 0u;
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_data = NULL;
    *out_size = 0u;
    if (!image_encode_options_valid(options)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!image_encode_format_valid(format)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    max_pixels = (options != NULL && options->max_pixels != 0u)
                     ? options->max_pixels
                     : QWIMAGE_PIXELS_MAX_ENCODE_PIXELS;
    status = image_encode_validate(image, max_pixels);
    if (status != QW_STATUS_OK) {
        return status;
    }
    /* PNG and WebP preserve straight alpha for RGBA32. Every other target in
     * this ABI version rejects RGBA32 instead of silently writing a
     * dropped-alpha stream. */
    if (image->format == QWIMAGE_PIXEL_RGBA32 &&
        format != QWIMAGE_ENCODE_PNG && format != QWIMAGE_ENCODE_WEBP) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (image_encode_cancelled(options)) {
        return QW_STATUS_ERR_CANCELLED;
    }
    status = image_encode_dispatch(image, format, out_data, out_size);
    if (status != QW_STATUS_OK) {
        *out_data = NULL;
        *out_size = 0u;
        return status;
    }
    max_encoded_bytes = (options != NULL) ? options->max_encoded_bytes : 0u;
    if (max_encoded_bytes != 0u && *out_size > max_encoded_bytes) {
        free(*out_data);
        *out_data = NULL;
        *out_size = 0u;
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (image_encode_cancelled(options)) {
        free(*out_data);
        *out_data = NULL;
        *out_size = 0u;
        return QW_STATUS_ERR_CANCELLED;
    }
    return QW_STATUS_OK;
}

void qwimage_pixels_encode_options_init(QwImagePixelsEncodeOptions *options)
{
    if (!options) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

QwStatus qwimage_pixels_encode(const QwImagePixels *image,
                               QwImageEncodeFormat format,
                               uint8_t **out_data, size_t *out_size)
{
    return image_encode_impl(image, format, out_data, out_size, NULL);
}

QwStatus qwimage_pixels_encode_ex(const QwImagePixels *image,
                                  QwImageEncodeFormat format,
                                  uint8_t **out_data, size_t *out_size,
                                  const QwImagePixelsEncodeOptions *options)
{
    return image_encode_impl(image, format, out_data, out_size, options);
}
