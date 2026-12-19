#ifndef QUIREWISE_IMAGE_READER_H
#define QUIREWISE_IMAGE_READER_H

/*
 * Provider-facing reader boundary.
 *
 * The provider passes plain C data into the reader and receives owned buffers
 * back; no pixel buffer type or codec header is exposed to the provider
 * translation unit. Sequence operations (page counting, per-page PNG and
 * indexed frames) are declared in image_sequence.h.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Decodes the default image to report pixel dimensions. Returns QW_STATUS_OK
 * or a negative shared QwStatus value. */
QwStatus qwimage_reader_info(const void *data, size_t size, uint32_t *width,
                             uint32_t *height);

/* Decodes `data` and encodes it as `target` ("png", "jpg", ...). On success
 * *out is a malloc-owned buffer released with qwimage_reader_free_buffer(). */
QwStatus qwimage_reader_transcode(const void *data, size_t size,
                                  const char *target, uint8_t **out,
                                  size_t *out_size);

/* One image placement for the page rasterizer. The rectangle is in points
 * (device pixels at 1:1). */
typedef struct QwImageRasterBlock {
    const uint8_t *data;
    size_t size;
    double x0;
    double y0;
    double x1;
    double y1;
    int rotation; /* clockwise page rotation: 0, 90, 180 or 270 */
} QwImageRasterBlock;

/* Composites the given image placements onto a white page and encodes it as
 * `target`. Used when the document has no single image covering the page. */
QwStatus qwimage_reader_raster(const char *target, uint32_t width,
                               uint32_t height,
                               const QwImageRasterBlock *blocks,
                               size_t block_count, uint8_t **out,
                               size_t *out_size);

void qwimage_reader_free_buffer(void *buffer);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_READER_H */
