#ifndef QUIREWISE_IMAGE_SCAN_H
#define QUIREWISE_IMAGE_SCAN_H

/*
 * Quirewise::Image - optional scan session API (M8-ALG2/ALG3 phase 2).
 *
 * Installed only when QUIREWISE_IMAGE_ENABLE_SCAN=ON and
 * QUIREWISE_IMAGE_SCAN_BACKEND=Vision.  The session owns immutable source
 * snapshots, previews (never published), atomic apply, undo/reset, old
 * snapshot access, budgets, cancellation and diagnostics.  Detection results
 * are data only; low-confidence/absent detections never modify the original
 * and never delete pages.  v1 supports GRAY8 snapshots only; other formats
 * are rejected with QW_STATUS_ERR_UNSUPPORTED (no implicit colour
 * conversion).  All functions are additive; the legacy private Gray8 facade
 * is not public and is not used by this API.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/image/pixels.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QWIMAGE_SCAN_ABI_VERSION 1u
#define QWIMAGE_SCAN_MAX_DIMENSION ((uint32_t)32768u)
#define QWIMAGE_SCAN_MAX_PIXELS ((size_t)20000000u)
#define QWIMAGE_SCAN_DEFAULT_MAX_BYTES ((size_t)160000000u)

typedef struct QwImageScanSession QwImageScanSession;

typedef enum QwImageScanOperation {
    QWIMAGE_SCAN_OP_NORMALIZE_ILLUMINATION = 1,
    QWIMAGE_SCAN_OP_DESKEW = 2,
    QWIMAGE_SCAN_OP_CROP = 3,
    QWIMAGE_SCAN_OP_CORRECT_PERSPECTIVE = 4,
    QWIMAGE_SCAN_OP_DEWARP = 5,
    QWIMAGE_SCAN_OP_SPLIT = 6
} QwImageScanOperation;

typedef enum QwImageScanDetectionState {
    QWIMAGE_SCAN_DETECTION_NONE = 0,
    QWIMAGE_SCAN_DETECTION_LOW_CONFIDENCE = 1,
    QWIMAGE_SCAN_DETECTION_FOUND = 2
} QwImageScanDetectionState;

typedef enum QwImageScanInkPolarity {
    QWIMAGE_SCAN_INK_AUTO = 0,
    QWIMAGE_SCAN_INK_DARK = 1,
    QWIMAGE_SCAN_INK_LIGHT = 2
} QwImageScanInkPolarity;

typedef enum QwImageScanPagePolarity {
    QWIMAGE_SCAN_PAGE_AUTO = 0,
    QWIMAGE_SCAN_PAGE_LIGHT = 1,
    QWIMAGE_SCAN_PAGE_DARK = 2
} QwImageScanPagePolarity;

typedef enum QwImageScanStage {
    QWIMAGE_SCAN_STAGE_NONE = 0,
    QWIMAGE_SCAN_STAGE_CREATE,
    QWIMAGE_SCAN_STAGE_DECODE,
    QWIMAGE_SCAN_STAGE_DETECT,
    QWIMAGE_SCAN_STAGE_PREVIEW,
    QWIMAGE_SCAN_STAGE_APPLY,
    QWIMAGE_SCAN_STAGE_UNDO,
    QWIMAGE_SCAN_STAGE_RESET,
    QWIMAGE_SCAN_STAGE_SNAPSHOT
} QwImageScanStage;

typedef enum QwImageScanErrorSource {
    QWIMAGE_SCAN_SOURCE_NONE = 0,
    QWIMAGE_SCAN_SOURCE_IMAGE = 1,
    QWIMAGE_SCAN_SOURCE_VISION = 2,
    QWIMAGE_SCAN_SOURCE_IMGPROC = 3,
    QWIMAGE_SCAN_SOURCE_TYPES = 4
} QwImageScanErrorSource;

/* struct_size must be 0 or sizeof(QwImageScanOptions).  Zero budget fields
 * select the defaults shown.  max_bytes budgets the encoded original, retained
 * snapshot pixels, operation output/preview buffers and lower-call workspace;
 * fixed session/snapshot metadata is not charged.  Apply operations may evict
 * the oldest inactive snapshots that are neither original, current nor on the
 * current undo chain to satisfy both max_bytes and max_snapshots.  Admission
 * evicts only when the whole request fits (a failed admission leaves history
 * unchanged); once it succeeds, evicted inactive snapshots are not restored if
 * a later allocation, pixel or cancellation failure aborts the apply.
 * Previews are read-only and never evict.  cancel/context in this struct apply
 * only to create_from_pixels/create_from_encoded (decode); later operations
 * take their own per-call cancel options.  allocator callbacks/user are used
 * for session allocations and lower calls and must stay valid until release;
 * alloc/free_fn must both be NULL (C heap) or both set.  max_snapshots includes
 * original/current; 2..16. */
