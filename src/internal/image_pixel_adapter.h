#ifndef QUIREWISE_IMAGE_INTERNAL_IMAGE_PIXEL_ADAPTER_H
#define QUIREWISE_IMAGE_INTERNAL_IMAGE_PIXEL_ADAPTER_H

/*
 * Private Quirewise::Image header.  Not installed and not part of the public
 * contract: external consumers must use quirewise/image/image.h and
 * quirewise/image/pixels.h instead of including this file.
 *
 * Pixel boundary: Quirewise::Pixel owns the generic 8-bit pixel algorithms
 * (format conversion, premultiplied alpha, affine sampling, source-over
 * compositing).  This adapter maps Image's public QwImagePixels storage
 * contract onto that API.  It adds no pixel algorithm of its own and gives
 * Image no PDF knowledge: path coverage, text hinting, PDF transparency
 * groups and soft-mask semantics stay with the PDF/SDK layer, while codec
 * policy (white compositing for legacy page rasters, scan correction,
 * animation dispose/blend scheduling) stays in its owning Image/sequence
 * layer.  The shared layer never depends on the SDK or on an Image provider.
 *
 * Storage mapping:
 *   QWIMAGE_PIXEL_GRAY8  <-> QW_PIXEL_GRAY8
 *   QWIMAGE_PIXEL_RGB24  <-> QW_PIXEL_RGB24
 *   QWIMAGE_PIXEL_RGBA32 <-> QW_PIXEL_RGBA32 (straight alpha)
 * Both types use 8-bit channels, row-major top-down rows, pixel areas
 * [i,i+1)x[j,j+1) with centre (i+0.5,j+0.5), stride >= width*channels and
 * size == stride*height.  Image never stores premultiplied pixels; Quirewise
 * Pixel uses QW_PIXEL_RGBA32_PREMUL only inside its own filtering/compositing
 * and returns straight RGBA32 or the requested Image format.  Input row
 * padding is ignored; adapter outputs are tightly packed
 * (stride == width*channels).  Quirewise Pixel status codes use the same
 * values as QwStatus; adapter calls map them explicitly rather than relying
 * on that coincidence.
 *
 * Affine sampling (same convention as Quirewise Pixel):
 *   sx = m00*dx + m01*dy + m02
 *   sy = m10*dx + m11*dy + m12
 * where destination pixel (x,y) has centre (dx,dy) = (x+0.5,y+0.5) and
 * source pixel (i,j) covers [i,i+1)x[j,j+1).  The equivalent policy follows
 * the raster baseline's general path (axis-aligned box filter or
 * rotated/sheared adaptive supersampling, transparent outside the source) and
 * is Quirewise Pixel AREA with EDGE_TRANSPARENT, selected by
 * QWIMAGE_PIXEL_SAMPLING_EQUIVALENT.  QWIMAGE_PIXEL_SAMPLING_BILINEAR is a
 * single point-bilinear sample suitable only for interior magnification (the
 * baseline's interior single-sample branch); it is not a drop-in replacement
 * for the general path (hard edges and minification differ).
 * QWIMAGE_PIXEL_SAMPLING_NEAREST matches the baseline's non-filtered aligned
 * nearest path and exact 1:1 pixel mapping.
 * Alpha-bearing sources can only be sampled to RGBA32 (Quirewise Pixel rejects
 * alpha -> non-alpha filtering as UNSUPPORTED; flatten explicitly with
 * qwimage_pixel_adapter_flatten_white or composite when a white background is
 * the intended policy).
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/image/pixels.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Destination->source affine in the Quirewise Pixel convention described above. */
typedef struct QwImagePixelAffine {
    double m00, m01, m02;
    double m10, m11, m12;
} QwImagePixelAffine;

/* Sampling policy mapped onto Quirewise Pixel modes; see the notes above. */
typedef enum QwImagePixelSamplingPolicy {
    QWIMAGE_PIXEL_SAMPLING_EQUIVALENT = 1, /* Quirewise Pixel AREA */
    QWIMAGE_PIXEL_SAMPLING_BILINEAR = 2,   /* Quirewise Pixel BILINEAR (interior) */
    QWIMAGE_PIXEL_SAMPLING_NEAREST = 3     /* Quirewise Pixel NEAREST */
} QwImagePixelSamplingPolicy;

/* Edge policy mapped onto Quirewise Pixel edge modes.  The baseline sampler
 * has no clamp mode: equivalence requires QWIMAGE_PIXEL_EDGE_TRANSPARENT. */
typedef enum QwImagePixelSamplingEdge {
    QWIMAGE_PIXEL_EDGE_CLAMP = 1,
    QWIMAGE_PIXEL_EDGE_TRANSPARENT = 2
} QwImagePixelSamplingEdge;

/* Zero fields select defaults (area-equivalent, transparent edge, Quirewise
 * Pixel budgets, no cancellation).  struct_size must be 0 or sizeof(*options). */
