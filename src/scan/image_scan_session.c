/* Quirewise::Image optional scan session (Vision backend, phase 2).
 *
 * Image owns immutable snapshots, previews, atomic apply, undo/reset,
 * old-snapshot access, budgets, cancellation and diagnostics.  Detection is
 * delegated to Vision and pixel transforms to ImgProc; this file contains no
 * scan algorithm.  v1 accepts GRAY8 only. */

#include "quirewise/image/scan.h"

#include "quirewise/image/pixels.h"
#include "quirewise/imgproc/imgproc.h"
#include "quirewise/vision/vision.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>


#include "image_scan_internal.h"


/* ------------------------------------------------------------ utilities -- */

int qwimage_scan_priv_diag_ok(const QwImageScanDiagnostic *diag) {
    return diag == NULL || diag->struct_size == 0u ||
           diag->struct_size == sizeof(*diag);
}

void qwimage_scan_priv_diag_reset(QwImageScanDiagnostic *diag, QwImageScanStage stage) {
    if (diag == NULL) return;
    memset(diag, 0, sizeof(*diag));
    diag->struct_size = sizeof(*diag);
    diag->status = QW_STATUS_OK;
    diag->stage = stage;
    diag->source = QWIMAGE_SCAN_SOURCE_NONE;
}

QwStatus qwimage_scan_priv_fail(QwImageScanDiagnostic *diag, QwStatus status,
                          QwImageScanStage stage, QwImageScanErrorSource source,
                          int32_t lower_status, uint32_t lower_code,
                          uint32_t lower_op, uint64_t required, uint64_t limit,
                          uint32_t det_state, const char *detail) {
    if (diag != NULL) {
        diag->status = status;
        diag->stage = stage;
        diag->source = source;
        diag->lower_status = lower_status;
        diag->lower_code = lower_code;
        diag->lower_operation = lower_op;
        diag->required_bytes = required;
        diag->limit_bytes = limit;
        diag->detection_state = det_state;
        diag->cancelled = status == QW_STATUS_ERR_CANCELLED ? 1 : 0;
        diag->detail = detail;
    }
    return status;
}

QwStatus qwimage_scan_priv_success(QwImageScanDiagnostic *diag, QwImageScanStage stage) {
    if (diag != NULL) {
        diag->status = QW_STATUS_OK;
        diag->stage = stage;
        diag->source = QWIMAGE_SCAN_SOURCE_NONE;
        diag->lower_status = 0;
        diag->lower_code = 0;
        diag->lower_operation = 0;
        diag->required_bytes = 0;
        diag->limit_bytes = 0;
        diag->detection_state = 0;
        diag->cancelled = 0;
        diag->detail = "";
    }
    return QW_STATUS_OK;
}

static QwStatus scan_map_lower(int status) {
    switch (status) {
    case QWI_OK: return QW_STATUS_OK;
    case QWI_ERR_INVALID_ARGUMENT: return QW_STATUS_ERR_INVALID_ARGUMENT;
    case QWI_ERR_OUT_OF_MEMORY: return QW_STATUS_ERR_OUT_OF_MEMORY;
    case QWI_ERR_UNSUPPORTED: return QW_STATUS_ERR_UNSUPPORTED;
    case QWI_ERR_NONFINITE: return QW_STATUS_ERR_FORMAT;
    case QWI_ERR_RESOURCE_LIMIT: return QW_STATUS_ERR_RESOURCE_LIMIT;
    case QWI_ERR_CANCELLED: return QW_STATUS_ERR_CANCELLED;
    case QWI_ERR_INTERNAL: return QW_STATUS_ERR_INTERNAL;
    case QWI_ERR_WORKSPACE: return QW_STATUS_ERR_RESOURCE_LIMIT;
    case QWI_ERR_ALIAS: return QW_STATUS_ERR_INTERNAL;
    case QWI_ERR_OVERFLOW: return QW_STATUS_ERR_RESOURCE_LIMIT;
    default: return QW_STATUS_ERR_INTERNAL;
    }
}

static QwStatus scan_call_opts_resolve(const QwImageScanCallOptions *in,
                                       QwImageScanCallOptions *out,
                                       QwImageScanStage stage,
                                       QwImageScanDiagnostic *diag);
static int scan_call_cancelled(const QwImageScanCallOptions *opts);

