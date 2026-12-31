#ifndef QUIREWISE_IMAGE_EDIT_H
#define QUIREWISE_IMAGE_EDIT_H

/*
 * Quirewise::Image project/edit ownership (ALG3 Phase B, slices B0/B1a).
 *
 * Image owns the immutable project state: canvas geometry, RGBA resources,
 * placements in paint order, shared-resource references, snapshots and the
 * undo history.  An edit builds a complete next state, including any rotated
 * resource pixels (through Quirewise::ImgProc), and atomically publishes it;
 * a failed edit leaves the current state, snapshots and history untouched.
 * Lookups and snapshots never alias mutable data: a snapshot keeps its state
 * alive after later edits, undo or release of the edit handle.
 *
 * This surface covers create-from-RGBA, immutable snapshots with instance
 * iteration and borrowed rasters, duplicate (shared resource), per-instance
 * grayscale, clockwise quarter-turn rotation of the whole project through
 * ImgProc, crop, legacy rational scale, undo and a parts builder for
 * IR/project loaders.  SDK `qwi_project` APIs are not switched to this
 * module yet (B1b); arbitrary-angle transforms follow in a later slice.
 *
 * Identifiers are at most QWIMAGE_EDIT_ID_MAX-1 bytes, NUL-terminated.  The
 * initial canvas id is "canvas", the initial resource "source" and the first
 * instance "first"; duplicating "first" tries "second", other duplicates try
 * "<id>-copy", and collisions append "-2", "-3", ... (the SDK-contract ids).
 * A grayscale resource tries "<instance>-gray" and the same collision rule.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/core/core.h"
#include "quirewise/image/pixels.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QWIMAGE_EDIT_ID_MAX 256u
#define QWIMAGE_EDIT_DEFAULT_MAX_DIMENSION 8192u
#define QWIMAGE_EDIT_HARD_MAX_DIMENSION 32768u
#define QWIMAGE_EDIT_DEFAULT_MAX_PIXELS UINT64_C(16777216)
#define QWIMAGE_EDIT_HARD_MAX_PIXELS UINT64_C(20000000)
#define QWIMAGE_EDIT_DEFAULT_MAX_INSTANCES 64u
#define QWIMAGE_EDIT_HARD_MAX_INSTANCES 4096u
#define QWIMAGE_EDIT_DEFAULT_MAX_UNDO_DEPTH 32u
#define QWIMAGE_EDIT_HARD_MAX_UNDO_DEPTH 256u

typedef struct QwImageEditOptions {
    size_t struct_size;          /* 0 or sizeof(this struct) */
    uint32_t max_dimension;      /* 0 = 8192; hard maximum 32768 */
    uint32_t max_instances;      /* 0 = 64; hard maximum 4096 */
    uint64_t max_pixels;         /* 0 = 16777216; hard maximum 20000000 */
    uint64_t max_undo_depth;     /* 0 = 32; hard maximum 256 */
    uint32_t reserved0;          /* must be 0 */
    uint32_t reserved1;          /* must be 0 */
} QwImageEditOptions;

void qwimage_edit_options_init(QwImageEditOptions *options);

typedef struct QwImageEdit QwImageEdit;
typedef struct QwImageEditSnapshot QwImageEditSnapshot;

typedef struct QwImageEditCanvasInfo {
    char canvas_id[QWIMAGE_EDIT_ID_MAX];
    uint32_t width;
    uint32_t height;
    uint32_t instance_count;
    uint32_t source_format;       /* provenance: source kind */
    uint32_t exif_orientation;    /* raw EXIF orientation 0..8 */
    uint32_t metadata_discarded;  /* nonzero when metadata was dropped */
} QwImageEditCanvasInfo;

typedef struct QwImageEditInstanceInfo {
    char id[QWIMAGE_EDIT_ID_MAX];       /* instance id, e.g. "first" */
    char resource[QWIMAGE_EDIT_ID_MAX]; /* bound resource id, e.g. "source" */
    int64_t x;                          /* canvas pixel x of the top-left */
    int64_t y;                          /* canvas pixel y of the top-left */
    int64_t order;                      /* unique ascending paint order */
    uint32_t width;                     /* resource pixel width */
    uint32_t height;                    /* resource pixel height */
    uint32_t resource_refs;             /* placements sharing this resource */
} QwImageEditInstanceInfo;

