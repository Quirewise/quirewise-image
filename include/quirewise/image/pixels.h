#ifndef QUIREWISE_IMAGE_PIXELS_H
#define QUIREWISE_IMAGE_PIXELS_H

/*
 * Quirewise::Image - public image pixel interface.
 *
 * This header is the pixel-level public API of Quirewise::Image: probe,
 * decode (including indexed frames/pages/layers), encode, and release.
 *
 * It is deliberately separate from Core's document model.  Core's QwImage
 * (quirewise/core/ir.h) is a document image resource: media type, resource
 * name, href, embedded encoded bytes and the declared pixel dimensions for the
 * document IR.  QwImagePixels below is an owned raster of decoded or
 * encodable samples.  Both types may appear in the same translation unit, and
 * this header, quirewise/core/core.h and the quirewise/types headers may be
 * included in any order.
 *
 * This header depends only on C11 and quirewise/types/status.h.  It does not
 * include Core and does not expose any private or format-internal header.
 * Consumers never include files from a private "internal" directory.
 *
 * ---------------------------------------------------------------------------
 * Pixel storage contract
 * ---------------------------------------------------------------------------
 *
 * QwImagePixels describes a row-major, top-down raster:
 *
 *   - width and height are in pixels and are both greater than zero.
 *   - format selects the channel layout; every channel is 8 bits:
 *       QWIMAGE_PIXEL_GRAY8   one gray sample per pixel (stride >= width).
 *       QWIMAGE_PIXEL_RGB24   R, G, B bytes per pixel (stride >= width * 3).
 *       QWIMAGE_PIXEL_RGBA32  R, G, B, A bytes per pixel (stride >= width * 4).
 *     Higher bit-depth sources are reduced to 8 bits per channel by the
 *     codec that decodes them, with that codec's rounding rule.
 *   - Row 0 is the top row.  Rows are stored in increasing y order.
 *   - stride is the distance in bytes between the starts of consecutive rows.
 *     It is at least width * channels; padding bytes between the end of a row
 *     and the start of the next row are unspecified and must not be assumed
 *     to be zero.
 *   - size is the number of valid bytes in pixels and equals stride * height.
 *   - Alpha semantics: Image never premultiplies colour and never composites
 *     an RGBA32 result onto a background.  For a straight-alpha source the
 *     RGBA32 RGB channels hold unassociated colour, A == 0 is fully
 *     transparent and A == 255 is fully opaque.  A decoder that can retain
 *     alpha returns RGBA32 and preserves the source alpha channel; a decoder
 *     that cannot retain alpha returns RGB24 after that codec's documented
 *     composite instead of an RGBA32 result with dropped alpha.
 *     Known baseline limitation in this ABI version: the JPEG 2000 decoder
 *     maps every alpha codestream to RGBA32 without distinguishing a
 *     straight-alpha declaration from a premultiplied-alpha declaration
 *     (cdef type 1 versus type 2).  For a JP2 container declaring
 *     premultiplied alpha, the RGBA32 RGB bytes are therefore the codec's
 *     premultiplied samples with the alpha channel preserved; Image does not
 *     unpremultiply them.  Callers that composite must not assume straight
 *     alpha for such inputs until codec/pixel alpha unification resolves this.
 *     PNG (colour types 4/6 and tRNS on grey/RGB/palette) and WebP
 *     alpha-bearing inputs decode to RGBA32 straight alpha and are never
 *     composited here. The GIF decode path composites alpha-bearing inputs
 *     onto white to RGB24.
 *   - Image performs no colour management.  For RGB24/RGBA32 the values are
 *     the RGB bytes produced by the format codec.
 *
 * ---------------------------------------------------------------------------
 * Ownership and release
 * ---------------------------------------------------------------------------
 *
 * All buffers returned by this API are allocated by the linked Image library
 * on the C heap and are owned by the caller after a successful call:
 *
 *   - A QwImagePixels returned by decode owns its pixels and is released with
 *     qwimage_pixels_release().  Pass a zero-initialized ({0}) or already
 *     released value.  On success ownership moves to the caller.  On any
 *     failure the output value is reset to zero.
 *   - A byte buffer returned by encode owns its bytes and is released with
 *     qwimage_pixels_buffer_release().  On any failure *out_data is set to
 *     NULL and *out_size to 0.
 *   - The two release functions are the supported way to release library
 *     buffers.  They accept NULL, reset the value to zero and are safe to
 *     call again on the reset value; they never need the original buffer size.
 *   - A QwImagePixels passed to encode is borrowed and is never modified or
 *     released by encode.
 *
 * ---------------------------------------------------------------------------
 * Status, errors and cancellation
 * ---------------------------------------------------------------------------
 *
 * Every function that returns QwStatus returns QW_STATUS_OK (0) on success
 * and a negative QwStatus value on failure.  Success is never reported as 1.
 * Probe and filename-extension helpers are boolean predicates: they return 1
 * when the predicate is true and 0 otherwise, and are not status codes.
 *
 * Common failure codes:
 *   QW_STATUS_ERR_INVALID_ARGUMENT  NULL/empty input or output arguments,
 *                                   malformed QwImagePixels (bad format,
 *                                   zero dimension, stride/size mismatch,
 *                                   unknown encode format), out-of-range frame
 *                                   index, or an unsupported struct_size.
 *   QW_STATUS_ERR_OUT_OF_MEMORY     allocation failure.
 *   QW_STATUS_ERR_FORMAT            input is recognised but malformed, or a
 *                                   codec produced inconsistent dimensions.
 *   QW_STATUS_ERR_UNSUPPORTED       recognised input or requested operation
 *                                   is outside the implemented subset, e.g.
 *                                   animated WebP decode or encoding RGBA32
 *                                   to a target other than PNG or WebP (the
 *                                   targets that carry straight alpha).
 *   QW_STATUS_ERR_DECODE            a codec failed after format recognition.
 *   QW_STATUS_ERR_RESOURCE_LIMIT    an image or buffer exceeds the effective
 *                                   resource budget.
 *   QW_STATUS_ERR_CANCELLED         the cancel callback requested stop.
 *   QW_STATUS_ERR_EXTERNAL_DECODER_REQUIRED
 *                                   reserved for formats that need an external
 *                                   decoder; not returned by current codecs.
 *   QW_STATUS_ERR_INTERNAL          unexpected internal state.
 *   QW_STATUS_ERR_IO                reserved; this in-memory API performs no
 *                                   file I/O.
 * qw_status_name(), qw_status_action() and qw_status_category() from
 * quirewise/types/status.h describe every status value.
 *
 * Cancellation (decode options): the callback is polled before the codec call
 * and again after it returns.  Codecs in this ABI version do not poll inside a
 * single scan/encode loop, so cancellation takes effect at the next poll
 * boundary and never interrupts a half-written return value: outputs are
 * zeroed (or freed) before QW_STATUS_ERR_CANCELLED is returned.  The callback
 * runs on the calling thread; its context is borrowed and must outlive the
 * call.
 *
 * ---------------------------------------------------------------------------
 * Resource budgets
 * ---------------------------------------------------------------------------
 *
 * Built-in decode ceilings (also the defaults when an option field is zero):
 *   max width       QWIMAGE_PIXELS_MAX_DIMENSION       (32768)
 *   max height      QWIMAGE_PIXELS_MAX_DIMENSION       (32768)
 *   max pixels      QWIMAGE_PIXELS_MAX_DECODED_PIXELS  (20000000)
 *   max bytes       QWIMAGE_PIXELS_MAX_DECODED_BYTES   (80000000; the
 *                   default is 4 * the effective max_pixels)
 *
 * Built-in encode default:
 *   max pixels      QWIMAGE_PIXELS_MAX_ENCODE_PIXELS   (67108864)
 *   max output      QWIMAGE_PIXELS_MAX_ENCODED_BYTES   (0 = no additional
 *                                                         public cap; the
 *                                                         target codec's own
 *                                                         limit applies)
 *
 * Option fields are upper bounds: a caller may make a budget stricter, but
 * cannot raise the codecs' built-in ceilings.  Decode budgets are checked on
 * the result returned by the codec; the codecs enforce their built-in
 * dimension/pixel ceilings during decoding, so a stricter caller budget
 * bounds the returned image but may not prevent transient codec allocation.
 * Encode pixel budgets are checked before invoking the target encoder.
 * Exceeding a budget returns QW_STATUS_ERR_RESOURCE_LIMIT and leaves outputs
 * reset.  Target encoders may impose additional format-specific limits and
 * report a negative QwStatus; callers must treat every negative status as
 * failure.
 *
 * ---------------------------------------------------------------------------
 * ABI and frame indexes
 * ---------------------------------------------------------------------------
 *
 * QWIMAGE_PIXELS_ABI_VERSION is bumped for any incompatible change to the
 * declarations below.  qwimage_pixels_abi_version() reports the value compiled
 * into the linked library; compare it with the header value to detect a
 * mismatched library.
 *
 * Frame/page/layer read: qwimage_pixels_frame_count() reports how many
 * addressable images the input exposes.  Index 0 is always the default image
 * (for layered PSD/PSB it is the composite; for animated WebP there is no
 * separate default image and index 0 is the first displayed frame).  Index
 * domains in this ABI version:
 *   - APNG: animation frame index (0 .. acTL num_frames - 1).  When the first
 *     fcTL precedes IDAT the default image is frame 0, so index 0 returns the
 *     composed canvas identical to the default image; when the first fcTL
 *     follows IDAT the default image is not part of the animation,
 *     qwimage_pixels_decode() still returns that static default image and
 *     index 0 is the first animation frame (the first fdAT frame).  Frames are
 *     composed per the APNG specification: canvas offsets, blend SOURCE/OVER,
 *     dispose NONE/BACKGROUND/PREVIOUS, with all IDAT/fdAT chunks of a frame
 *     assembled before decoding.  acTL num_frames must equal the number of
 *     fcTL chunks; a mismatch or unreadable frame is an error, never a
 *     one-page success.
 *   - animated WebP: display-order frame index (0 .. frame_count - 1) of the
 *     composited canvas (background, blend, dispose and alpha applied by the
 *     WebP package).  The still decode verb (qwimage_pixels_decode) keeps
 *     returning QW_STATUS_ERR_UNSUPPORTED for animated containers so no frame
 *     is silently dropped; use frame_count/decode_frame for animation.
 *   - multi-page TIFF: page index (IFD chain order);
 *   - GIF: animation frame index of the composed screen canvas. Canvas
 *     offsets and transparent pixels are applied while walking frames;
 *     disposal method 2 restores the frame rectangle to the logical screen
 *     background and method 3 restores the previous canvas, while 0/1 (and
 *     reserved values 4..7) leave the canvas unchanged;
 *   - DICOM: frame index;
 *   - DCX: page index;
 *   - PSD/PSB: index 0 is the composite, 1 .. layer_count are layers;
 *   - all other inputs: one image, index 0.
 * A frame index >= frame_count, or a frame that the container does not expose,
 * returns QW_STATUS_ERR_INVALID_ARGUMENT.  Resource ceilings (canvas
 * dimensions/pixels/bytes, frame counts) return QW_STATUS_ERR_RESOURCE_LIMIT.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped only for ABI-incompatible changes to the declarations below. */
