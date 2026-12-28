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
 *     PNG (colour types 4/6 and tRNS on grey/RGB/palette), WebP and GIF
 *     alpha-bearing inputs decode to RGBA32 straight alpha and are never
 *     composited here.  A GIF frame is RGBA32 when any composed pixel is
 *     non-opaque and RGB24 when the whole frame is opaque.  TIFF
 *     ExtraSamples=2 (unassociated/straight alpha) decodes to straight RGBA32
 *     with alpha copied verbatim; ExtraSamples=1 (associated) alpha is still
 *     flattened over white to GRAY8/RGB24 (reported by qwimage_pixels_info
 *     with alpha_preserved == 0).  A source with any associated-alpha page
 *     reports alpha_preserved == 0 source-wide.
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
 *     offsets, transparent-index pixels and disposal are applied while
 *     walking frames.  The canvas is straight RGBA8 internally: the initial
 *     canvas carries the logical-screen background colour under alpha 0,
 *     transparent indices leave it untouched, a painted index sets alpha 255,
 *     disposal 2 restores the frame rectangle using the frame palette's
 *     transparency entry (alpha 0), and method 3 restores the previous
 *     canvas.  The returned frame is RGBA32 if any pixel is non-opaque, else
 *     RGB24;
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

/* ---------------------------------------------------------------------------
 * M6 browse additions (ABI v1, additive; no existing declaration changed).
 *
 * Nothing below changes the behaviour of the calls above.  The functions are
 * read-only: they inspect encoded input, resample decoded pixels or apply an
 * orientation transform.  No colour management (ICC, gamma) is performed.
 * ------------------------------------------------------------------------- */

/* Content classification returned by qwimage_pixels_info().
 *   UNKNOWN            no registered Image format was recognised
 *   SUPPORTED          recognised and described by this info interface
 *   KNOWN_UNSUPPORTED  recognised as a registered Image format, but it has no
 *                      browse-info path (dims/metadata fields are zero)
 *   CORRUPT            a recognised browse format whose header/structure is
 *                      malformed or truncated (including empty input)
 * qwimage_pixels_info() returns OK whenever classification completed; the
 * detect value carries the outcome.  Negative statuses are reserved for bad
 * arguments, allocation failure and a reader I/O failure. */
typedef enum QwImagePixelsDetect {
    QWIMAGE_DETECT_UNKNOWN = 0,
    QWIMAGE_DETECT_SUPPORTED = 1,
    QWIMAGE_DETECT_KNOWN_UNSUPPORTED = 2,
    QWIMAGE_DETECT_CORRUPT = 3
} QwImagePixelsDetect;

/* Alpha semantics of the stored image.  ASSOCIATED means premultiplied.
 * alpha_preserved in QwImagePixelsInfo is the separate promise that the
 * default decode returns those alpha values unchanged. */
typedef enum QwImagePixelsAlpha {
    QWIMAGE_ALPHA_NONE = 0,
    QWIMAGE_ALPHA_STRAIGHT = 1,
    QWIMAGE_ALPHA_ASSOCIATED = 2,
    QWIMAGE_ALPHA_UNKNOWN = 3
} QwImagePixelsAlpha;

typedef enum QwImagePixelsSequence {
    QWIMAGE_SEQUENCE_SINGLE = 0,
    QWIMAGE_SEQUENCE_ANIMATION = 1,
    QWIMAGE_SEQUENCE_PAGES = 2,
    QWIMAGE_SEQUENCE_LAYERS = 3
} QwImagePixelsSequence;

typedef enum QwImagePixelsDefaultRole {
    QWIMAGE_DEFAULT_ONLY = 0,
    QWIMAGE_DEFAULT_ANIMATION_FRAME = 1, /* default decode is animation frame 0 */
    QWIMAGE_DEFAULT_COVER = 2,          /* default image is outside the animation */
    QWIMAGE_DEFAULT_COMPOSITE = 3,
    QWIMAGE_DEFAULT_PAGE = 4,
    QWIMAGE_DEFAULT_LAYER = 5
} QwImagePixelsDefaultRole;

