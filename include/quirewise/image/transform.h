#ifndef QUIREWISE_IMAGE_TRANSFORM_H
#define QUIREWISE_IMAGE_TRANSFORM_H

/*
 * Quirewise::Image generic pixel transforms.
 *
 * Quarter-turn (90/180/270) rotation of a tightly/loosely strided U8 pixel
 * raster.  The pixel algorithm lives in Quirewise::ImgProc (qwimg_rotate90),
 * which in turn uses Quirewise::Pixel sampling primitives; Image only adapts
 * QwImagePixels and owns the allocation/error contract.  The result is a new
 * owned QwImagePixels with the same format; four quarter turns restore every
 * sample exactly.  RGBA may be straight or premultiplied (rotation is
 * lossless and does not change alpha representation).
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/core/core.h"
#include "quirewise/image/pixels.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QwImagePixelsRotateOptions {
    size_t struct_size;          /* 0 or sizeof(this struct) */
    uint32_t flags;              /* must be 0 */
    uint32_t reserved0;
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
    uint64_t max_output_bytes;   /* 0 = no extra cap */
    uint64_t max_workspace_bytes;/* 0 = library default */
    uint64_t reserved64[2];      /* must be 0 */
} QwImagePixelsRotateOptions;

void qwimage_pixels_rotate_options_init(QwImagePixelsRotateOptions *options);

/*
 * Rotates `src` clockwise by `quarter_turns` right-angle steps (any integer
 * accepted modulo 4; 1 = 90 CW, 2 = 180, 3 = 270 CW).  Supported formats are
 * QWIMAGE_PIXEL_GRAY8, RGB24 and RGBA32 with stride >= width*channels and
 * size >= stride*height.  On success *out is a newly allocated tight raster
 * of the rotated dimensions (swapped for odd turns); the caller releases
 * out->pixels with qwimage_pixels_release().  On failure *out is zeroed and
 * no pixels are retained.  `out` must not alias `src` (NULL out or out==src
 * returns INVALID_ARGUMENT; the source struct is not modified).  Failure
 * statuses: INVALID_ARGUMENT (null/bad raster/options/alias), UNSUPPORTED
 * (format other than GRAY8/RGB24/RGBA32 or ImgProc backend limits),
 * RESOURCE_LIMIT (dimension/overflow/max_output_bytes/max_workspace_bytes),
 * CANCELLED, OUT_OF_MEMORY, INTERNAL.
 */
QwStatus qwimage_pixels_rotate_quarter(const QwImagePixels *src,
                                       int quarter_turns,
                                       const QwImagePixelsRotateOptions *options,
                                       QwImagePixels *out);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_TRANSFORM_H */