#define QWIMAGE_PIXELS_ABI_VERSION 1u

/* Built-in decode/encode ceilings; zero option fields select these. */
#define QWIMAGE_PIXELS_MAX_DIMENSION ((uint32_t)32768u)
#define QWIMAGE_PIXELS_MAX_DECODED_PIXELS ((size_t)20000000u)
#define QWIMAGE_PIXELS_MAX_DECODED_BYTES ((size_t)80000000u)
#define QWIMAGE_PIXELS_MAX_ENCODE_PIXELS ((size_t)64u * 1024u * 1024u)
#define QWIMAGE_PIXELS_MAX_ENCODED_BYTES ((size_t)0u)

/* Channel layout of a decoded or encodable raster.  Every channel is 8-bit;
 * see the storage contract above for stride, row order and alpha semantics. */
typedef enum QwImagePixelFormat {
    QWIMAGE_PIXEL_GRAY8 = 1,
    QWIMAGE_PIXEL_RGB24 = 2,
    QWIMAGE_PIXEL_RGBA32 = 3
} QwImagePixelFormat;

/* Write targets.  Target codecs may support only a subset of input formats and
 * write static (single-image) output as documented by each format. */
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
    QWIMAGE_ENCODE_MIFF,
    /* HEIF-family still images through the standalone quirewise-heif package:
     * AVIF (AV1) and HEIC (HEVC). Appended after the original 20 values so
     * existing enum values keep their numbers; see the encode notes below for
     * the supported subsets. */
    QWIMAGE_ENCODE_AVIF,
    QWIMAGE_ENCODE_HEIC
} QwImageEncodeFormat;

