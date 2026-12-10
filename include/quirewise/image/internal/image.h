#ifndef QUIREWISE_IMAGE_IMAGE_H
#define QUIREWISE_IMAGE_IMAGE_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(QUIREWISE_IMAGE_IMAGE_BUILD_SHARED)
#  if defined(QUIREWISE_IMAGE_IMAGE_EXPORTS)
#    define QUIREWISE_IMAGE_IMAGE_API __declspec(dllexport)
#  else
#    define QUIREWISE_IMAGE_IMAGE_API __declspec(dllimport)
#  endif
#elif defined(_WIN32) && defined(QWIMAGE_BUILD_SHARED)
#  if defined(QWIMAGE_EXPORTS)
#    define QUIREWISE_IMAGE_IMAGE_API __declspec(dllexport)
#  else
#    define QUIREWISE_IMAGE_IMAGE_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && (defined(QUIREWISE_IMAGE_IMAGE_BUILD_SHARED) || \
                            defined(QWIMAGE_BUILD_SHARED))
#  define QUIREWISE_IMAGE_IMAGE_API __attribute__((visibility("default")))
#else
#  define QUIREWISE_IMAGE_IMAGE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_IMAGE_IMAGE_ABI_VERSION 1u

typedef enum QwImageStatus {
    QWIMAGE_OK = 0,
    QWIMAGE_ERR_INVALID_ARGUMENT = -1,
    QWIMAGE_ERR_OUT_OF_MEMORY = -2,
    QWIMAGE_ERR_IO = -3,
    QWIMAGE_ERR_FORMAT = -4,
    QWIMAGE_ERR_UNSUPPORTED = -5,
    QWIMAGE_ERR_DECODE = -6,
    QWIMAGE_ERR_EXTERNAL_DECODER_REQUIRED = -9,
    QWIMAGE_ERR_RESOURCE_LIMIT = -11
} QwImageStatus;

typedef enum QwImagePixelFormat {
    QWIMAGE_PIXEL_GRAY8 = 1,
    QWIMAGE_PIXEL_RGB24 = 2,
    QWIMAGE_PIXEL_RGBA32 = 3
} QwImagePixelFormat;

/*! Decoded pixel storage is owned by this value and released with qw_image_free. */
typedef struct QwImage {
    uint8_t *pixels;
    size_t size;
    size_t stride;
    uint32_t width;
    uint32_t height;
    QwImagePixelFormat format;
} QwImage;

typedef enum QwImageEncodeFormat {
    QWIMAGE_ENCODE_PNG = 1,
    QWIMAGE_ENCODE_BMP,
    QWIMAGE_ENCODE_TIFF,
    QWIMAGE_ENCODE_JPEG,
    QWIMAGE_ENCODE_WEBP,
    QWIMAGE_ENCODE_TGA,
    QWIMAGE_ENCODE_QOI,
    QWIMAGE_ENCODE_PPM,
    QWIMAGE_ENCODE_GIF,
    QWIMAGE_ENCODE_HDR,
    QWIMAGE_ENCODE_SGI,
    QWIMAGE_ENCODE_PCX,
    QWIMAGE_ENCODE_PAM,
    QWIMAGE_ENCODE_MTV,
    QWIMAGE_ENCODE_AVS,
    QWIMAGE_ENCODE_DDS,
    QWIMAGE_ENCODE_FARBFELD,
    QWIMAGE_ENCODE_AAI,
    QWIMAGE_ENCODE_RAS,
    QWIMAGE_ENCODE_MIFF
} QwImageEncodeFormat;

/*! Return the ABI version compiled into the installed image package. */
QUIREWISE_IMAGE_IMAGE_API uint32_t qwimage_abi_version(void);

/*! Returns 1 when the input matches a supported raster image probe, otherwise 0. */
QUIREWISE_IMAGE_IMAGE_API int qwimage_probe(const void *data, size_t size);

/*! Returns 1 when a path has a supported raster-image filename extension. */
QUIREWISE_IMAGE_IMAGE_API int qwimage_name_is_supported(const char *name);

/*! Decodes one still image to owned Gray8 or RGB24 pixels. On success the
 *  pixels are released with qwimage_free(); the format field is Gray8 or
 *  RGB24 and stride covers one row in bytes. */

QUIREWISE_IMAGE_IMAGE_API int qwimage_decode(const void *data,
                                        size_t size,
                                        QwImage *out_image);

/*!
 * Encode Gray8 or RGB24 pixels as PNG, BMP, baseline TIFF, baseline JPEG,
 * lossless WebP (VP8L), TGA, QOI, PPM, single-frame GIF, Radiance HDR, SGI RGB
 * or RLE PCX. GIF is single-frame and WebP carries no animation/EXIF/ICC. The
 * result is malloc-owned and must be released with qwimage_buffer_free().
 */
QUIREWISE_IMAGE_IMAGE_API int qwimage_encode(const QwImage *image,
                                        QwImageEncodeFormat format,
                                        uint8_t **out_data,
                                        size_t *out_size);

/*! Release a buffer returned by qw_image_encode(). NULL is accepted. */
QUIREWISE_IMAGE_IMAGE_API void qwimage_buffer_free(void *buffer);

/*! Release pixels returned by qw_image_decode(); NULL is accepted and the
 *  struct is reset so a second call is safe. */
QUIREWISE_IMAGE_IMAGE_API void qwimage_free(QwImage *image);
/*! Return a static human-readable name for an image status code. */
QUIREWISE_IMAGE_IMAGE_API const char *qwimage_status_string(int status);

#ifdef __cplusplus
}
#endif

#endif