#define QWIMAGE_PIXELS_OP_DECODE          (1u << 0)
#define QWIMAGE_PIXELS_OP_FRAME           (1u << 1) /* decode_frame(index) exists */
#define QWIMAGE_PIXELS_OP_TIMING          (1u << 2) /* animation_timing exists */
#define QWIMAGE_PIXELS_OP_REDUCED_SCALE   (1u << 3) /* JPEG whole-frame 1/2,1/4,1/8 */
#define QWIMAGE_PIXELS_OP_EMBEDDED_THUMB  (1u << 4) /* embedded thmb item present */
#define QWIMAGE_PIXELS_OP_REGION_NATIVE   (1u << 5) /* never set in this ABI */
#define QWIMAGE_PIXELS_OP_ORIENTATION     (1u << 6) /* non-default orientation present */

/* Parse-only description of one encoded input.  Zero/empty fields mean
 * "not known for this input", never a guess.  Fill with {0}; the library
 * sets struct_size.
 *
 * frame_count is the number of images addressable by qwimage_pixels_decode_frame
 * (0..frame_count-1).  For an APNG whose default image is a cover outside the
 * animation, frame_count and animation_frame_count both count only the
 * animation frames and has_cover is 1; the cover is returned by
 * qwimage_pixels_decode() (the default-image verb), not by a frame index.
 * page_count counts TIFF/DICOM/DCX pages; layer_count counts PSD/PSB layers.
 * animation_frame_count is 0 for non-animation inputs.
 *
 * width/height are stored dimensions (pre-orientation); display_width/height
 * are the dimensions after the stored orientation.  orientation is the raw
 * tag 0..8 (0 absent); orientation_applied is 1 when the decoder already
 * returns upright pixels (TIFF/HEIF) and 0 when the caller must apply the raw
 * EXIF orientation (JPEG; use qwimage_pixels_apply_orientation).
 *
 * bit_depth is the stored sample precision; channels is the stored component
 * count (for indexed inputs: 1).  out_format is the QwImagePixelFormat the
 * default decode returns (0 when unknown).  alpha_preserved is 1 when the
 * default decode returns the source alpha unchanged; 0 means it flattens or
 * drops it (a caller that needs straight alpha must refuse or flag this). */
typedef struct QwImagePixelsInfo {
    size_t struct_size;              /* sizeof(QwImagePixelsInfo) */
    int32_t detect;                  /* QwImagePixelsDetect */
    char format[16];                 /* registry id (png, jpg, gif, ...) or "" */
    uint32_t width, height;          /* stored dims */
    uint32_t display_width, display_height;
    uint32_t orientation;            /* raw EXIF/TIFF tag 0..8 (0 absent) */
    uint32_t loop_count;
    uint32_t operations;             /* QWIMAGE_PIXELS_OP_* actually available */
    uint64_t frame_count;
    uint64_t animation_frame_count;
    uint64_t page_count;
    uint64_t layer_count;
    uint8_t orientation_applied;
    uint8_t bit_depth;
    uint8_t channels;
    uint8_t out_format;              /* QwImagePixelFormat, 0 = unknown */
    uint8_t alpha;                   /* QwImagePixelsAlpha */
    uint8_t alpha_preserved;
    uint8_t sequence_kind;           /* QwImagePixelsSequence */
    uint8_t default_role;            /* QwImagePixelsDefaultRole */
    uint8_t has_cover;
    uint8_t has_loop;
    uint8_t reserved0[2];
    uint64_t reserved[4];            /* zero */
} QwImagePixelsInfo;

/* Positional (locatable) input reader for qwimage_pixels_info_from() and
 * qwimage_pixels_reader_read_all().
 *
 * Caller fills: struct_size = sizeof(QwImagePixelsReader), context, the exact
 * total size in bytes and read_at.  The reader must not return bytes outside
 * [offset, offset+len); it sets *got to the number supplied.  The library
 * never requests offset+len > size.
 *
 * Short-read rules: a short result inside the declared range (offset+got <
 * size) is an I/O failure (QW_STATUS_ERR_IO); a short result caused by the
 * declared EOF (offset+got == size, data missing because the stream is
 * truncated) is corruption.  A host I/O error is returned as
 * QW_STATUS_ERR_IO.  bytes_requested and bytes_read are reset and
 * accumulated by each _from/read_all call. */
typedef struct QwImagePixelsReader {
    size_t struct_size;
    void *context;
    uint64_t size;                   /* exact declared total byte count */
    QwStatus (*read_at)(void *context, uint64_t offset, uint8_t *dst,
                        size_t len, size_t *got);
    uint64_t bytes_requested;        /* set by the library */
    uint64_t bytes_read;             /* set by the library */
} QwImagePixelsReader;