/* Owned raster.  Start with {0}; release with qwimage_pixels_release(). */
typedef struct QwImagePixels {
    uint8_t *pixels;             /* owned; row-major, top-down, size bytes */
    size_t size;                 /* == stride * height */
    size_t stride;               /* bytes per row, >= width * channels */
    uint32_t width;
    uint32_t height;
    QwImagePixelFormat format;
} QwImagePixels;

/* Cancellation callback: return nonzero to request cancellation.  Polled at
 * the boundaries described in the header comment; context is borrowed. */
typedef int (*QwImagePixelsCancelFn)(void *context);

/* Decode budgets and cancellation.  Zero fields select the built-in defaults;
 * NULL options means all defaults.  Initialize with
 * qwimage_pixels_decode_options_init() or zero-initialize; struct_size must be
 * 0 or sizeof(QwImagePixelsDecodeOptions).  Fields are upper bounds, so a
 * value above a built-in ceiling is not an error but the codec ceiling still
 * applies. */
typedef struct QwImagePixelsDecodeOptions {
    size_t struct_size;
    uint32_t max_width;         /* 0 -> QWIMAGE_PIXELS_MAX_DIMENSION */
    uint32_t max_height;        /* 0 -> QWIMAGE_PIXELS_MAX_DIMENSION */
    size_t max_pixels;          /* 0 -> QWIMAGE_PIXELS_MAX_DECODED_PIXELS */
    size_t max_decoded_bytes;   /* 0 -> 4 * effective max_pixels
                                 *      (default 80000000) */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImagePixelsDecodeOptions;

/* Encode budgets and cancellation.  Zero fields select the built-in defaults;
 * NULL options means all defaults.  Initialize with
 * qwimage_pixels_encode_options_init() or zero-initialize; struct_size must be
 * 0 or sizeof(QwImagePixelsEncodeOptions). */
typedef struct QwImagePixelsEncodeOptions {
    size_t struct_size;
    size_t max_pixels;          /* 0 -> QWIMAGE_PIXELS_MAX_ENCODE_PIXELS */
    size_t max_encoded_bytes;   /* 0 -> no additional public byte cap */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImagePixelsEncodeOptions;

/* Fill an options value with struct_size and defaults (all budgets zero,
 * cancel NULL).  NULL is accepted and ignored. */
void qwimage_pixels_decode_options_init(QwImagePixelsDecodeOptions *options);
void qwimage_pixels_encode_options_init(QwImagePixelsEncodeOptions *options);

/* ABI version compiled into the linked Image library. */
uint32_t qwimage_pixels_abi_version(void);

/* Boolean probe: returns 1 when the input matches a supported raster-image
 * probe, 0 otherwise.  NULL or empty input returns 0.  This is not a status
 * code; use decode/decode_frame to obtain precise errors. */
int qwimage_pixels_probe(const void *data, size_t size);

/* Boolean filename hint: returns 1 when the path has an extension associated
 * with a registered readable raster format, 0 otherwise.  The hint is derived
 * from the same registry extension table that the provider uses, but is still
 * advisory: content detection and decoding do not depend on it.  NULL returns
 * 0. */
int qwimage_pixels_name_is_supported(const char *name);

/*
 * Decode the default/first image of `data` into an owned QwImagePixels.
 * `out_image` must be zero-initialized (or already released); on failure it
 * is reset to zero.  The simple entry point applies the built-in budgets;
 * qwimage_pixels_decode_ex() accepts tighter budgets and a cancel callback.
 */
QwStatus qwimage_pixels_decode(const void *data, size_t size,
                               QwImagePixels *out_image);
QwStatus qwimage_pixels_decode_ex(const void *data, size_t size,
                                  QwImagePixels *out_image,
                                  const QwImagePixelsDecodeOptions *options);

/*
 * Number of addressable frames/pages/layers exposed by `data`; see the frame
 * index contract above.  Does not decode pixels.  On failure *out_count is 0.
 */
QwStatus qwimage_pixels_frame_count(const void *data, size_t size,
                                    size_t *out_count);

/*
 * Decode frame/page/layer `frame_index` (0-based) into an owned QwImagePixels.
 * On success and failure the same ownership rules as decode apply.  An index
 * outside the count reported by qwimage_pixels_frame_count() returns
 * QW_STATUS_ERR_INVALID_ARGUMENT and leaves `out_image` zeroed.
 */
QwStatus qwimage_pixels_decode_frame(const void *data, size_t size,
                                     size_t frame_index,
                                     QwImagePixels *out_image);
QwStatus qwimage_pixels_decode_frame_ex(
    const void *data, size_t size, size_t frame_index,
    QwImagePixels *out_image, const QwImagePixelsDecodeOptions *options);

/*
 * Read animation timing for a GIF, APNG or animated WebP input. `frame_index`
 * is in the same animation-frame domain as qwimage_pixels_decode_frame (0 is
 * the default/first animation frame). `*out_delay_ms` is the frame delay in
 * milliseconds: GIF GCE centiseconds x10, APNG fcTL delay_num/delay_den
 * (integer division; denominator 0 means 100), WebP ANMF duration.
 * `*out_loop_count` is the GIF NETSCAPE2.0/ANIMEXTS1.0 loop count, APNG
 * num_plays or WebP loop count (0 means infinite when *out_has_loop is 1);
 * WebP still images and single-image inputs return UNSUPPORTED. All three
 * output pointers are required and are zeroed on failure. A non-animation or
 * unsupported input returns QW_STATUS_ERR_UNSUPPORTED; an out-of-range frame
 * or invalid argument returns QW_STATUS_ERR_INVALID_ARGUMENT.
 */
QwStatus qwimage_pixels_animation_timing(
    const void *data, size_t size, size_t frame_index, uint32_t *out_delay_ms,
    uint32_t *out_loop_count, int *out_has_loop);

/*
 * Encode a borrowed QwImagePixels into a new owned byte buffer.
 *
 * Accepted input formats: QWIMAGE_PIXEL_GRAY8 and QWIMAGE_PIXEL_RGB24 for the
 * targets implemented in this ABI version.  QWIMAGE_PIXEL_RGBA32 is accepted
 * by QWIMAGE_ENCODE_PNG (colour type 6 with straight alpha) and
 * QWIMAGE_ENCODE_WEBP (lossless VP8L with straight alpha); every other target
 * returns QW_STATUS_ERR_UNSUPPORTED instead of silently dropping alpha.  A
 * target that cannot carry the input format also returns
 * QW_STATUS_ERR_UNSUPPORTED; an unknown target enum returns
 * QW_STATUS_ERR_INVALID_ARGUMENT.  The image must satisfy the storage
 * contract above (non-NULL pixels, positive dimensions, valid format,
 * stride >= width * channels, size == stride * height).
 *
 * HEIF-family write targets (AVIF/HEIC):
 *   - QWIMAGE_ENCODE_AVIF writes a lossless AVIF still image (AV1 qindex 0,
 *     4:4:4 identity): RGB24 pixels round-trip byte-exactly. Dimensions are
 *     limited to 4096 per side and 4096x2304 pixels (quirewise-av1 encoder
 *     subset); larger images return QW_STATUS_ERR_RESOURCE_LIMIT.
     *   - QWIMAGE_ENCODE_HEIC writes an 8-bit 4:2:0 lossy HEIC still image at the
     *     HEIF package default QP (26; HEVC has no lossless mode in this subset).
     *     Odd or sub-8 dimensions are edge-padded to an even coded grid of at
     *     least 8x8; a clean aperture records the original visible rectangle, so
     *     Image reads the result back at the requested width and height rather
     *     than the coded canvas size. Round-trip differences are bounded by the
     *     lossy encoder subset documented in the Image capability statement.
 *   - GRAY8 input is expanded to RGB24 before encoding for both targets.
 *   - No quality, orientation or metadata options are exposed by this ABI:
 *     both targets write untransformed, metadata-free still images.
 *
 * On success *out_data is an owned buffer of *out_size bytes released with
 * qwimage_pixels_buffer_release(); on failure both outputs are reset (NULL/0).
 * The image is not modified.  The simple entry point applies the built-in
 * budget; qwimage_pixels_encode_ex() accepts tighter budgets and cancellation.
 */
QwStatus qwimage_pixels_encode(const QwImagePixels *image,
                               QwImageEncodeFormat format,
                               uint8_t **out_data, size_t *out_size);
QwStatus qwimage_pixels_encode_ex(const QwImagePixels *image,
                                  QwImageEncodeFormat format,
                                  uint8_t **out_data, size_t *out_size,
                                  const QwImagePixelsEncodeOptions *options);

/*
 * Encode a multi-frame GIF89a animation. `frames` borrows `frame_count`
 * GRAY8 or RGB24 QwImagePixels values; all frames must have the same positive
 * dimensions and format (RGBA32 is rejected instead of dropping alpha).
 * `delay_ms[i]` is rounded to the nearest 10 ms (GIF centisecond) and clamped
 * to the 16-bit GIF field; `loop_count` is written to the NETSCAPE2.0 loop
 * count (0 = infinite, 1..65535 accepted). Each frame is a full-canvas image
 * with disposal 1 (do not dispose) and no transparency, using the fixed
 * 256-entry GIF palette (GRAY8 identity, RGB24 3:3:2 cube).
 * `frame_count` must be 1..65535. `out_data`/`out_size` must be non-NULL and
 * are reset on every failure. The output buffer is freed with
 * qwimage_pixels_buffer_release(). Invalid frames/arguments return
 * INVALID_ARGUMENT; oversized dimensions/output return RESOURCE_LIMIT.
 */
QwStatus qwimage_pixels_encode_gif_animation(
    const QwImagePixels *const *frames, const uint32_t *delay_ms,
    size_t frame_count, uint32_t loop_count, uint8_t **out_data,
    size_t *out_size);

/* Release pixels returned by decode/decode_frame and reset the value to zero.
 * NULL is accepted; calling again on the reset value is safe. */
void qwimage_pixels_release(QwImagePixels *image);

/* Release a buffer returned by encode.  NULL is accepted. */
void qwimage_pixels_buffer_release(void *buffer);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_PIXELS_H */