typedef struct QwImagePixelSamplingOptions {
    size_t struct_size;
    QwImagePixelSamplingPolicy policy;
    QwImagePixelSamplingEdge edge;
    size_t max_pixels; /* 0 -> Quirewise Pixel default 20,000,000 */
    size_t max_bytes;  /* 0 -> 4 * effective max_pixels */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImagePixelSamplingOptions;

/* Zero fields select defaults (opacity 255, no cancellation).  opacity == 0
 * selects 255 (same convention as Quirewise Pixel); skip the call for a no-op. */
typedef struct QwImagePixelCompositeOptions {
    size_t struct_size;
    uint8_t opacity;
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImagePixelCompositeOptions;

void qwimage_pixel_sampling_options_init(QwImagePixelSamplingOptions *options);
void qwimage_pixel_composite_options_init(
    QwImagePixelCompositeOptions *options);

/* Validate the Image pixel storage contract (8-bit GRAY8/RGB24/RGBA32,
 * positive dimensions <= 32768, stride >= width*channels, size ==
 * stride*height, no overflow).  Returns 1 valid, 0 invalid. */
int qwimage_pixel_adapter_validate(const QwImagePixels *image);

/*
 * Convert src into a newly allocated, tightly packed Image raster of
 * dst_format.  Formats: GRAY8, RGB24, RGBA32 (straight).  An alpha-bearing
 * source is reduced to GRAY8/RGB24 only when every pixel has A == 255
 * (lossless); partial alpha returns QW_STATUS_ERR_UNSUPPORTED and resets
 * *out instead of silently dropping alpha.  GRAY8 replicates grey to RGB;
 * RGB24/RGBA32 reduce to GRAY8 with Quirewise Pixel's integer luma rule
 * (77*R + 150*G + 29*B + 128) >> 8.  Input row padding is ignored.  On
 * success *out owns its pixels and is released with qwimage_pixels_release();
 * on any failure *out is zeroed.
 */
QwStatus qwimage_pixel_adapter_convert(const QwImagePixels *src,
                                       QwImagePixelFormat dst_format,
                                       QwImagePixels *out);

/*
 * Sample src into a newly allocated width x height raster of dst_format.
 * Output ownership follows qwimage_pixel_adapter_convert().
 *
 * Policy mapping: EQUIVALENT -> Quirewise Pixel AREA, BILINEAR -> Quirewise
 * Pixel BILINEAR, NEAREST -> Quirewise Pixel NEAREST.  Edge defaults to
 * transparent.  For PDF raster integration the affine is derived from the
 * raster placement (`pdf_raster_path.c`: ex/ey/ax/ay/bx/by and det) as:
 *   m00 = W*by/det,  m01 = -W*bx/det, m02 = W*(bx*ey - by*ex)/det
 *   m10 = H*ay/det,  m11 = -H*ax/det, m12 = H - H*(ay*ex - ax*ey)/det
 * with W,H the source sample dimensions, and the baseline's
 * u = s = (by*X - bx*Y)/det and top-down v = 1 - t mapping to sx = W*u,
 * sy = H*v.
 *
 * An alpha-bearing source requires an alpha-bearing destination (RGBA32);
 * sampling to GRAY8/RGB24 returns QW_STATUS_ERR_UNSUPPORTED, even when every
 * pixel is currently opaque, because filtering creates partial coverage.
 * A non-alpha source may target any format.  Budgets bound the destination;
 * cancellation is polled before each destination row (a cancelled call frees
 * and zeroes its output, discarding partially written rows).  A matrix with a
 * non-finite entry, an invalid option/struct_size, or a degenerate zero
 * footprint follows the Quirewise Pixel contract (INVALID_ARGUMENT; zero
 * footprint gives zero output).
 */
QwStatus qwimage_pixel_adapter_sample(const QwImagePixels *src,
                                      const QwImagePixelAffine *affine,
                                      uint32_t width, uint32_t height,
                                      QwImagePixelFormat dst_format,
                                      const QwImagePixelSamplingOptions *options,
                                      QwImagePixels *out);

/*
 * Source-over composite src over *dst at offset (x,y) (source top-left maps
 * to destination pixel (x,y)); negative and out-of-range offsets are clipped.
 * dst is modified in place and may be GRAY8, RGB24 or RGBA32 straight; src
 * may be any Image format.  Partial alpha is never dropped: an opaque
 * destination receives the source blended onto it, an RGBA32 destination
 * receives straight-alpha source-over.  A fully transparent effective source
 * leaves dst pixels bit-exact unchanged.  dst and src must not overlap.
 * On the Quirewise Pixel contract, validation failures leave dst untouched; a
 * cancelled call may have written earlier rows and reports
 * QW_STATUS_ERR_CANCELLED.
 */
QwStatus qwimage_pixel_adapter_composite(
    QwImagePixels *dst, const QwImagePixels *src, int32_t x, int32_t y,
    const QwImagePixelCompositeOptions *options);

/*
 * Composite src over an opaque white canvas into a newly allocated RGB24
 * raster (legacy Image page-raster policy: alpha-bearing sources are flattened
 * onto white before sampling/encoding).  Integer-equivalent to the legacy
 * per-pixel (C*A + 255*(255-A) + 127)/255 rule; GRAY8 is replicated to RGB.
 * Output ownership follows qwimage_pixel_adapter_convert().
 */
QwStatus qwimage_pixel_adapter_flatten_white(const QwImagePixels *src,
                                             QwImagePixels *out);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_INTERNAL_IMAGE_PIXEL_ADAPTER_H */