static QwStatus scan_options_resolve(const QwImageScanOptions *in,
                                     QwImageScanOptions *out,
                                     QwImageScanStage stage,
                                     QwImageScanDiagnostic *diag) {
    QwImageScanOptions r;
    memset(&r, 0, sizeof(r));
    r.struct_size = sizeof(r);
    if (in != NULL) {
        if (in->struct_size != 0u && in->struct_size != sizeof(*in)) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0,
                             sizeof(*in), 0, "scan options struct_size is invalid");
        }
        if ((in->alloc != NULL) != (in->free_fn != NULL)) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "scan allocator needs both alloc and free_fn");
        }
        r.max_pixels = in->max_pixels;
        r.max_bytes = in->max_bytes;
        r.max_workspace_bytes = in->max_workspace_bytes;
        r.max_snapshots = in->max_snapshots;
        r.cancel = in->cancel;
        r.cancel_context = in->cancel_context;
        r.alloc = in->alloc;
        r.free_fn = in->free_fn;
        r.allocator_user = in->allocator_user;
    }
    if (r.max_pixels == 0u) r.max_pixels = QWIMAGE_SCAN_MAX_PIXELS;
    if (r.max_pixels > QWIMAGE_SCAN_MAX_PIXELS) r.max_pixels = QWIMAGE_SCAN_MAX_PIXELS;
    if (r.max_bytes == 0u) r.max_bytes = QWIMAGE_SCAN_DEFAULT_MAX_BYTES;
    if (r.max_workspace_bytes == 0u) r.max_workspace_bytes = 16u * 1024u * 1024u;
    if (r.max_snapshots == 0u) r.max_snapshots = 8u;
    if (r.max_snapshots < 2u || r.max_snapshots > 16u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "max_snapshots must be 2..16");
    }
    *out = r;
    return QW_STATUS_OK;
}

void *qwimage_scan_priv_alloc(const QwImageScanSession *s, size_t bytes) {
    if (bytes == 0u) return NULL;
    if (s->opts.alloc != NULL) return s->opts.alloc(s->opts.allocator_user, bytes);
    return malloc(bytes);
}

void qwimage_scan_priv_free(const QwImageScanSession *s, void *ptr) {
    if (ptr == NULL) return;
    if (s->opts.free_fn != NULL) s->opts.free_fn(s->opts.allocator_user, ptr);
    else free(ptr);
}

/* reserved_bytes are session-retained/transient bytes not counted by the
 * lower operation itself; lower max_bytes is the remaining session allowance
 * so source+destination+workspace cannot exceed the session total. */
void qwimage_scan_priv_lower_options(const QwImageScanSession *s, QwiOptions *io,
                               uint64_t reserved_bytes,
                               QwImagePixelsCancelFn cancel, void *cancel_ctx) {
    qwimg_options_init(io);
    io->max_pixels = s->opts.max_pixels;
    io->max_bytes = (uint64_t)s->opts.max_bytes > reserved_bytes
                        ? (size_t)((uint64_t)s->opts.max_bytes - reserved_bytes)
                        : (size_t)1u;
    io->max_workspace_bytes = s->opts.max_workspace_bytes;
    io->cancel = cancel;
    io->cancel_context = cancel_ctx;
    if (s->opts.alloc != NULL) {
        io->allocator.struct_size = sizeof(QwiAllocator);
        io->allocator.alloc = s->opts.alloc;
        io->allocator.free_fn = s->opts.free_fn;
        io->allocator.user = s->opts.allocator_user;
    }
}

QwStatus qwimage_scan_priv_view_snap(const ScanSnap *snap, QwiView *view) {
    if (qwimg_view_init(view, snap->pixels, snap->width, snap->height, 1u,
                      QWI_TYPE_U8, QWI_ALPHA_NONE, 0u) != QWI_OK)
        return QW_STATUS_ERR_INTERNAL;
    return QW_STATUS_OK;
}

QwStatus qwimage_scan_priv_view_buf(void *buf, uint32_t w, uint32_t h, QwiView *view) {
    if (qwimg_view_init(view, buf, w, h, 1u, QWI_TYPE_U8, QWI_ALPHA_NONE, 0u) != QWI_OK)
        return QW_STATUS_ERR_INTERNAL;
    return QW_STATUS_OK;
}

uint64_t qwimage_scan_priv_snap_bytes(const ScanSnap *s) {
    return s == NULL ? 0u : (uint64_t)s->width * (uint64_t)s->height;
}

uint64_t qwimage_scan_priv_retained_bytes(const QwImageScanSession *s) {
    uint64_t total = s->encoded_size;
    const ScanSnap *p;
    for (p = s->snaps; p != NULL; p = p->next) total += qwimage_scan_priv_snap_bytes(p);
    return total;
}

/* Strict budget check used by previews: previews never evict snapshots, so
 * the currently retained bytes plus the new working/output bytes must fit. */
QwStatus qwimage_scan_priv_check_new_bytes(const QwImageScanSession *s, uint64_t bytes,
                                     QwImageScanStage stage,
                                     QwImageScanDiagnostic *diag) {
    uint64_t total = qwimage_scan_priv_retained_bytes(s) + bytes;
    if (total > (uint64_t)s->opts.max_bytes) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, total,
                         (uint64_t)s->opts.max_bytes, 0,
                         "working/output bytes exceed session max_bytes");
    }
    return QW_STATUS_OK;
}

static ScanSnap *scan_find_snap(const QwImageScanSession *s, uint64_t id) {
    ScanSnap *p;
    for (p = s->snaps; p != NULL; p = p->next)
        if (p->id == id) return p;
    return NULL;
}

static int scan_snap_protected(const QwImageScanSession *s, const ScanSnap *snap) {
    const ScanSnap *p;
    if (snap == s->original || snap == s->current) return 1;
    for (p = s->current; p != NULL; p = p->parent)
        if (p == snap) return 1;
    return 0;
}