typedef struct QwImageEditHistoryInfo {
    uint32_t undo_depth;    /* available undo steps */
    uint32_t undo_capacity; /* allocated undo slots */
    uint32_t undo_limit;    /* resolved max undo depth */
} QwImageEditHistoryInfo;

/* Parts for building an initial state for IR/project loaders.  Resource
 * pixel blocks are callers' tight RGBA32 (width*height*4 bytes) and are
 * copied; the builder never retains caller pointers. */
typedef struct QwImageEditResourcePart {
    const char *id;
    const uint8_t *rgba;
    uint32_t width;
    uint32_t height;
} QwImageEditResourcePart;

typedef struct QwImageEditPlacementPart {
    const char *id;
    uint32_t resource_index; /* index into resources[] */
    int64_t x;
    int64_t y;
    int64_t order;
} QwImageEditPlacementPart;

typedef struct QwImageEditParts {
    const char *canvas_id;
    uint32_t width;
    uint32_t height;
    uint32_t source_format;
    uint32_t exif_orientation;
    uint32_t metadata_discarded;
    const QwImageEditResourcePart *resources;
    uint32_t resource_count;
    const QwImageEditPlacementPart *placements;
    uint32_t placement_count;
} QwImageEditParts;

/*
 * Creates a single-instance project from a caller-owned RGBA32 raster
 * (stride >= width*4, size >= stride*height; row padding is ignored and the
 * active pixels are copied).  When `out` is non-NULL, *out is set to NULL on
 * failure and to the new handle on success.  Statuses:
 * INVALID_ARGUMENT (null/alias/zero dimensions/bad raster/options/reserved),
 * UNSUPPORTED (format other than QWIMAGE_PIXEL_RGBA32), RESOURCE_LIMIT
 * (dimension/pixel/overflow limits or out of memory accounting), and
 * OUT_OF_MEMORY.  `options` may be NULL for defaults.
 */
QwStatus qwimage_edit_create_rgba(const QwImagePixels *rgba,
                                  const QwImageEditOptions *options,
                                  QwImageEdit **out);
/*
 * Same as qwimage_edit_create_rgba(), but records the caller's source
 * provenance (source_format/exif_orientation/metadata_discarded) on the
 * initial state.  Used by the SDK for from-RGBA/PNG/JPEG opens; provenance
 * travels unchanged through edits/undo/snapshots and is exposed by
 * qwimage_edit_snapshot_info().  Statuses are those of
 * qwimage_edit_create_rgba().
 */
QwStatus qwimage_edit_create_rgba_source(const QwImagePixels *rgba,
                                         const QwImageEditOptions *options,
                                         uint32_t source_format,
                                         uint32_t exif_orientation,
                                         uint32_t metadata_discarded,
                                         QwImageEdit **out);
/*
 * Builds an initial state from parts (for IR/project loaders).  Validates
 * canvas id/dimensions/limits, unique non-empty ids across canvas, resources
 * and placements, resource dimensions/pixel limits, placement resource
 * indices, unique paint orders and placements fully inside the canvas
 * (non-negative x/y, x+width <= canvas width, y+height <= canvas height).
 * Placements are stored in ascending paint order.  Resources are copied and
 * unused resources are dropped from the built state.  All-or-nothing: on
 * failure *out is set to NULL (out must be non-NULL) and nothing is retained.
 * Statuses: INVALID_ARGUMENT (null/alias/bad parts/duplicate id/order/bounds),
 * RESOURCE_LIMIT (counts/dimensions/pixels/limits), OUT_OF_MEMORY.
 */
QwStatus qwimage_edit_create_parts(const QwImageEditParts *parts,
                                   const QwImageEditOptions *options,
                                   QwImageEdit **out);
void qwimage_edit_release(QwImageEdit *edit);

/*
 * Takes an immutable snapshot of the current state.  The snapshot remains
 * valid after later edits, undo or qwimage_edit_release(edit) until released.
 * Null edit or out -> INVALID_ARGUMENT; when out is non-NULL it is set to
 * NULL on failure and to the new snapshot on success.
 */
QwStatus qwimage_edit_snapshot(const QwImageEdit *edit,
                               QwImageEditSnapshot **out);
void qwimage_edit_snapshot_release(QwImageEditSnapshot *snapshot);