typedef struct QwImageScanOptions {
    size_t struct_size;
    size_t max_pixels;          /* 0 -> QWIMAGE_SCAN_MAX_PIXELS */
    size_t max_bytes;           /* 0 -> QWIMAGE_SCAN_DEFAULT_MAX_BYTES */
    size_t max_workspace_bytes; /* 0 -> lower 16 MiB default */
    uint32_t max_snapshots;     /* 0 -> 8; 2..16; includes original/current */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
    void *(*alloc)(void *user, size_t bytes);
    void (*free_fn)(void *user, void *ptr);
    void *allocator_user;
} QwImageScanOptions;

/* On failure the function fills the documented fields and returns a negative
 * QwStatus.  On success status is OK, source NONE, and detection_state is 0
 * unless the operation reports one.  detail is a static/library-owned string
 * and is never freed. */
typedef struct QwImageScanDiagnostic {
    size_t struct_size;
    QwStatus status;
    QwImageScanStage stage;
    QwImageScanErrorSource source;
    int32_t lower_status;
    uint32_t lower_code;
    uint32_t lower_operation;
    uint64_t required_bytes;
    uint64_t limit_bytes;
    uint32_t detection_state;
    int cancelled;
    const char *detail;
} QwImageScanDiagnostic;

/* Per-call options for snapshot/undo/reset reads.  The callbacks/context are
 * borrowed only for that call; no callback occurs after it returns. */
typedef struct QwImageScanCallOptions {
    size_t struct_size;
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
} QwImageScanCallOptions;

void qwimage_scan_call_options_init(QwImageScanCallOptions *options);

typedef struct QwImageScanDetectOptions {
    size_t struct_size;
    /* 0 = detect on the full source snapshot.  When nonzero (64..32768),
     * operations that support reduced analysis may use a uniformly
     * downscaled view and MUST map results back to source coordinates.
     * Returned results are always in source space. */
    uint32_t max_analysis_dimension;
    QwImagePixelsCancelFn cancel; /* per-call cancel; borrowed */
    void *cancel_context;
} QwImageScanDetectOptions;

typedef enum QwImageScanGeometryMode {
    /* A1 display coordinates: pixel (i,j) centre (i+0.5,j+0.5), continuous
     * image extent [0,W]x[0,H].  Default for new callers. */
    QWIMAGE_SCAN_GEOMETRY_A1_DISPLAY = 0,
    /* Explicit legacy-index scan geometry for old-vector comparison. */
    QWIMAGE_SCAN_GEOMETRY_LEGACY_INDEX = 1
} QwImageScanGeometryMode;

typedef struct QwImageScanApplyOptions {
    size_t struct_size;
    /* 0 (default): apply/preview only state==FOUND. 1 additionally permits a
     * valid LOW_CONFIDENCE candidate; NONE is never applicable. */
    int confirm_weak_detection;
    uint8_t fill_value; /* default 255; geometry operations only */
    QwImageScanGeometryMode geometry_mode; /* default A1_DISPLAY */
    QwImagePixelsCancelFn cancel; /* per-call cancel; borrowed */
    void *cancel_context;
} QwImageScanApplyOptions;

typedef struct QwImageScanSkewParams {
    size_t struct_size;
    QwImageScanInkPolarity polarity; /* default AUTO */
    uint32_t max_dimension;          /* default 1200 */
    double coarse_range_degrees;     /* default 5.0 */
    double coarse_step_degrees;      /* default 0.25 */
    double fine_range_degrees;       /* default 0.25 */
    double fine_step_degrees;        /* default 0.05 */
    double min_confidence;           /* default 0.35 */
} QwImageScanSkewParams;