/* Compute and (if feasible) perform eviction of the oldest inactive
 * non-original snapshots so that `slots` new snapshots and `extra_bytes` fit.
 * Returns 1 on success, 0 if retention rules cannot accommodate them. */
int qwimage_scan_priv_make_room(QwImageScanSession *s, uint64_t extra_bytes,
                          uint32_t slots) {
    uint64_t retained = qwimage_scan_priv_retained_bytes(s);
    uint32_t count = s->snap_count;
    uint64_t freed = 0;
    uint64_t evict_ids[64];
    uint32_t evict_count = 0;
    uint64_t id;
    uint32_t i;
    if (slots > 64u) return 0;
    for (id = 1u; id < s->next_id; ++id) {
        ScanSnap *snap = scan_find_snap(s, id);
        if (snap == NULL || scan_snap_protected(s, snap)) continue;
        if (count + slots <= s->opts.max_snapshots &&
            retained + extra_bytes - freed <= s->opts.max_bytes)
            break;
        if (evict_count >= 64u) break;
        evict_ids[evict_count++] = id;
        freed += qwimage_scan_priv_snap_bytes(snap);
        --count;
    }
    if (count + slots > s->opts.max_snapshots ||
        retained + extra_bytes - freed > s->opts.max_bytes)
        return 0;
    for (i = 0; i < evict_count; ++i) {
        ScanSnap **link = &s->snaps;
        ScanSnap *victim = NULL;
        while (*link != NULL) {
            if ((*link)->id == evict_ids[i]) { victim = *link; *link = victim->next; break; }
            link = &(*link)->next;
        }
        if (victim != NULL) {
            ScanSnap *p;
            for (p = s->snaps; p != NULL; p = p->next)
                if (p->parent == victim) p->parent = NULL;
            --s->snap_count;
            qwimage_scan_priv_free(s, victim->pixels);
            qwimage_scan_priv_free(s, victim);
        }
    }
    return 1;
}

/* Apply-side admission.  Unlike previews, an apply may make room by evicting
 * the oldest inactive non-original branches (not the current undo chain).
 * qwimage_scan_priv_make_room computes the whole eviction set first and only mutates the
 * session when both the snapshot quota and byte budget can be met; a failed
 * admission therefore leaves the session unchanged.  Once admission succeeds,
 * evicted inactive snapshots are not restored if a later allocation, pixel
 * operation or cancellation aborts the apply. */
QwStatus qwimage_scan_priv_admit_apply_bytes(QwImageScanSession *s, uint64_t bytes,
                                       uint32_t slots, QwImageScanStage stage,
                                       QwImageScanDiagnostic *diag,
                                       const char *detail) {
    uint64_t required = qwimage_scan_priv_retained_bytes(s) + bytes;
    if (!qwimage_scan_priv_make_room(s, bytes, slots)) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, required,
                         s->opts.max_bytes, 0, detail);
    }
    return QW_STATUS_OK;
}

static void scan_snap_free(QwImageScanSession *s, ScanSnap *snap) {
    if (snap == NULL) return;
    qwimage_scan_priv_free(s, snap->pixels);
    qwimage_scan_priv_free(s, snap);
}

/* ------------------------------------------------------- session lifecycle */

uint32_t qwimage_scan_abi_version(void) { return QWIMAGE_SCAN_ABI_VERSION; }

void qwimage_scan_diagnostic_init(QwImageScanDiagnostic *diag) {
    if (diag != NULL) {
        memset(diag, 0, sizeof(*diag));
        diag->struct_size = sizeof(*diag);
    }
}

void qwimage_scan_options_init(QwImageScanOptions *options) {
    if (options != NULL) {
        memset(options, 0, sizeof(*options));
        options->struct_size = sizeof(*options);
        options->max_pixels = QWIMAGE_SCAN_MAX_PIXELS;
        options->max_bytes = QWIMAGE_SCAN_DEFAULT_MAX_BYTES;
        options->max_workspace_bytes = 16u * 1024u * 1024u;
        options->max_snapshots = 8u;
    }
}

void qwimage_scan_detect_options_init(QwImageScanDetectOptions *options) {
    if (options != NULL) {
        memset(options, 0, sizeof(*options));
        options->struct_size = sizeof(*options);
    }
}

void qwimage_scan_call_options_init(QwImageScanCallOptions *options) {
    if (options != NULL) {
        memset(options, 0, sizeof(*options));
        options->struct_size = sizeof(*options);
    }
}

void qwimage_scan_apply_options_init(QwImageScanApplyOptions *options) {
    if (options != NULL) {
        memset(options, 0, sizeof(*options));
        options->struct_size = sizeof(*options);
        options->confirm_weak_detection = 0;
        options->fill_value = 255u;
        options->geometry_mode = QWIMAGE_SCAN_GEOMETRY_A1_DISPLAY;
    }
}

