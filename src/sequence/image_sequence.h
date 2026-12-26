#ifndef QUIREWISE_IMAGE_SEQUENCE_H
#define QUIREWISE_IMAGE_SEQUENCE_H

/*
 * Private sequence boundary: frame/page counting, indexed frame decode and
 * per-page PNG emission.
 *
 * Index semantics (mirrored in include/quirewise/image/pixels.h and
 * docs/format-families.md):
 *
 *   - APNG: animation frame index 0..acTL num_frames-1. When the first fcTL
 *     precedes IDAT, the default image is animation frame 0 (index 0 returns
 *     the composed frame, identical to the default image for that layout).
 *     When the first fcTL follows IDAT, the default image is not part of the
 *     animation: qwimage_pixels_decode() still returns the static default
 *     image, while decode_frame(0) returns the first animation frame (the
 *     first fdAT frame). acTL num_frames must equal the actual fcTL count;
 *     an inconsistent or unreadable animation is an error, never page 1.
 *   - WebP animation: display-order frame 0..frame_count-1. Animated WebP has
 *     no separate default still image; the still decode verb keeps returning
 *     UNSUPPORTED so no frame is silently dropped.
 *   - GIF: animation frame index; frames are composed on the logical screen
 *     canvas with partial-frame offsets, transparency and disposal 2/3
 *     (see qwimage_gif_decode_frame / pixels.h); GIF frame delay and loop
 *     count, APNG delay/num_plays and WebP duration/loop are available
 *     through qwimage_pixels_animation_timing.
 *   - TIFF: page index = IFD chain order.
 *   - DICOM: frame index (DICOM frame number order).
 *   - DCX: page index.
 *   - PSD/PSB: index 0 is the composite, 1..layer_count are layers.
 *   - every other format: a single image, index 0.
 *
 * The sequence module reports page-count failures for APNG and animated WebP
 * instead of falling back to one page, and the provider no longer skips pages
 * whose PNG emission fails.
 *
 * WebP animation hooks: the standalone quirewise-webp package owns
 * container parsing, per-frame decoding and spec-compliant canvas compositing
 * (background fill, dispose, alpha blending). The functions below are a thin
 * adapter over its public animation API so the sequence layer can
 * wire WebP frame access into image_pages.c / image_api.c without duplicating
 * frame algorithms:
 *
 *   - frame indices are display order 0..frame_count-1; frame 0 is the first
 *     displayed frame (animated WebP has no separate default still image);
 *   - read() returns the legacy RGB24 snapshot over opaque white, read_rgba()
 *     returns the canvas as straight RGBA32 (preferred for page emission);
 *   - compositing is already applied by the package, so callers must not
 *     apply blend/dispose a second time; frame_info() exposes the raw per-frame
 *     metadata for assertions/metadata emission;
 *   - loop_count 0 means infinite; background is 0xAARRGGBB.
 *
 * The sequence layer wires WebP animation frame count into qwimage_sequence_page_count and
 * indexed frames into qwimage_sequence_decode_frame / page_png through
 * qwimage_webp_animation_frame_page(), and the provider exposes one Fixed
 * page per frame.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/types/page.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Number of addressable pages/frames/layers; 1 for single-image inputs. */
QwStatus qwimage_sequence_page_count(const void *data, size_t size,
                                     size_t *out_count);

/* Encodes page/frame/layer `index` as a PNG byte stream. */
QwStatus qwimage_sequence_page_png(const void *data, size_t size, size_t index,
                                   uint8_t **out, size_t *out_size,
                                   uint32_t *out_width,
                                   uint32_t *out_height);

/* Decodes page/frame/layer `index` (index > 0) into a new page image. */
QwStatus qwimage_sequence_decode_frame(const void *data, size_t size,
                                       size_t index, QwPageImage *out_page);

/* --- WebP animation hooks (standalone quirewise-webp package) ------------- */

typedef struct QwImageWebpAnimation QwImageWebpAnimation;

/* Plain per-frame metadata mirrored from the WebP ANMF header. Values:
 * codec 1 = VP8, 2 = VP8L; blend 0 = alpha blend, 1 = overwrite;
 * dispose 0 = none, 1 = background. */
typedef struct QwImageWebpFrameInfo {
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t duration_ms;
    int codec;
    int blend;
    int dispose;
    uint32_t flags;
    int has_alpha;
} QwImageWebpFrameInfo;

/* Opens an animated WebP (copies / borrows the encoded bytes). A still WebP
 * returns UNSUPPORTED; malformed input returns FORMAT. out_frame_count
 * receives the ANMF frame count; *out_animation is NULL on failure. */
int qwimage_webp_animation_create(const void *data, size_t size,
                                  QwImageWebpAnimation **out_animation,
                                  size_t *out_frame_count);
/* The borrowed data must outlive the animation object. */
int qwimage_webp_animation_create_borrowed(const void *data, size_t size,
                                           QwImageWebpAnimation **out_animation,
                                           size_t *out_frame_count);
void qwimage_webp_animation_free(QwImageWebpAnimation *animation);

/* Canvas geometry / loop count / background (0xAARRGGBB). */
int qwimage_webp_animation_canvas(const QwImageWebpAnimation *animation,
                                  uint32_t *out_width, uint32_t *out_height);
int qwimage_webp_animation_loop_count(const QwImageWebpAnimation *animation,
                                      uint16_t *out_loop_count);
int qwimage_webp_animation_background(const QwImageWebpAnimation *animation,
                                      uint32_t *out_argb);
int qwimage_webp_animation_frame_count(const QwImageWebpAnimation *animation,
                                       size_t *out_count);

/* Per-frame metadata for index < frame_count. */
int qwimage_webp_animation_frame_info(const QwImageWebpAnimation *animation,
                                      size_t index,
                                      QwImageWebpFrameInfo *out_info);
int qwimage_webp_animation_frame_duration(const QwImageWebpAnimation *animation,
                                          size_t index,
                                          uint32_t *out_duration_ms);

/* Composited canvas at `index` in display order. Random access is supported
 * (an earlier frame replays from frame 0). read() yields the legacy RGB24
 * over-white snapshot; read_rgba() yields straight RGBA32 and is the form
 * the sequence layer should retain for page emission. On failure out_page is zeroed and no
 * buffer is returned. */
int qwimage_webp_animation_read(QwImageWebpAnimation *animation, size_t index,
                                QwPageImage *out_page);
int qwimage_webp_animation_read_rgba(QwImageWebpAnimation *animation,
                                     size_t index, QwPageImage *out_page);

/* Decode one composited animation frame directly from encoded bytes.
 * Returns straight RGBA32 when the composited canvas carries any non-opaque
 * pixel and RGB24 when every pixel is opaque (matching the still WebP alpha
 * policy). Still WebP returns UNSUPPORTED; malformed input returns FORMAT;
 * index >= frame_count returns INVALID_ARGUMENT and leaves out_page zeroed. */
int qwimage_webp_animation_frame_page(const void *data, size_t size,
                                      size_t index, QwPageImage *out_page);

/* 1 when index 0 of this input must be produced by the sequence
 * composition path (APNG, animated WebP) rather than the static default-image
 * decode; 0 for every other input (including still WebP). */
int qwimage_sequence_frame_zero_is_animated(const void *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_SEQUENCE_H */