/* Canvas info; null snapshot or out -> INVALID_ARGUMENT. */
QwStatus qwimage_edit_snapshot_info(const QwImageEditSnapshot *snapshot,
                                    QwImageEditCanvasInfo *out);
/*
 * Number of placements in paint order.  Null snapshot or out ->
 * INVALID_ARGUMENT.
 */
QwStatus qwimage_edit_snapshot_instance_count(
    const QwImageEditSnapshot *snapshot, uint32_t *out_count);
/*
 * Copies one placement ("index" in ascending paint order).  Null
 * snapshot/out or index >= instance count -> INVALID_ARGUMENT.  The output
 * includes the bound resource id, resource pixel dimensions and the number
 * of placements sharing that resource inside this snapshot.
 */
QwStatus qwimage_edit_snapshot_instance(const QwImageEditSnapshot *snapshot,
                                        uint32_t index,
                                        QwImageEditInstanceInfo *out);
/*
 * Borrows the placement's RGBA32 resource raster (tight stride
 * width*4, format QWIMAGE_PIXEL_RGBA32).  The pixels are read-only and stay
 * valid until the snapshot is released; they must not be modified or freed
 * by the caller.  Null snapshot/out or index >= instance count ->
 * INVALID_ARGUMENT.
 */
QwStatus qwimage_edit_snapshot_instance_raster(
    const QwImageEditSnapshot *snapshot, uint32_t index, QwImagePixels *out);

/*
 * Duplicates the placement `instance_id` at non-negative canvas position
 * (x, y), sharing the same resource (no pixel copy), appending it at the end
 * of paint order and possibly growing the canvas.  The new instance id follows
 * the contract described above.  `out_instance` may be NULL.
 * Statuses: INVALID_ARGUMENT (null edit/id/out misuse, negative position,
 * unknown instance), RESOURCE_LIMIT (max instances/dimension/pixels/order or
 * coordinate overflow), OUT_OF_MEMORY.  Failure changes nothing.
 */
QwStatus qwimage_edit_duplicate(QwImageEdit *edit, const char *instance_id,
                                int64_t x, int64_t y,
                                QwImageEditInstanceInfo *out_instance);

/*
 * Replaces the selected placement's resource with a new grayscale resource
 * (Y = (77*R + 150*G + 29*B + 128) >> 8; alpha copied unchanged), rebinding
 * only that placement.  Other placements keep their sharing.  The derived
 * resource id follows the contract above.  Null edit/id or unknown instance
 * -> INVALID_ARGUMENT; OUT_OF_MEMORY on allocation failure.  Failure changes
 * nothing.
 */
QwStatus qwimage_edit_apply_grayscale(QwImageEdit *edit,
                                      const char *instance_id);

/*
 * Rotates the whole project clockwise by 1 (90), 2 (180) or 3 (270) quarter
 * turns.  Every unique resource is rotated once through
 * qwimage_pixels_rotate_quarter (ImgProc); placements sharing a resource keep
 * sharing one rotated resource.  Canvas dimensions swap for odd turns;
 * placement positions are transformed by the exact quarter-turn formulas.
 * Statuses: INVALID_ARGUMENT (null edit or quarter_turns not 1/2/3),
 * RESOURCE_LIMIT (resulting canvas exceeds limits), OUT_OF_MEMORY, or a
 * mapped pixel-transform failure (CANCELLED/UNSUPPORTED/INTERNAL).  Failure
 * changes nothing.
 */
QwStatus qwimage_edit_rotate(QwImageEdit *edit, uint32_t quarter_turns);

typedef enum QwImageEditRotateSampling {
    QWIMAGE_EDIT_ROTATE_NEAREST = 1,
    QWIMAGE_EDIT_ROTATE_BILINEAR = 2,
    QWIMAGE_EDIT_ROTATE_AREA = 3
} QwImageEditRotateSampling;

typedef struct QwImageEditRotateAngleOptions {
    size_t struct_size;          /* 0 or sizeof(this struct) */
    uint32_t sampling;           /* 0 = BILINEAR; else QwImageEditRotateSampling */
    uint32_t flags;              /* must be 0 */
    QwImagePixelsCancelFn cancel;
    void *cancel_context;
    uint64_t max_output_bytes;   /* total new resource bytes; 0 = no extra cap */
    uint64_t max_workspace_bytes;/* passed to the ImgProc transforms; 0 default */
    uint64_t reserved64[2];      /* must be 0 */
} QwImageEditRotateAngleOptions;