QwStatus qwimage_scan_priv_validate_dimensions(const QwImageScanSession *s,
                                         uint32_t w, uint32_t h,
                                         QwImageScanStage stage,
                                         QwImageScanDiagnostic *diag) {
    uint64_t pixels = (uint64_t)w * (uint64_t)h;
    if (w == 0u || h == 0u || w > QWIMAGE_SCAN_MAX_DIMENSION ||
        h > QWIMAGE_SCAN_MAX_DIMENSION) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0,
                         QWIMAGE_SCAN_MAX_DIMENSION, 0, "invalid scan image dimensions");
    }
    if (pixels > (uint64_t)s->opts.max_pixels) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, pixels,
                         (uint64_t)s->opts.max_pixels, 0,
                         "scan image pixels exceed max_pixels");
    }
    return QW_STATUS_OK;
}

static QwStatus scan_make_snapshot(QwImageScanSession *s, uint32_t w, uint32_t h,
                                   const uint8_t *src, size_t stride,
                                   ScanSnap *parent, ScanSnap **out,
                                   QwImageScanStage stage,
                                   QwImageScanDiagnostic *diag) {
    QwStatus st;
    uint64_t bytes;
    ScanSnap *snap;
    uint8_t *pixels;
    uint32_t y;
    st = qwimage_scan_priv_validate_dimensions(s, w, h, stage, diag);
    if (st != QW_STATUS_OK) return st;
    bytes = (uint64_t)w * (uint64_t)h;
    if (qwimage_scan_priv_retained_bytes(s) + bytes > s->opts.max_bytes) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0,
                         qwimage_scan_priv_retained_bytes(s) + bytes, s->opts.max_bytes, 0,
                         "retained snapshots exceed max_bytes");
    }
    snap = (ScanSnap *)qwimage_scan_priv_alloc(s, sizeof(*snap));
    if (snap == NULL)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "scan snapshot allocation failed");
    pixels = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)bytes);
    if (pixels == NULL) {
        qwimage_scan_priv_free(s, snap);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "scan snapshot pixel allocation failed");
    }
    if (src != NULL) {
        for (y = 0; y < h; ++y)
            memcpy(pixels + (size_t)y * w, src + (size_t)y * stride, w);
    }
    snap->id = s->next_id++;
    snap->pixels = pixels;
    snap->width = w;
    snap->height = h;
    snap->parent = parent;
    snap->next = NULL;
    *out = snap;
    return QW_STATUS_OK;
}

QwStatus qwimage_scan_priv_add_snapshot(QwImageScanSession *s, uint8_t *pixels,
                                  uint32_t w, uint32_t h, ScanSnap *parent,
                                  int make_current, uint64_t *out_id,
                                  QwImageScanStage stage,
                                  QwImageScanDiagnostic *diag) {
    QwStatus st;
    ScanSnap *snap;
    uint64_t bytes;
    st = qwimage_scan_priv_validate_dimensions(s, w, h, stage, diag);
    if (st != QW_STATUS_OK) return st;
    bytes = (uint64_t)w * (uint64_t)h;
    snap = (ScanSnap *)qwimage_scan_priv_alloc(s, sizeof(*snap));
    if (snap == NULL)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "scan snapshot allocation failed");
    if (!qwimage_scan_priv_make_room(s, bytes, 1u)) {
        qwimage_scan_priv_free(s, snap);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0,
                         qwimage_scan_priv_retained_bytes(s) + bytes, s->opts.max_bytes, 0,
                         "scan snapshot budget/retention limit");
    }
    snap->id = s->next_id++;
    snap->pixels = pixels;
    snap->width = w;
    snap->height = h;
    snap->parent = parent;
    snap->next = s->snaps;
    s->snaps = snap;
    ++s->snap_count;
    if (make_current) s->current = snap;
    if (out_id != NULL) *out_id = snap->id;
    return QW_STATUS_OK;
}

static QwStatus scan_create_common(QwImageScanSession *s,
                                   const QwImageScanOptions *resolved,
                                   QwImageScanDiagnostic *diag) {
    QwStatus st;
    ScanSnap *snap = NULL;
    s->opts = *resolved;
    s->next_id = 1u;
    s->snap_count = 0u;
    s->snaps = NULL;
    s->current = NULL;
    s->original = NULL;
    s->encoded = NULL;
    s->encoded_size = 0u;
    (void)st;
    (void)snap;
    (void)diag;
    return QW_STATUS_OK;
}

