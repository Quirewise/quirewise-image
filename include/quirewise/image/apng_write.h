#ifndef QUIREWISE_IMAGE_APNG_WRITE_H
#define QUIREWISE_IMAGE_APNG_WRITE_H

/*
 * Quirewise::Image APNG write access (M8-A4/G3).
 *
 * Image schedules an animation (frames, delays, disposal/blend, loop count,
 * default-image policy) and delegates every APNG format rule to
 * quirewise-png's writers: acTL/fcTL sequencing, fdAT numbering, chunk
 * splitting, CRC and deterministic output.  Both the 8-bit writer (colour
 * types 0/2/4/6) and the native 16-bit writer are reachable.  No APNG parser
 * or encoder lives in Image; the read path stays in quirewise-png as well.
 *
 * Sample layouts:
 *   bit_depth 8:  samples are tight, row-major bytes (gray=1, gray+alpha=2,
 *                 RGB=3, RGBA=4 bytes per pixel); samples_size is the byte size.
 *   bit_depth 16: samples are tight, row-major host-endian uint16_t values in
 *                 the same channel order; samples_size is the byte size
 *                 (count * 2).
 * All frames use the canvas colour type and bit depth.  When
 * default_image_in_animation is 1, frames[0] supplies the IDAT image (the
 * default image is also animation frame 0) and default_samples is ignored;
 * when 0, default_samples supplies the IDAT image and every frame is an
 * fdAT frame.  Output is deterministic; on failure *out_size is 0 and no
 * partial PNG is promised.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/image/pixels.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum number of frames accepted in one QwImageApngOptions request; the
 * encode path allocates its frame table on the heap. */
#define QWIMAGE_APNG_MAX_FRAMES 4096u

typedef struct QwImageApngFrame {
    uint32_t width;
    uint32_t height;
    uint32_t x_offset;
    uint32_t y_offset;
    uint16_t delay_num;
    uint16_t delay_den;
    uint8_t dispose_op;
    uint8_t blend_op;
    uint8_t reserved8[2];
    const void *samples;
    size_t samples_size; /* bytes; 16-bit count = samples_size / 2 */
} QwImageApngFrame;

typedef struct QwImageApngOptions {
    size_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t loop_count; /* 0 = infinite */
    uint8_t color_type;  /* 0 gray, 2 RGB, 4 gray+alpha, 6 RGBA */
    uint8_t bit_depth;   /* 8 or 16 */
    uint8_t default_image_in_animation;
    uint8_t has_transparency; /* 1 = tRNS (colour type 0/2 only) */
    const void *default_samples;
    size_t default_samples_size;
    const QwImageApngFrame *frames;
    size_t frame_count;
    uint32_t max_fdat_payload; /* 0 = one fdAT per frame */
    uint16_t transparent_gray;
    uint16_t transparent_rgb[3];
} QwImageApngOptions;

void qwimage_apng_options_init(QwImageApngOptions *options);

/* Upper bound for the encoded APNG, or 0 for invalid options/overflow. */
size_t qwimage_apng_bound(const QwImageApngOptions *options);

/* Encode into caller-provided storage; *out_size receives the byte length. */
QwStatus qwimage_apng_encode(const QwImageApngOptions *options, uint8_t *out,
                             size_t out_capacity, size_t *out_size);

/* Allocating convenience: encode and return a malloc'd buffer (release with
 * qwimage_pixels_buffer_release()). */
QwStatus qwimage_apng_encode_alloc(const QwImageApngOptions *options,
                                   uint8_t **out_data, size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_APNG_WRITE_H */