/* Per-call cost counters for the M6 browse helpers.  peak_scratch_bytes is
 * UINT64_MAX and QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN is set: codec scratch
 * allocations are not observable without a caller-supplied allocator (not
 * part of this ABI).  input_bytes_requested/read are exact only when
 * QWIMAGE_PIXELS_STATS_INPUT_EXACT is set (reader input); for a caller-owned
 * buffer they are reported as the buffer size without that flag. */
typedef struct QwImagePixelsStats {
    size_t struct_size;
    uint32_t flags;
    uint32_t reserved;
    uint64_t input_bytes_total;
    uint64_t input_bytes_requested;
    uint64_t input_bytes_read;
    uint64_t output_pixels;
    uint64_t output_bytes;
    uint64_t decoded_pixels;
    uint64_t decoded_bytes;
    uint64_t composed_frames;
    uint64_t decode_calls;
    uint64_t peak_scratch_bytes;
    uint64_t reserved2[4];
} QwImagePixelsStats;

#define QWIMAGE_PIXELS_STATS_INPUT_EXACT     (1u << 0)
#define QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN (1u << 1)
#define QWIMAGE_PIXELS_STATS_NATIVE_STREAM   (1u << 2) /* windowed reader decode */
#define QWIMAGE_PIXELS_STATS_SCRATCH_EXACT   (1u << 3) /* accounted work bytes */

/* Parse-only classification + description.  out_info must not be NULL.
 * qwimage_pixels_info(data, size, out) accepts any byte buffer (data may be
 * NULL only when size is 0; that is empty/corrupt input).
 *
 * qwimage_pixels_info_from(reader, out) reads through reader->read_at (never
 * past reader->size), updates reader->bytes_requested/bytes_read, and applies
 * the short-read rules above.  OOM -> QW_STATUS_ERR_OUT_OF_MEMORY; reader I/O
 * failure -> QW_STATUS_ERR_IO (info zeroed).  Short input at EOF -> OK with
 * detect == QWIMAGE_DETECT_CORRUPT. */
QwStatus qwimage_pixels_info(const void *data, size_t size,
                             QwImagePixelsInfo *out_info);
QwStatus qwimage_pixels_info_from(QwImagePixelsReader *reader,
                                  QwImagePixelsInfo *out_info);

/* Materialise the complete reader range into a malloc-owned buffer (release
 * with qwimage_pixels_buffer_release) using the same short-read and counter
 * rules.  *out_data is set to NULL on failure. */
QwStatus qwimage_pixels_reader_read_all(QwImagePixelsReader *reader,
                                        uint8_t **out_data, size_t *out_size);

/* --- Resampling and orientation (M6-2 enablers, pure pixel operations) --- */

typedef enum QwImagePixelsSampleMode {
    QWIMAGE_SAMPLE_NEAREST = 1,
    QWIMAGE_SAMPLE_BILINEAR = 2,
    QWIMAGE_SAMPLE_AREA = 3
} QwImagePixelsSampleMode;

typedef enum QwImagePixelsSampleEdge {
    QWIMAGE_EDGE_CLAMP = 1,
    QWIMAGE_EDGE_TRANSPARENT = 2
} QwImagePixelsSampleEdge;