QwStatus qwimage_scan_session_create_from_pixels(
    const QwImagePixels *source, const QwImageScanOptions *options,
    QwImageScanSession **out_session, QwImageScanDiagnostic *diag) {
    QwImageScanOptions opts;
    QwImageScanSession *s;
    QwStatus st;
    ScanSnap *snap = NULL;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_CREATE);
    if (out_session == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "out_session is NULL");
    }
    *out_session = NULL;
    st = scan_options_resolve(options, &opts, QWIMAGE_SCAN_STAGE_CREATE, diag);
    if (st != QW_STATUS_OK) return st;
    if (opts.cancel != NULL && opts.cancel(opts.cancel_context) != 0) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_CANCELLED, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, (int32_t)QW_STATUS_ERR_CANCELLED,
                         0, 0, 0, 0, 0, "scan create cancelled before copying");
    }
    if (source == NULL || source->pixels == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "source pixels are required");
    }
    if (source->format != QWIMAGE_PIXEL_GRAY8) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_UNSUPPORTED, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session v1 requires GRAY8 source");
    }
    if (source->stride < (size_t)source->width ||
        source->size != source->stride * (size_t)source->height) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "invalid source stride/size");
    }
    s = (QwImageScanSession *)malloc(sizeof(*s));
    if (s == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session allocation failed");
    }
    scan_create_common(s, &opts, diag);
    st = scan_make_snapshot(s, source->width, source->height, source->pixels,
                            source->stride, NULL, &snap, QWIMAGE_SCAN_STAGE_CREATE, diag);
    if (st != QW_STATUS_OK) {
        free(s);
        return st;
    }
    snap->id = 1u;
    s->next_id = 2u;
    s->snaps = snap;
    s->original = snap;
    s->current = snap;
    s->original->parent = NULL;
    s->snap_count = 1u;
    *out_session = s;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_CREATE);
}

QwStatus qwimage_scan_session_create_from_encoded(
    const void *data, size_t size, const QwImageScanOptions *options,
    QwImageScanSession **out_session, QwImageScanDiagnostic *diag) {
    QwImageScanOptions opts;
    QwImageScanSession *s = NULL;
    QwImagePixelsDecodeOptions dopt;
    QwImagePixels pixels;
    QwStatus st;
    ScanSnap *snap = NULL;
    uint8_t *encoded;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_CREATE);
    if (out_session == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "out_session is NULL");
    }
    *out_session = NULL;
    st = scan_options_resolve(options, &opts, QWIMAGE_SCAN_STAGE_CREATE, diag);
    if (st != QW_STATUS_OK) return st;
    if (data == NULL || size == 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "encoded scan source is required");
    }
    if ((uint64_t)size > (uint64_t)opts.max_bytes) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, (uint64_t)size,
                         (uint64_t)opts.max_bytes, 0,
                         "encoded source exceeds max_bytes");
    }
    memset(&pixels, 0, sizeof(pixels));
    qwimage_pixels_decode_options_init(&dopt);
    dopt.max_width = QWIMAGE_SCAN_MAX_DIMENSION;
    dopt.max_height = QWIMAGE_SCAN_MAX_DIMENSION;
    dopt.max_pixels = opts.max_pixels;
    dopt.max_decoded_bytes = opts.max_bytes;
    dopt.cancel = opts.cancel;
    dopt.cancel_context = opts.cancel_context;
    st = qwimage_pixels_decode_ex(data, size, &pixels, &dopt);
    if (st != QW_STATUS_OK) {
        return qwimage_scan_priv_fail(diag, st, QWIMAGE_SCAN_STAGE_DECODE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, (int32_t)st, 0, 0, 0, 0, 0,
                         "Image decode failed for scan source");
    }
    if (pixels.format != QWIMAGE_PIXEL_GRAY8) {
        qwimage_pixels_release(&pixels);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_UNSUPPORTED, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session v1 requires a decoded GRAY8 source");
    }
    {
        uint64_t decoded_bytes = (uint64_t)pixels.width * pixels.height;
        if ((uint64_t)size + decoded_bytes + decoded_bytes >
            (uint64_t)opts.max_bytes) {
            qwimage_pixels_release(&pixels);
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT,
                             QWIMAGE_SCAN_STAGE_CREATE, QWIMAGE_SCAN_SOURCE_IMAGE,
                             0, 0, 0, (uint64_t)size + decoded_bytes + decoded_bytes,
                             (uint64_t)opts.max_bytes, 0,
                             "encoded original plus decoded snapshot exceeds max_bytes");
        }
    }
    s = (QwImageScanSession *)malloc(sizeof(*s));
    if (s == NULL) {
        qwimage_pixels_release(&pixels);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session allocation failed");
    }
    scan_create_common(s, &opts, diag);
    encoded = (uint8_t *)qwimage_scan_priv_alloc(s, size);
    if (encoded == NULL) {
        free(s); qwimage_pixels_release(&pixels);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, QWIMAGE_SCAN_STAGE_CREATE,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, size, 0, 0,
                         "encoded original allocation failed");
    }
    memcpy(encoded, data, size);
    s->encoded = encoded;
    s->encoded_size = size;
    st = scan_make_snapshot(s, pixels.width, pixels.height, pixels.pixels,
                            pixels.stride, NULL, &snap, QWIMAGE_SCAN_STAGE_CREATE, diag);
    qwimage_pixels_release(&pixels);
    if (st != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, s->encoded);
        free(s);
        return st;
    }
    snap->id = 1u;
    s->next_id = 2u;
    s->snaps = snap;
    s->original = snap;
    s->current = snap;
    s->original->parent = NULL;
    s->snap_count = 1u;
    *out_session = s;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_CREATE);
}

