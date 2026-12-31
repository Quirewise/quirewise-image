#ifndef QUIREWISE_IMAGE_PRECISION_H
#define QUIREWISE_IMAGE_PRECISION_H

/*
 * Quirewise::Image native 16-bit raster contract (M8-A4/G3).
 *
 * The legacy QwImagePixels surface in pixels.h stays 8-bit (GRAY8/RGB24/
 * RGBA32) and is unchanged.  This header adds a separate 16-bit raster whose
 * samples are host-endian uint16_t with no implicit reduction to 8 bits, plus
 * a lossless 16-bit edit session (rotate/crop/undo/original snapshot) and an
 * explicit loss report for the legacy 8-bit decoder.
 *
 * Format rules for PNG 16-bit (IHDR validation, Adam7, tRNS promotion to
 * RGBA64, checksums, filters, deterministic encoding) are owned by
 * quirewise-png; Image owns the raster contract, the edit session, snapshot
 * and original retention, and the diagnostics.  Only PNG is routed through
 * this contract in this version; another format returns QW_STATUS_ERR_
 * UNSUPPORTED rather than silently reducing precision.
 *
 * The 16-bit edit session performs lossless sample permutations only
 * (quarter-turn rotation and rectangular crop).  No resampling, filtering or
 * colour conversion is offered for 16-bit yet; those return
 * QW_STATUS_ERR_UNSUPPORTED / are simply not exposed.  Pixel-level generic
 * 16-bit transforms belong to Pixel/ImgProc and are recorded as a public
 * capability gap.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/image/pixels.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QWIMAGE_PIXELS16_ABI_VERSION 1u

typedef enum QwImagePixels16Format {
    QWIMAGE_PIXELS16_GRAY16 = 1,       /* one uint16_t per pixel */
    QWIMAGE_PIXELS16_GRAY_ALPHA32 = 2, /* gray, alpha */
    QWIMAGE_PIXELS16_RGB48 = 3,        /* R, G, B */
    QWIMAGE_PIXELS16_RGBA64 = 4        /* R, G, B, A */
} QwImagePixels16Format;

/* Owned raster.  Start with {0}; release with qwimage_pixels16_release().
 * samples is row-major, top-down, host-endian; stride is samples per row
 * (width * channels); count is the total uint16_t sample count
 * (stride * height). */
typedef struct QwImagePixels16 {
    uint16_t *samples;
    size_t count;
    size_t stride;
    uint32_t width;
    uint32_t height;
    QwImagePixels16Format format;
} QwImagePixels16;

/* Zero fields select the format/library defaults.  struct_size must be 0 or
 * sizeof(QwImagePixels16DecodeOptions).  Limits bound the native uint16_t
 * output (width, height, total samples). */
typedef struct QwImagePixels16DecodeOptions {
    size_t struct_size;
    uint32_t max_width;
    uint32_t max_height;
    size_t max_samples;
} QwImagePixels16DecodeOptions;

void qwimage_pixels16_decode_options_init(QwImagePixels16DecodeOptions *options);

uint32_t qwimage_pixels16_abi_version(void);

/* 1 when the buffer is a 16-bit PNG (signature + IHDR bit depth 16), 0
 * otherwise.  Never decodes pixel data. */
int qwimage_pixels16_probe(const void *data, size_t size);

/* Native 16-bit decode.  Accepts PNG IHDR bit depth 16 (colour types 0/2/4/6)
 * and never rounds samples to 8 bits.  A non-16-bit PNG, a non-PNG or a
 * malformed stream returns an explicit error and leaves *out_image zeroed.
 * On success *out_image owns its samples. */
QwStatus qwimage_pixels16_decode(const void *data, size_t size,
                                 QwImagePixels16 *out_image);
QwStatus qwimage_pixels16_decode_ex(const void *data, size_t size,
                                    const QwImagePixels16DecodeOptions *options,
                                    QwImagePixels16 *out_image);

/* Encode a 16-bit raster as PNG at native precision (16-bit IHDR, exact
 * sample round-trip).  format selects only the PNG encoder; it does not
 * change the data.  On success *out_data is malloc'd and released with
 * qwimage_pixels_buffer_release(); on failure *out_data is NULL and
 * *out_size is 0. */
QwStatus qwimage_pixels16_encode(const QwImagePixels16 *image, const char *format,
                                 uint8_t **out_data, size_t *out_size);

/* Deep copy of a 16-bit raster; release with qwimage_pixels16_release(). */
QwStatus qwimage_pixels16_copy(const QwImagePixels16 *source,
                               QwImagePixels16 *out_copy);

void qwimage_pixels16_release(QwImagePixels16 *image);

/* Bit-exact region copy (x/y in pixels, half-open [x, x+width)).  Out of
 * bounds or zero size is INVALID_ARGUMENT. */
QwStatus qwimage_pixels16_region(const QwImagePixels16 *source, uint32_t x,
                                 uint32_t y, uint32_t width, uint32_t height,
                                 QwImagePixels16 *out_region);

