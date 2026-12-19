#ifndef QUIREWISE_IMAGE_IMAGE_H
#define QUIREWISE_IMAGE_IMAGE_H

/*
 * Quirewise::Image - raster-image provider for the v0.4 contract.
 *
 * This header exposes the Core provider registration surface.  The pixel
 * probe/decode/encode API lives in quirewise/image/pixels.h, which is included
 * here for convenience.  Core's QwImage (quirewise/core/ir.h) is the document
 * image resource; QwImagePixels (pixels.h) is the decoded/encodable raster.
 * The two types are distinct and these headers, Core's headers and Types'
 * headers may be included in any order.
 *
 * The implementation is a bridge over the seven standalone codec packages
 * (Pixel, AV1, HEVC, HEIF, WebP, JPEG XL and TIFF) and the standalone
 * PNG/JPEG/JPEG 2000 packages, plus the remaining in-tree format codecs. It is
 * a T2/B provider: images are read into the Fixed view with their encoded
 * bytes preserved, and written by re-encoding through the codec layer. The
 * readable/writable format set,
 * extension hints, content signatures and read priority are defined by the
 * private format registry (see docs/capabilities.md and
 * docs/source-layout.md). No third-party runtime is used.
 */

#include "quirewise/core/core.h"
#include "quirewise/image/pixels.h"

#ifdef __cplusplus
extern "C" {
#endif

QW_API const QwProvider *quirewise_image_provider(void);
QW_API QwStatus quirewise_image_register(QwError *error);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_IMAGE_H */