void qwimage_scan_session_release(QwImageScanSession *session) {
    QwImageScanSession *s = session;
    ScanSnap *p;
    if (s == NULL) return;
    p = s->snaps;
    while (p != NULL) {
        ScanSnap *next = p->next;
        scan_snap_free(s, p);
        p = next;
    }
    qwimage_scan_priv_free(s, s->encoded);
    free(s);
}

uint64_t qwimage_scan_session_current_id(const QwImageScanSession *session) {
    return session != NULL && session->current != NULL ? session->current->id : 0u;
}
uint32_t qwimage_scan_session_snapshot_count(const QwImageScanSession *session) {
    return session != NULL ? session->snap_count : 0u;
}
int qwimage_scan_session_can_undo(const QwImageScanSession *session) {
    return session != NULL && session->current != NULL &&
           session->current->parent != NULL;
}

QwStatus qwimage_scan_session_undo(QwImageScanSession *session,
                                   const QwImageScanCallOptions *options,
                                   QwImageScanDiagnostic *diag) {
    QwImageScanCallOptions copts;
    QwStatus st;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_UNDO);
    st = scan_call_opts_resolve(options, &copts, QWIMAGE_SCAN_STAGE_UNDO, diag);
    if (st != QW_STATUS_OK) return st;
    if (scan_call_cancelled(&copts)) return qwimage_scan_priv_cancel_fail(diag, QWIMAGE_SCAN_STAGE_UNDO);
    if (session == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_UNDO,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session is NULL");
    }
    if (session->current == NULL || session->current->parent == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_UNDO,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "no previous scan snapshot to undo");
    }
    session->current = session->current->parent;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_UNDO);
}

QwStatus qwimage_scan_session_reset(QwImageScanSession *session,
                                    const QwImageScanCallOptions *options,
                                    QwImageScanDiagnostic *diag) {
    QwImageScanCallOptions copts;
    QwStatus st;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_RESET);
    st = scan_call_opts_resolve(options, &copts, QWIMAGE_SCAN_STAGE_RESET, diag);
    if (st != QW_STATUS_OK) return st;
    if (scan_call_cancelled(&copts)) return qwimage_scan_priv_cancel_fail(diag, QWIMAGE_SCAN_STAGE_RESET);
    if (session == NULL || session->original == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_RESET,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session is NULL");
    }
    session->current = session->original;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_RESET);
}

QwStatus qwimage_scan_session_snapshot_copy(
    const QwImageScanSession *session, uint64_t snapshot_id,
    QwImagePixels *out_pixels, const QwImageScanCallOptions *options,
    QwImageScanDiagnostic *diag) {
    ScanSnap *snap;
    uint8_t *copy;
    uint32_t y;
    QwImageScanCallOptions copts;
    QwStatus st;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
    st = scan_call_opts_resolve(options, &copts, QWIMAGE_SCAN_STAGE_SNAPSHOT, diag);
    if (st != QW_STATUS_OK) return st;
    if (scan_call_cancelled(&copts)) return qwimage_scan_priv_cancel_fail(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
    if (out_pixels == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "out_pixels is NULL");
    }
    memset(out_pixels, 0, sizeof(*out_pixels));
    if (session == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session is NULL");
    }
    snap = scan_find_snap(session, snapshot_id);
    if (snap == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan snapshot id is not retained");
    }
    copy = (uint8_t *)malloc((size_t)snap->width * snap->height);
    if (copy == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0,
                         (uint64_t)snap->width * snap->height, 0, 0,
                         "snapshot copy allocation failed");
    }
    for (y = 0; y < snap->height; ++y) {
        if (scan_call_cancelled(&copts)) {
            free(copy);
            memset(out_pixels, 0, sizeof(*out_pixels));
            return qwimage_scan_priv_cancel_fail(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
        }
        memcpy(copy + (size_t)y * snap->width, snap->pixels + (size_t)y * snap->width,
               snap->width);
    }
    out_pixels->pixels = copy;
    out_pixels->size = (size_t)snap->width * snap->height;
    out_pixels->stride = snap->width;
    out_pixels->width = snap->width;
    out_pixels->height = snap->height;
    out_pixels->format = QWIMAGE_PIXEL_GRAY8;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
}

QwStatus qwimage_scan_session_original_encoded_copy(
    const QwImageScanSession *session, void **out_data, size_t *out_size,
    const QwImageScanCallOptions *options,
    QwImageScanDiagnostic *diag) {
    uint8_t *copy;
    QwImageScanCallOptions copts;
    QwStatus st;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
    st = scan_call_opts_resolve(options, &copts, QWIMAGE_SCAN_STAGE_SNAPSHOT, diag);
    if (st != QW_STATUS_OK) return st;
    if (scan_call_cancelled(&copts)) return qwimage_scan_priv_cancel_fail(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
    if (out_data == NULL || out_size == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "out_data/out_size is NULL");
    }
    *out_data = NULL; *out_size = 0u;
    if (session == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session is NULL");
    }
    if (session->encoded == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_UNSUPPORTED, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "session was created from pixels; no encoded original");
    }
    copy = (uint8_t *)malloc(session->encoded_size);
    if (copy == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, QWIMAGE_SCAN_STAGE_SNAPSHOT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, session->encoded_size, 0, 0,
                         "encoded original copy allocation failed");
    }
    memcpy(copy, session->encoded, session->encoded_size);
    if (scan_call_cancelled(&copts)) {
        free(copy);
        return qwimage_scan_priv_cancel_fail(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
    }
    *out_data = copy; *out_size = session->encoded_size;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_SNAPSHOT);
}