/* Bit-exact clockwise quarter-turn rotation (0..3; values >=4 are reduced
 * modulo 4).  Gray/Gray+alpha/RGB/RGBA channel groups are preserved. */
QwStatus qwimage_pixels16_rotate(const QwImagePixels16 *source,
                                 uint32_t quarter_turns,
                                 QwImagePixels16 *out_image);

/* ---- lossless 16-bit edit session ------------------------------------- */

typedef struct QwImagePixels16Edit QwImagePixels16Edit;

typedef struct QwImagePixels16EditInfo {
    size_t struct_size;
    uint32_t width;
    uint32_t height;
    QwImagePixels16Format format;
    uint32_t snapshot_count; /* states on the current history path, incl. current */
    uint64_t current_id;     /* id of the current state (>= 1) */
    int can_undo;
    int has_original;        /* original PNG bytes were retained */
} QwImagePixels16EditInfo;

/* Create from a raster (source is copied; the caller keeps ownership). */
QwStatus qwimage_pixels16_edit_create(const QwImagePixels16 *source,
                                      QwImagePixels16Edit **out_edit);
/* Create by decoding a 16-bit PNG; the original encoded bytes are retained
 * unchanged and can be retrieved with edit_original_png_copy(). */
QwStatus qwimage_pixels16_edit_create_from_png(const void *data, size_t size,
                                               QwImagePixels16Edit **out_edit);
/* Lossless edits.  Each successful edit commits a new snapshot (new
 * current_id); on failure the session is unchanged. */
QwStatus qwimage_pixels16_edit_rotate(QwImagePixels16Edit *edit,
                                      uint32_t quarter_turns);
QwStatus qwimage_pixels16_edit_crop(QwImagePixels16Edit *edit, uint32_t x,
                                    uint32_t y, uint32_t width, uint32_t height);
/* Undo to the previous state; the undone state is dropped (a subsequent edit
 * continues from the restored state).  Without history it is INVALID_ARGUMENT
 * and the session is unchanged. */
QwStatus qwimage_pixels16_edit_undo(QwImagePixels16Edit *edit);
QwStatus qwimage_pixels16_edit_info(const QwImagePixels16Edit *edit,
                                    QwImagePixels16EditInfo *out_info);
/* Copy a region of the current state (bit-exact; unchanged samples are
 * identical to the original for pure permutations/crops). */
QwStatus qwimage_pixels16_edit_region(const QwImagePixels16Edit *edit,
                                     uint32_t x, uint32_t y, uint32_t width,
                                     uint32_t height,
                                     QwImagePixels16 *out_region);
/* Deep copy of the current state or of the original (pre-edit) state. */
QwStatus qwimage_pixels16_edit_current_copy(const QwImagePixels16Edit *edit,
                                            QwImagePixels16 *out_copy);
QwStatus qwimage_pixels16_edit_original_copy(const QwImagePixels16Edit *edit,
                                             QwImagePixels16 *out_copy);
/* Copy the retained original encoded PNG bytes (malloc'd, released with
 * qwimage_pixels_buffer_release()).  UNSUPPORTED when the session was created
 * from a raster without original bytes. */
QwStatus qwimage_pixels16_edit_original_png_copy(const QwImagePixels16Edit *edit,
                                                 void **out_data,
                                                 size_t *out_size);
/* Encode the current state as a 16-bit PNG. */
QwStatus qwimage_pixels16_edit_encode_png(const QwImagePixels16Edit *edit,
                                          uint8_t **out_data, size_t *out_size);
void qwimage_pixels16_edit_release(QwImagePixels16Edit *edit);

/* ---- explicit down-conversion diagnostics for the legacy 8-bit path --- */

/* Filled by qwimage_pixels_decode_loss().  source_* describe the input as
 * reported by the format header when known (PNG IHDR; 0 otherwise).
 * downconverted_16_to_8 is 1 when the input is a 16-bit PNG that the legacy
 * 8-bit decode rounded to 8 bits; metadata_not_exposed is 1 when the input
 * carries ancillary chunks the 8-bit pixel contract does not surface (use
 * the metadata API to read them).  detail is a static string. */
typedef struct QwImagePixelsDecodeLoss {
    size_t struct_size;
    uint32_t source_width;
    uint32_t source_height;
    uint8_t source_bit_depth;
    uint8_t source_color_type;
    uint8_t downconverted_16_to_8;
    uint8_t metadata_not_exposed;
    const char *detail;
} QwImagePixelsDecodeLoss;

/* Runs the legacy 8-bit qwimage_pixels_decode() contract AND fills an explicit
 * loss report.  The old qwimage_pixels_decode() behaviour is unchanged. */
QwStatus qwimage_pixels_decode_loss(const void *data, size_t size,
                                    QwImagePixels *out_image,
                                    QwImagePixelsDecodeLoss *out_loss);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_PRECISION_H */