typedef struct QwImageScanPerspectiveParams {
    size_t struct_size;
    QwImageScanPagePolarity polarity; /* default AUTO */
    double min_confidence;            /* default 0.35 */
    double min_area_fraction;         /* default 0.15 */
    double max_line_rms_fraction;     /* default 0.03 */
    uint32_t min_side_points;         /* default 8 */
} QwImageScanPerspectiveParams;

typedef struct QwImageScanCropParams {
    size_t struct_size;
    QwImageScanInkPolarity polarity; /* default DARK */
    uint32_t padding;                /* default 0 */
    uint32_t min_width;              /* default 16 */
    uint32_t min_height;             /* default 16 */
    double min_width_fraction;       /* default 0.05 */
    double min_height_fraction;      /* default 0.05 */
} QwImageScanCropParams;

typedef struct QwImageScanSplitParams {
    size_t struct_size;
    double search_fraction; /* default 0.125 */
    double min_contrast;    /* default 0.08 */
    double min_confidence;  /* default 0.20 */
} QwImageScanSplitParams;

typedef struct QwImageScanDewarpParams {
    size_t struct_size;
    uint32_t band_width;         /* default 48 */
    uint32_t max_profile_height; /* default 1400 */
    double min_correlation;      /* default 0.18 */
    double min_mean_quality;     /* default 0.30 */
    double min_valid_fraction;   /* default 0.60 */
} QwImageScanDewarpParams;

typedef struct QwImageScanIlluminationParams {
    size_t struct_size;
    uint32_t tile_size;       /* default 64 */
    uint32_t tile_percentile; /* default 90 */
    uint32_t target_floor;    /* default 128 */
    uint32_t background_floor;/* default 80 */
    uint32_t smooth_radius;   /* default 1 */
} QwImageScanIlluminationParams;

typedef struct QwImageScanSkew {
    size_t struct_size;
    QwImageScanDetectionState state;
    uint64_t snapshot_id;
    double baseline_angle_degrees;
    double correction_angle_degrees; /* finite; apply requires |angle|<=360 */
    double confidence;
    uint64_t ink_pixels;
} QwImageScanSkew;

typedef struct QwImageScanPerspective {
    size_t struct_size;
    QwImageScanDetectionState state;
    uint64_t snapshot_id;
    double corners[4][2]; /* TL,TR,BR,BL, source continuous coordinates */
    /* A1 canonical rect (0,0),(w,0),(w,h),(0,h) -> corners, continuous coords.
     * Used only for A1_DISPLAY apply.  LEGACY_INDEX apply recomputes the old
     * index-corner H via Vision's public homography helper; this field is not
     * used as a legacy H. */
    double homography[9];
    uint32_t rect_width;
    uint32_t rect_height;
    double confidence;
    double line_rms;
    double area_fraction;
} QwImageScanPerspective;

typedef struct QwImageScanCrop {
    size_t struct_size;
    QwImageScanDetectionState state;
    uint64_t snapshot_id;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    double confidence;
} QwImageScanCrop;

typedef struct QwImageScanSplit {
    size_t struct_size;
    QwImageScanDetectionState state;
    uint64_t snapshot_id;
    /* Continuous boundary in [0,width]; apply boundary =
     * clamp(floor(split_x + 0.5), 1, width-1), width >= 2. */
    double split_x;
    double confidence;
    double contrast;
} QwImageScanSplit;

typedef struct QwImageScanDewarp {
    size_t struct_size;
    QwImageScanDetectionState state;
    uint64_t snapshot_id;
    const double *column_shift; /* borrowed caller buffer; column_count == width */
    uint32_t column_count;
    uint32_t band_count;
    uint32_t band_width;
    uint32_t profile_height;
    double mean_quality;
    double min_shift;
    double max_shift;
} QwImageScanDewarp;