typedef struct QwImagePixelsResampleOptions {
    size_t struct_size;       /* 0 or sizeof(QwImagePixelsResampleOptions) */
    int32_t mode;             /* QwImagePixelsSampleMode; 0 -> NEAREST */
    int32_t edge;             /* QwImagePixelsSampleEdge; 0 -> CLAMP */
    size_t max_pixels;        /* 0 -> QWIMAGE_PIXELS_MAX_DECODED_PIXELS */
    size_t max_bytes;         /* 0 -> 4 * effective max_pixels */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImagePixelsResampleOptions;

void qwimage_pixels_resample_options_init(QwImagePixelsResampleOptions *options);

/* Resample the whole of src to width x height in format.  The destination
 * pixel centre (dx+0.5, dy+0.5) maps to (dx+0.5)*src.width/width,
 * (dy+0.5)*src.height/height.  NEAREST uses the exact integer mapping
 *   src_x = min(src.width-1, floor((2*dx+1)*src.width / (2*width)))
 * (same for y) and never filters; BILINEAR/AREA use the Quirewise Pixel
 * sampler with the same affine (filters accumulate in premultiplied space
 * and return straight alpha).  An alpha-bearing source requires an
 * alpha-bearing destination (RGBA32); partial alpha to GRAY8/RGB24 returns
 * QW_STATUS_ERR_UNSUPPORTED.  max_pixels/max_bytes bound the destination
 * allocation only.  cancel is polled before and per destination row; a
 * cancelled call frees and zeroes its output.  On failure *out is zeroed;
 * on success the output is tightly packed. */
QwStatus qwimage_pixels_resample(const QwImagePixels *src, uint32_t width,
                                 uint32_t height, QwImagePixelFormat format,
                                 const QwImagePixelsResampleOptions *options,
                                 QwImagePixels *out);

/* Apply EXIF Orientation `exif_orientation` in place, matching Pillow
 * ImageOps.exif_transpose: 1 identity; 2 flip left-right; 3 rotate 180;
 * 4 flip top-bottom; 5 transpose (swap x/y); 6 rotate 90 degrees clockwise;
 * 7 transverse; 8 rotate 90 degrees counter-clockwise.  5..8 swap width and
 * height.  RGB and GRAY values and straight RGBA bytes (including RGB under
 * A=0) move verbatim: no premultiplication, filtering or colour change.
 * 0 is treated as absent (no-op); values > 8 are invalid.  Output rows are
 * tight.  On failure the input is unchanged. */
QwStatus qwimage_pixels_apply_orientation(QwImagePixels *image,
                                         uint32_t exif_orientation);

/* --- Thumbnail (M6-1) ---------------------------------------------------- */

typedef enum QwImagePixelsThumbnailSource {
    QWIMAGE_THUMBNAIL_FULL_DECODE_SAMPLED = 1,
    QWIMAGE_THUMBNAIL_REDUCED_DECODE = 2,
    QWIMAGE_THUMBNAIL_EMBEDDED = 3
} QwImagePixelsThumbnailSource;

typedef enum QwImagePixelsThumbnailOrientation {
    QWIMAGE_THUMBNAIL_ORIENTATION_AUTO = 0, /* apply stored orientation */
    QWIMAGE_THUMBNAIL_ORIENTATION_RAW = 1   /* ignore orientation metadata */
} QwImagePixelsThumbnailOrientation;

/* frame_index QWIMAGE_PIXELS_DEFAULT_FRAME selects the default image verb
 * (for an APNG cover this is the cover); smaller values are the
 * qwimage_pixels_decode_frame index.  The result is always tightly packed,
 * top-down RGBA32 straight alpha (GRAY8/RGB24 sources are expanded with
 * A=255).  Colour policy: codec pixel samples only, no ICC/gamma. */
#define QWIMAGE_PIXELS_DEFAULT_FRAME ((uint32_t)0xffffffffu)

typedef struct QwImagePixelsThumbnailOptions {
    size_t struct_size;      /* sizeof(QwImagePixelsThumbnailOptions) */
    uint32_t box_width;      /* required, > 0 */
    uint32_t box_height;     /* required, > 0 */
    uint32_t frame_index;    /* 0 default; QWIMAGE_PIXELS_DEFAULT_FRAME */
    uint32_t orientation;    /* QwImagePixelsThumbnailOrientation */
    uint32_t sampling;       /* 0 -> NEAREST; QwImagePixelsSampleMode */
    size_t max_pixels;       /* output pixels; 0 -> decoded default */
    size_t max_bytes;        /* output bytes; 0 -> 4 * max_pixels */
    size_t max_decoded_bytes;/* full decoded raster budget; 0 -> default */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImagePixelsThumbnailOptions;

typedef struct QwImagePixelsThumbnailInfo {
    size_t struct_size;
    uint32_t source;              /* QwImagePixelsThumbnailSource */
    uint32_t width, height;       /* returned thumbnail dimensions */
    uint32_t source_width, source_height; /* dims the mapping was applied to */
    uint32_t orientation_applied; /* raw EXIF value applied; 0 = none */
    uint32_t colour_policy;       /* 0 = codec samples RGBA8, no ICC/gamma */
} QwImagePixelsThumbnailInfo;

/* Contain-within-box thumbnail on display-oriented dimensions, never
 * upscale: if the oriented source fits the box, the result is the source
 * size; otherwise f = min(box_w/src_w, box_h/src_h) and
 * dst = max(1, floor(dim*f + 0.5)) per axis.  NEAREST maps
 *   src_x = min(src_w-1, floor((2*dx+1)*src_w / (2*dst_w)))
 * on orientation-applied pixels.  AUTO applies the stored orientation first
 * (EXIF for JPEG; TIFF/HEIF are already upright).  The mandatory path is a
 * full decode followed by sampling (source == FULL_DECODE_SAMPLED); reduced
 * or embedded paths are only reported when actually used.  options == NULL is
 * invalid (a box is required); options->struct_size must be 0 or
 * sizeof(QwImagePixelsThumbnailOptions).  Out-of-range frame_index returns
 * QW_STATUS_ERR_INVALID_ARGUMENT.  On failure *out_image is zeroed. */
QwStatus qwimage_pixels_decode_thumbnail(
    const void *data, size_t size, const QwImagePixelsThumbnailOptions *options,
    QwImagePixels *out_image, QwImagePixelsThumbnailInfo *out_info);

/* Same, also filling *out_stats (may be NULL).  A buffer input counts the
 * whole buffer as total requested/read without QWIMAGE_PIXELS_STATS_INPUT_EXACT. */
QwStatus qwimage_pixels_decode_thumbnail_stats(
    const void *data, size_t size, const QwImagePixelsThumbnailOptions *options,
    QwImagePixels *out_image, QwImagePixelsThumbnailInfo *out_info,
    QwImagePixelsStats *out_stats);

/* --- Per-frame description without decoding pixels (M6-1) ---------------- */

typedef enum QwImagePixelsFrameKind {
    QWIMAGE_FRAME_DEFAULT = 1,
    QWIMAGE_FRAME_COVER = 2,
    QWIMAGE_FRAME_ANIMATION = 3,
    QWIMAGE_FRAME_PAGE = 4,
    QWIMAGE_FRAME_LAYER = 5,
    QWIMAGE_FRAME_COMPOSITE = 6
} QwImagePixelsFrameKind;

/* Width/height are the display dimensions of the composed frame/page (the
 * full canvas for APNG/GIF/animated WebP).  stored_width/stored_height are
 * the pre-orientation dimensions when orientation is not yet applied.
 * offset_x/offset_y and rect_width/rect_height describe the frame rectangle
 * inside the canvas where the container carries one (APNG fcTL, animated
 * WebP ANMF); they are 0 / equal to width,height when not applicable.
 * delay_ms/has_delay and loop_count/has_loop are animation facts; has_loop
 * with loop_count 0 means infinite.  frame_index equal to
 * QWIMAGE_PIXELS_DEFAULT_FRAME addresses the default image (the APNG cover);
 * otherwise the range is 0..frame_count-1 of the matching info struct. */
typedef struct QwImagePixelsFrameInfo {
    size_t struct_size;
    uint32_t kind;                 /* QwImagePixelsFrameKind */
    uint32_t width, height;
    uint32_t stored_width, stored_height;
    uint32_t offset_x, offset_y;
    uint32_t rect_width, rect_height;
    uint32_t delay_ms;
    uint32_t loop_count;
    uint8_t has_delay;
    uint8_t has_loop;
    uint8_t reserved0[2];
    uint32_t reserved[4];
} QwImagePixelsFrameInfo;

QwStatus qwimage_pixels_frame_info(const void *data, size_t size,
                                   size_t frame_index,
                                   QwImagePixelsFrameInfo *out_info);
QwStatus qwimage_pixels_frame_info_from(QwImagePixelsReader *reader,
                                        size_t frame_index,
                                        QwImagePixelsFrameInfo *out_info);

/* --- Region read (M6-2; decode-then-crop only) --------------------------- */

/* How a region request was produced.  FULL_DECODE_THEN_CROP is the only path
 * in this ABI: no format has a native region/row decoder.  NATIVE_REGION is
 * defined for forward compatibility and is never returned. */
typedef enum QwImagePixelsRegionPath {
    QWIMAGE_REGION_PATH_FULL_DECODE_THEN_CROP = 1,
    QWIMAGE_REGION_PATH_NATIVE_REGION = 2,
    QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN = 3 /* sequential source, ROI retained */
} QwImagePixelsRegionPath;

/* Coordinate space for the request rectangle.
 *   RAW  (default, 0): pixels as the frame decoder returns them (stored
 *        orientation for JPEG; TIFF/HEIF decoders already return upright
 *        pixels and report info.orientation_applied == 1).
 *   AUTO (1): apply the stored orientation before cropping, so x/y/width/
 *        height address display-oriented pixels (Pillow exif_transpose). */
typedef enum QwImagePixelsOrientationPolicy {
    QWIMAGE_ORIENTATION_POLICY_RAW = 0,
    QWIMAGE_ORIENTATION_POLICY_AUTO = 1
} QwImagePixelsOrientationPolicy;

/* Region request.  x/y/width/height is a nonempty pixel rectangle that must
 * fit completely inside the selected frame's dimensions in the chosen
 * orientation space; it is never clipped.  frame_index is 0..frame_count-1
 * (QWIMAGE_PIXELS_DEFAULT_FRAME selects the default/cover image).
 *
 * Limits (0 selects the library default / no extra cap):
 *   max_dimension       both stored frame dimensions must be <= this value
 *   max_pixels          full-frame width*height must be <= this value
 *   max_decoded_bytes   full-frame width*height*out_channels must be <= this
 *   max_output_bytes    rectangle width*height*4 (RGBA8 output) must be <= this
 * These are checked from header/frame info BEFORE any codec allocation or
 * decode call; exceeding one returns QW_STATUS_ERR_RESOURCE_LIMIT and
 * publishes nothing.  The next smaller request on the same input works.
 *
 * cancel is polled before work, by the codec where it supports it, and
 * between copy rows.  struct_size must be 0 or sizeof(this struct). */
typedef struct QwImagePixelsRegionRequest {
    size_t struct_size;
    uint32_t frame_index;          /* or QWIMAGE_PIXELS_DEFAULT_FRAME */
    uint32_t x, y, width, height;  /* pixels in the chosen orientation space */
    uint32_t orientation;          /* QwImagePixelsOrientationPolicy */
    uint32_t max_dimension;
    size_t max_pixels;
    size_t max_decoded_bytes;
    size_t max_output_bytes;
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImagePixelsRegionRequest;

typedef struct QwImagePixelsRegionInfo {
    size_t struct_size;
    uint32_t path;                 /* QwImagePixelsRegionPath */
    uint32_t frame_index;          /* request value; DEFAULT_FRAME for default/cover */
    uint32_t width, height;        /* == requested rectangle dimensions */
    uint32_t source_width, source_height; /* full frame dims cropped from */
    uint32_t orientation_applied;  /* raw tag applied under AUTO; RAW -> 0 */
    uint32_t colour_policy;        /* 0 = codec samples RGBA8, no ICC/gamma */
} QwImagePixelsRegionInfo;

void qwimage_pixels_region_request_init(QwImagePixelsRegionRequest *request);

/* Decode one frame in full, then copy the requested rectangle into a new
 * tightly packed, top-down, straight RGBA32 raster (GRAY8/RGB24 expanded with
 * A=255).  The full frame is always decoded: budget checks above reject an
 * over-limit full decode instead of allocating it.  On failure *out_image is
 * zeroed and *out_info is reset (struct_size set).  Invalid rectangle or
 * frame index returns QW_STATUS_ERR_INVALID_ARGUMENT (Image has no separate
 * OUT_OF_RANGE status); unknown/unsupported input returns UNSUPPORTED;
 * corrupt input returns FORMAT. */
QwStatus qwimage_pixels_decode_region(
    const void *data, size_t size, const QwImagePixelsRegionRequest *request,
    QwImagePixels *out_image, QwImagePixelsRegionInfo *out_info);

/* Same, also filling *out_stats (optional; may be NULL).  On success
 * decode_calls == 1, decoded_pixels/decoded_bytes are the full decoded
 * raster, output_pixels/output_bytes are the returned rectangle, and
 * peak_scratch_bytes is UINT64_MAX with SCRATCH_UNKNOWN.  On a pre-flight
 * budget refusal out_stats is zeroed except for struct_size/flags/input
 * totals and decode_calls == 0. */
QwStatus qwimage_pixels_decode_region_ex(
    const void *data, size_t size, const QwImagePixelsRegionRequest *request,
    QwImagePixels *out_image, QwImagePixelsRegionInfo *out_info,
    QwImagePixelsStats *out_stats);

/* Positional-reader input variant.  The reader is materialised through
 * read_at (never past size; same short-read rules and counters as
 * qwimage_pixels_info_from) and then handled exactly like _ex; the byte
 * counters come from the reader. */
QwStatus qwimage_pixels_decode_region_from(
    QwImagePixelsReader *reader, const QwImagePixelsRegionRequest *request,
    QwImagePixels *out_image, QwImagePixelsRegionInfo *out_info,
    QwImagePixelsStats *out_stats);

/* Positional streaming region API.  Unlike the legacy _from entry it never
 * materialises the whole input or a full decoded frame for a native path.
 * Success returns a tight straight RGBA8 image of out_width x out_height
 * (zero out dimensions select the source window dimensions).  Nearest
 * sampling maps output pixel (ox,oy) to source
 *   x + floor(((2*ox+1)*width)/(2*out_width)), likewise y.
 * The actual method (random/native region or sequential scan keeping only
 * the target window) and its cost are reported, never overstated.  Formats
 * or layouts without a streaming path return QW_STATUS_ERR_UNSUPPORTED with
 * out_info->fallback set; this function never silently full-decodes. */
typedef enum QwImagePixelsStreamFallback {
    QWIMAGE_STREAM_FALLBACK_NONE = 0,
    QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE = 1,
    QWIMAGE_STREAM_FALLBACK_INTERLACED = 2,
    QWIMAGE_STREAM_FALLBACK_FRAME_KIND = 3,
    QWIMAGE_STREAM_FALLBACK_ORIENTATION = 4,
    QWIMAGE_STREAM_FALLBACK_BUDGET_WORKING = 5,
    QWIMAGE_STREAM_FALLBACK_BUDGET_OUTPUT = 6,
    QWIMAGE_STREAM_FALLBACK_UNSUPPORTED = 7
} QwImagePixelsStreamFallback;

typedef struct QwImagePixelsStreamRequest {
    size_t struct_size;
    uint32_t frame_index;      /* QWIMAGE_PIXELS_DEFAULT_FRAME or an index */
    uint32_t x, y, width, height; /* source window, stored coordinates */
    uint32_t out_width;        /* 0 selects width */
    uint32_t out_height;       /* 0 selects height */
    uint32_t orientation;      /* RAW or AUTO */
    uint32_t sampling;         /* 0 or QWIMAGE_SAMPLE_NEAREST */
    uint32_t flags;            /* must be 0 in this revision */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
    uint64_t max_working_bytes; /* 0 = no cap; checked before allocation */
    uint64_t max_output_bytes;  /* 0 = no cap; checked before allocation */
    uint64_t reserved[2];
    uint32_t scale_num;         /* sampling 2: rational source scale numerator */
    uint32_t scale_den;         /* sampling 2: rational source scale denominator */
    int64_t scale_origin_x;     /* sampling 2: scaled-space origin of output 0 */
    int64_t scale_origin_y;
} QwImagePixelsStreamRequest;

typedef struct QwImagePixelsStreamInfo {
    size_t struct_size;
    uint32_t path;              /* QwImagePixelsRegionPath */
    uint32_t fallback;          /* QwImagePixelsStreamFallback */
    uint32_t source_width, source_height;
    uint32_t x, y, width, height; /* source window */
    uint32_t out_width, out_height;
    uint32_t orientation_applied;
    uint32_t colour_policy;
    uint64_t bytes_requested, bytes_read;
    uint64_t rows_scanned, source_pixels_scanned;
    uint64_t working_bytes, output_bytes;
    uint64_t index_bytes;        /* current resident index (informational) */
    uint64_t index_limit_bytes;  /* hard cap of the growable index */
    uint64_t session_bytes;      /* fixed per-session overhead */
    uint64_t resume_first_row;   /* first source row this call inflated */
    uint32_t resumed;            /* 1 when a stored checkpoint was reused */
    uint32_t checkpoints;        /* resident checkpoint count */
    uint64_t reserved64[2];
} QwImagePixelsStreamInfo;

void qwimage_pixels_stream_request_init(QwImagePixelsStreamRequest *request);

QwStatus qwimage_pixels_decode_stream_from(
    QwImagePixelsReader *reader, const QwImagePixelsStreamRequest *request,
    QwImagePixels *out_image, QwImagePixelsStreamInfo *out_info,
    QwImagePixelsStats *out_stats);

/* Non-allocating stream cost plan.
 *
 * qwimage_pixels_stream_plan_from() answers, without allocating codec
 * buffers or decoding pixels, whether a request can use the native streaming
 * path and what a caller must reserve before the first allocation.  It never
 * silently chooses a full decode: when the layout is not streamable it sets
 * supported = 0, fallback (QwImagePixelsStreamFallback), path and the
 * fallback cost estimates below; the caller decides whether an explicit
 * full-decode fallback fits its own budget.
 *
 * Cost fields (all in bytes, deterministic for a given source+request):
 *   working_bytes      per-call transient peak (row/block buffers, codec
 *                      scratch and fixed inflate state).  The same value is
 *                      returned cold or warm and for sampling 1 or 2.
 *   session_bytes      fixed overhead of a QwImagePixelsStreamSession
 *                      (read-ahead buffer etc.), independent of index growth.
 *   index_limit_bytes  hard cap of the session's growable index/checkpoints.
 *                      Sessions never grow the index above this.
 *   index_bytes        currently resident index bytes (informational; <=
 *                      index_limit_bytes).
 *   output_bytes       out_width * out_height * 4 (0 when unsupported).
 *   fallback_*         estimates for an explicit full-decode fallback:
 *                      input bytes, decoded native frame bytes, RGBA output
 *                      bytes and a peak sum.  Always filled when dimensions
 *                      are known, even on supported paths.
 *   cold_rows_scanned  worst-case source rows a cold streaming call scans.
 *   warm_rows_scanned  expected source rows when the session index is warm
 *                      (equal to cold when no checkpoint applies).
 *
 * A caller should reserve at least
 *   session_bytes + index_limit_bytes + working_bytes + output_bytes
 * for the streaming path.  `index_bytes` is for current-usage display only.
 * A session must be serialised by the caller (not thread-safe). */
typedef struct QwImagePixelsStreamPlan {
    size_t struct_size;
    uint32_t supported;         /* 1 = native streaming path available */
    uint32_t path;              /* QwImagePixelsRegionPath when supported */
    uint32_t fallback;          /* QwImagePixelsStreamFallback when !supported */
    uint32_t reserved;
    uint32_t source_width, source_height;
    uint32_t x, y, width, height;
    uint32_t out_width, out_height;
    uint32_t orientation_applied;
    uint32_t colour_policy;
    uint64_t working_bytes;
    uint64_t session_bytes;
    uint64_t index_limit_bytes;
    uint64_t index_bytes;
    uint64_t output_bytes;
    uint64_t cold_rows_scanned;
    uint64_t warm_rows_scanned;
    uint64_t fallback_input_bytes;
    uint64_t fallback_native_bytes;
    uint64_t fallback_output_bytes;
    uint64_t fallback_peak_bytes;
    uint64_t reserved64[4];
} QwImagePixelsStreamPlan;

void qwimage_pixels_stream_plan_init(QwImagePixelsStreamPlan *plan);

typedef struct QwImagePixelsStreamSession QwImagePixelsStreamSession;

/* Creates a session for a source.  For PNG the session owns the parsed
 * header/palette, read-ahead buffer and bounded checkpoint index; the source
 * reader (read_at, context, size) must stay valid and unchanged until the
 * session is released.  Creating a session succeeds for formats that have no
 * native streaming path (the plan reports the fallback); io/format errors
 * are returned.  cost-free metadata queries use the cached header. */
QwStatus qwimage_pixels_stream_session_create(
    QwImagePixelsReader *reader, QwImagePixelsStreamSession **out_session);
void qwimage_pixels_stream_session_release(QwImagePixelsStreamSession *session);
uint64_t qwimage_pixels_stream_session_bytes(
    const QwImagePixelsStreamSession *session);

/* Reads the plan for a request using the session's cached metadata; performs
 * no allocation and no source reads.  A NULL session is accepted for PNG and
 * BMP (a bounded stack-buffer probe is used); other formats need a session
 * to report dimensions. */
QwStatus qwimage_pixels_stream_plan_from(
    QwImagePixelsReader *reader, QwImagePixelsStreamSession *session,
    const QwImagePixelsStreamRequest *request,
    QwImagePixelsStreamPlan *out_plan);

/* Decodes a request through the session.  The session must be serialised by
 * the caller: no two threads may use the same session concurrently.  Like
 * qwimage_pixels_decode_stream_from, an unsupported layout returns
 * QW_STATUS_ERR_UNSUPPORTED with out_info->fallback set and never falls back
 * to a full decode. */
QwStatus qwimage_pixels_stream_session_decode(
    QwImagePixelsStreamSession *session,
    const QwImagePixelsStreamRequest *request, QwImagePixels *out_image,
    QwImagePixelsStreamInfo *out_info, QwImagePixelsStats *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_PIXELS_H */