/* ---------------------------------------------------------- param inits --- */

void qwimage_scan_skew_params_init(QwImageScanSkewParams *p) {
    if (p == NULL) return;
    memset(p, 0, sizeof(*p)); p->struct_size = sizeof(*p);
    p->polarity = QWIMAGE_SCAN_INK_AUTO; p->max_dimension = 1200u;
    p->coarse_range_degrees = 5.0; p->coarse_step_degrees = 0.25;
    p->fine_range_degrees = 0.25; p->fine_step_degrees = 0.05;
    p->min_confidence = 0.35;
}
void qwimage_scan_perspective_params_init(QwImageScanPerspectiveParams *p) {
    if (p == NULL) return;
    memset(p, 0, sizeof(*p)); p->struct_size = sizeof(*p);
    p->polarity = QWIMAGE_SCAN_PAGE_AUTO; p->min_confidence = 0.35;
    p->min_area_fraction = 0.15; p->max_line_rms_fraction = 0.03;
    p->min_side_points = 8u;
}
void qwimage_scan_crop_params_init(QwImageScanCropParams *p) {
    if (p == NULL) return;
    memset(p, 0, sizeof(*p)); p->struct_size = sizeof(*p);
    p->polarity = QWIMAGE_SCAN_INK_DARK; p->padding = 0u;
    p->min_width = 16u; p->min_height = 16u;
    p->min_width_fraction = 0.05; p->min_height_fraction = 0.05;
}
void qwimage_scan_split_params_init(QwImageScanSplitParams *p) {
    if (p == NULL) return;
    memset(p, 0, sizeof(*p)); p->struct_size = sizeof(*p);
    p->search_fraction = 0.125; p->min_contrast = 0.08; p->min_confidence = 0.20;
}
void qwimage_scan_dewarp_params_init(QwImageScanDewarpParams *p) {
    if (p == NULL) return;
    memset(p, 0, sizeof(*p)); p->struct_size = sizeof(*p);
    p->band_width = 48u; p->max_profile_height = 1400u;
    p->min_correlation = 0.18; p->min_mean_quality = 0.30;
    p->min_valid_fraction = 0.60;
}
void qwimage_scan_illumination_params_init(QwImageScanIlluminationParams *p) {
    if (p == NULL) return;
    memset(p, 0, sizeof(*p)); p->struct_size = sizeof(*p);
    p->tile_size = 64u; p->tile_percentile = 90u; p->target_floor = 128u;
    p->background_floor = 80u; p->smooth_radius = 1u;
}

int qwimage_scan_priv_struct_ok(size_t sz, size_t expected) {
    return sz == 0u || sz == expected;
}

QwvInkPolarity qwimage_scan_priv_map_ink(QwImageScanInkPolarity p) {
    switch (p) {
    case QWIMAGE_SCAN_INK_AUTO: return QWV_INK_POLARITY_AUTO;
    case QWIMAGE_SCAN_INK_DARK: return QWV_INK_POLARITY_DARK;
    case QWIMAGE_SCAN_INK_LIGHT: return QWV_INK_POLARITY_LIGHT;
    default: return QWV_INK_POLARITY_AUTO;
    }
}
QwvPagePolarity qwimage_scan_priv_map_page(QwImageScanPagePolarity p) {
    switch (p) {
    case QWIMAGE_SCAN_PAGE_AUTO: return QWV_PAGE_POLARITY_AUTO;
    case QWIMAGE_SCAN_PAGE_LIGHT: return QWV_PAGE_POLARITY_LIGHT;
    case QWIMAGE_SCAN_PAGE_DARK: return QWV_PAGE_POLARITY_DARK;
    default: return QWV_PAGE_POLARITY_AUTO;
    }
}

QwStatus qwimage_scan_priv_apply_opts_resolve(const QwImageScanApplyOptions *in,
                                        QwImageScanApplyOptions *out,
                                        QwImageScanStage stage,
                                        QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions p;
    qwimage_scan_apply_options_init(&p);
    if (in != NULL) {
        if (!qwimage_scan_priv_struct_ok(in->struct_size, sizeof(*in))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "scan apply options struct_size is invalid");
        }
        p.confirm_weak_detection = in->confirm_weak_detection != 0;
        p.fill_value = in->fill_value;
        p.geometry_mode = in->geometry_mode;
        p.cancel = in->cancel;
        p.cancel_context = in->cancel_context;
    }
    if (p.geometry_mode != QWIMAGE_SCAN_GEOMETRY_A1_DISPLAY &&
        p.geometry_mode != QWIMAGE_SCAN_GEOMETRY_LEGACY_INDEX) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan geometry mode is invalid");
    }
    *out = p;
    return QW_STATUS_OK;
}