void qwimage_edit_rotate_angle_options_init(
    QwImageEditRotateAngleOptions *options);

/*
 * Rotates the whole project clockwise by an arbitrary finite angle in
 * degrees.  The angle is normalized modulo 360 (positive clockwise, top-down
 * coordinates; negative values normalize upward).  Exact multiples of 90
 * degrees (within 1e-9 of a multiple) route to the lossless quarter-turn path
 * above: turns 1/2/3 are byte-exact and keep its ids/sharing/placement rules;
 * a normalized angle of 0 degrees is a documented no-op returning OK without
 * adding a history revision.
 *
 * Other angles resample through Quirewise::ImgProc qwimg_rotate (U8 RGBA32
 * straight alpha, transparent outside fill).  The new canvas uses the
 * symmetric bounding box
 *   outW = max(W, ceil(W*|cos|+H*|sin|)),
 *   outH = max(H, ceil(H*|sin|+W*|cos|));
 * each distinct resource is rotated once to its own symmetric bound and
 * placements sharing it stay shared with the same resource id.  Placement
 * centres are rotated about the canvas centre and the new top-left is
 * llround(new_centre - new_dimensions/2).  Sampling default BILINEAR; NEAREST
 * and AREA (coverage subsampling for the rotated matrix) are supported.
 * `max_output_bytes` bounds the total new resource pixel bytes; cancellation
 * is polled through ImgProc and returns CANCELLED.
 * For exact 90-degree/0 routes the sampling, cancel and output/workspace
 * budgets are not consulted (option structure/flags/sampling are still
 * validated); those options apply only to non-multiple resampling.
 * Statuses: INVALID_ARGUMENT (null edit/bad options/non-finite angle/bad
 * sampling or flags), RESOURCE_LIMIT (canvas/resource dimensions, pixels or
 * output bytes), CANCELLED, OUT_OF_MEMORY, UNSUPPORTED, INTERNAL.  Every
 * failure leaves the current state, snapshots and history unchanged; success
 * commits one undoable state.
 */
QwStatus qwimage_edit_rotate_angle(
    QwImageEdit *edit, double angle_degrees,
    const QwImageEditRotateAngleOptions *options);

/*
 * Crops the project to (x, y, width, height).  Negative origin, zero size or
 * a rectangle outside the canvas is rejected (never clamped); wholly outside
 * placements are dropped; fully contained resources keep the exact shared
 * object; partial crops create derived resources keyed by source resource
 * and (left, top, width, height), deriving "<resource-id>-crop-<l>-<t>-<w>-<h>"
 * with the usual unique suffix; paint order is preserved.  One atomic commit.
 * Statuses: INVALID_ARGUMENT (null edit/bad rectangle), RESOURCE_LIMIT
 * (geometry limits), OUT_OF_MEMORY, INTERNAL (id suffix invariant).
 */
QwStatus qwimage_edit_crop(QwImageEdit *edit, int64_t x, int64_t y,
                           uint32_t width, uint32_t height);

/*
 * Scales the project by numerator/denominator with the legacy SDK rational
 * mapping: new dimension max(1, (value*num + den/2)/den); each output sample
 * maps to source ((2*d+1)*den)/(2*num) clamped to source_length-1; placement
 * origin (x*num + den/2)/den, then clamped so the scaled resource fits the
 * scaled canvas; a source resource shared by placements is scaled once and
 * stays shared.  Statuses: INVALID_ARGUMENT (null edit/zero ratio),
 * RESOURCE_LIMIT (new canvas above limits), OUT_OF_MEMORY, INTERNAL.
 */
QwStatus qwimage_edit_scale(QwImageEdit *edit, uint32_t numerator,
                            uint32_t denominator);

/*
 * Pops the most recent committed state.  Returns QW_STATUS_ERR_EMPTY when the
 * history is empty; null edit -> INVALID_ARGUMENT.  On success the popped
 * state becomes current and existing snapshots keep their own state.
 */
QwStatus qwimage_edit_undo(QwImageEdit *edit);

/* Undo history counters; null edit -> INVALID_ARGUMENT, out may be NULL. */
QwStatus qwimage_edit_history_info(const QwImageEdit *edit,
                                   QwImageEditHistoryInfo *out);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_EDIT_H */
