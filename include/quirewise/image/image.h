#ifndef QUIREWISE_IMAGE_IMAGE_H
#define QUIREWISE_IMAGE_IMAGE_H

/*
 * Quirewise::Image - raster-image provider for the v0.4 contract.
 *
 * The implementation is a bridge over the restored v0.3 image codecs
 * (absorbed v0.3 image sources). It is a T2/B provider: images are
 * read into the Fixed view with their encoded bytes preserved, and written by
 * re-encoding through the legacy codecs. No third-party runtime is used.
 */

#include "quirewise/core/core.h"

#ifdef __cplusplus
extern "C" {
#endif

QW_API const QwProvider *quirewise_image_provider(void);
QW_API QwStatus quirewise_image_register(QwError *error);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_IMAGE_H */