QwStatus qwimage_scan_priv_detect_opts_resolve(const QwImageScanDetectOptions *in,
                                         QwImageScanDetectOptions *out,
                                         QwImageScanStage stage,
                                         QwImageScanDiagnostic *diag) {
    QwImageScanDetectOptions p;
    qwimage_scan_detect_options_init(&p);
    if (in != NULL) {
        if (!qwimage_scan_priv_struct_ok(in->struct_size, sizeof(*in))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "scan detect options struct_size is invalid");
        }
        p.max_analysis_dimension = in->max_analysis_dimension;
        p.cancel = in->cancel;
        p.cancel_context = in->cancel_context;
    }
    if (p.max_analysis_dimension != 0u &&
        (p.max_analysis_dimension < 64u ||
         p.max_analysis_dimension > QWIMAGE_SCAN_MAX_DIMENSION)) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0,
                         p.max_analysis_dimension, QWIMAGE_SCAN_MAX_DIMENSION, 0,
                         "max_analysis_dimension must be 0 or 64..32768");
    }
    *out = p;
    return QW_STATUS_OK;
}

static QwStatus scan_call_opts_resolve(const QwImageScanCallOptions *in,
                                       QwImageScanCallOptions *out,
                                       QwImageScanStage stage,
                                       QwImageScanDiagnostic *diag) {
    QwImageScanCallOptions p;
    qwimage_scan_call_options_init(&p);
    if (in != NULL) {
        if (!qwimage_scan_priv_struct_ok(in->struct_size, sizeof(*in))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "scan call options struct_size is invalid");
        }
        p.cancel = in->cancel;
        p.cancel_context = in->cancel_context;
    }
    *out = p;
    return QW_STATUS_OK;
}

static int scan_call_cancelled(const QwImageScanCallOptions *opts) {
    return opts != NULL && opts->cancel != NULL &&
           opts->cancel(opts->cancel_context) != 0;
}

QwStatus qwimage_scan_priv_cancel_fail(QwImageScanDiagnostic *diag,
                                 QwImageScanStage stage) {
    return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_CANCELLED, stage,
                     QWIMAGE_SCAN_SOURCE_IMAGE, (int32_t)QW_STATUS_ERR_CANCELLED,
                     0, 0, 0, 0, 0, "cancellation requested during scan operation");
}

int qwimage_scan_priv_apply_cancel_requested(const QwImageScanApplyOptions *opts) {
    return opts != NULL && opts->cancel != NULL &&
           opts->cancel(opts->cancel_context) != 0;
}

QwStatus qwimage_scan_priv_from_qwv(QwImageScanDiagnostic *diag, QwImageScanStage stage,
                              const QwvDiagnostic *vd, const char *detail) {
    int ls = vd != NULL ? (int)vd->status : (int)QWV_ERR_INTERNAL;
    return qwimage_scan_priv_fail(diag, scan_map_lower(ls), stage, QWIMAGE_SCAN_SOURCE_VISION,
                     ls, vd != NULL ? (uint32_t)vd->code : 0u,
                     vd != NULL ? (uint32_t)vd->operation : 0u,
                     vd != NULL ? (uint64_t)vd->required_bytes : 0u,
                     vd != NULL ? (uint64_t)vd->limit : 0u, 0u, detail);
}

QwStatus qwimage_scan_priv_from_qwi(QwImageScanDiagnostic *diag, QwImageScanStage stage,
                              const QwiDiagnostic *id, const char *detail) {
    int ls = id != NULL ? (int)id->status : (int)QWI_ERR_INTERNAL;
    return qwimage_scan_priv_fail(diag, scan_map_lower(ls), stage, QWIMAGE_SCAN_SOURCE_IMGPROC,
                     ls, id != NULL ? (uint32_t)id->code : 0u,
                     id != NULL ? (uint32_t)id->operation : 0u,
                     id != NULL ? (uint64_t)id->required_bytes : 0u,
                     id != NULL ? (uint64_t)id->limit : 0u, 0u, detail);
}

QwImageScanGeometryMode qwimage_scan_priv_geom_mode(const QwImageScanApplyOptions *opts) {
    return opts != NULL ? opts->geometry_mode : QWIMAGE_SCAN_GEOMETRY_A1_DISPLAY;
}
QwiScanCoordinateMode qwimage_scan_priv_map_coords(QwImageScanGeometryMode m) {
    return m == QWIMAGE_SCAN_GEOMETRY_LEGACY_INDEX
               ? QWI_SCAN_COORDS_PIXEL_INDEX
               : QWI_SCAN_COORDS_CONTINUOUS;
}
uint8_t qwimage_scan_priv_fill(const QwImageScanApplyOptions *opts) {
    return opts != NULL ? opts->fill_value : 255u;
}

/* ------------------------------------------------------------- helpers --- */