uint32_t qwimage_scan_abi_version(void);
void qwimage_scan_options_init(QwImageScanOptions *options);
void qwimage_scan_diagnostic_init(QwImageScanDiagnostic *diag);
void qwimage_scan_detect_options_init(QwImageScanDetectOptions *options);
void qwimage_scan_apply_options_init(QwImageScanApplyOptions *options);
void qwimage_scan_skew_params_init(QwImageScanSkewParams *params);
void qwimage_scan_perspective_params_init(QwImageScanPerspectiveParams *params);
void qwimage_scan_crop_params_init(QwImageScanCropParams *params);
void qwimage_scan_split_params_init(QwImageScanSplitParams *params);
void qwimage_scan_dewarp_params_init(QwImageScanDewarpParams *params);
void qwimage_scan_illumination_params_init(QwImageScanIlluminationParams *params);

QwStatus qwimage_scan_session_create_from_pixels(
    const QwImagePixels *source, const QwImageScanOptions *options,
    QwImageScanSession **out_session, QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_session_create_from_encoded(
    const void *data, size_t size, const QwImageScanOptions *options,
    QwImageScanSession **out_session, QwImageScanDiagnostic *diag);
void qwimage_scan_session_release(QwImageScanSession *session);
uint64_t qwimage_scan_session_current_id(const QwImageScanSession *session);
uint32_t qwimage_scan_session_snapshot_count(const QwImageScanSession *session);
int qwimage_scan_session_can_undo(const QwImageScanSession *session);
QwStatus qwimage_scan_session_undo(QwImageScanSession *session,
                                   const QwImageScanCallOptions *options,
                                   QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_session_reset(QwImageScanSession *session,
                                    const QwImageScanCallOptions *options,
                                    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_session_snapshot_copy(
    const QwImageScanSession *session, uint64_t snapshot_id,
    QwImagePixels *out_pixels, const QwImageScanCallOptions *options,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_session_original_encoded_copy(
    const QwImageScanSession *session, void **out_data, size_t *out_size,
    const QwImageScanCallOptions *options,
    QwImageScanDiagnostic *diag);

QwStatus qwimage_scan_detect_skew(
    const QwImageScanSession *session, const QwImageScanSkewParams *params,
    const QwImageScanDetectOptions *options, QwImageScanSkew *result,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_detect_perspective(
    const QwImageScanSession *session, const QwImageScanPerspectiveParams *params,
    const QwImageScanDetectOptions *options, QwImageScanPerspective *result,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_detect_crop(
    const QwImageScanSession *session, const QwImageScanCropParams *params,
    const QwImageScanDetectOptions *options, QwImageScanCrop *result,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_detect_split(
    const QwImageScanSession *session, const QwImageScanSplitParams *params,
    const QwImageScanDetectOptions *options, QwImageScanSplit *result,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_detect_dewarp(
    const QwImageScanSession *session, const QwImageScanDewarpParams *params,
    const QwImageScanDetectOptions *options, double *column_shift,
    size_t column_capacity, QwImageScanDewarp *result,
    QwImageScanDiagnostic *diag);

QwStatus qwimage_scan_preview_illumination(
    const QwImageScanSession *session, const QwImageScanIlluminationParams *params,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_preview_skew(
    const QwImageScanSession *session, const QwImageScanSkew *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_preview_crop(
    const QwImageScanSession *session, const QwImageScanCrop *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_preview_perspective(
    const QwImageScanSession *session, const QwImageScanPerspective *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_preview_dewarp(
    const QwImageScanSession *session, const QwImageScanDewarp *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_preview_split(
    const QwImageScanSession *session, const QwImageScanSplit *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_left_preview, QwImagePixels *out_right_preview,
    QwImageScanDiagnostic *diag);

QwStatus qwimage_scan_apply_illumination(
    QwImageScanSession *session, const QwImageScanIlluminationParams *params,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_apply_skew(
    QwImageScanSession *session, const QwImageScanSkew *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_apply_crop(
    QwImageScanSession *session, const QwImageScanCrop *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_apply_perspective(
    QwImageScanSession *session, const QwImageScanPerspective *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_apply_dewarp(
    QwImageScanSession *session, const QwImageScanDewarp *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_apply_split(
    QwImageScanSession *session, const QwImageScanSplit *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_left_snapshot_id,
    uint64_t *out_right_snapshot_id, QwImageScanDiagnostic *diag);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_SCAN_H */
