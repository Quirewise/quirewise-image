/* Quirewise::Image optional scan session internals (Vision backend).
 *
 * Shared between image_scan_session.c (session/snapshot ownership and
 * budgets) and image_scan_ops.c (detect/apply/preview).  Private header:
 * not installed and not part of the public API. */
#ifndef QWIMAGE_SCAN_INTERNAL_H
#define QWIMAGE_SCAN_INTERNAL_H

#include "quirewise/image/scan.h"

#include "quirewise/image/pixels.h"
#include "quirewise/imgproc/imgproc.h"
#include "quirewise/vision/vision.h"

#include <stddef.h>
#include <stdint.h>

typedef struct ScanSnap {
    uint64_t id;
    uint8_t *pixels;
    uint32_t width;
    uint32_t height;
    struct ScanSnap *parent;
    struct ScanSnap *next;
} ScanSnap;

struct QwImageScanSession {
    QwImageScanOptions opts;
    ScanSnap *snaps;
    ScanSnap *current;
    ScanSnap *original;
    uint64_t next_id;
    uint32_t snap_count;
    uint8_t *encoded;
    size_t encoded_size;
};

/* Shared helpers (prefixed to keep internal linkage intent explicit). */
int qwimage_scan_priv_diag_ok(const QwImageScanDiagnostic *diag);
void qwimage_scan_priv_diag_reset(QwImageScanDiagnostic *diag, QwImageScanStage stage);
QwStatus qwimage_scan_priv_fail(QwImageScanDiagnostic *diag, QwStatus status,
                          QwImageScanStage stage, QwImageScanErrorSource source,
                          int32_t lower_status, uint32_t lower_code,
                          uint32_t lower_op, uint64_t required, uint64_t limit,
                          uint32_t det_state, const char *detail);
QwStatus qwimage_scan_priv_success(QwImageScanDiagnostic *diag, QwImageScanStage stage);
void *qwimage_scan_priv_alloc(const QwImageScanSession *s, size_t bytes);
void qwimage_scan_priv_free(const QwImageScanSession *s, void *ptr);
void qwimage_scan_priv_lower_options(const QwImageScanSession *s, QwiOptions *io,
                               uint64_t reserved_bytes,
                               QwImagePixelsCancelFn cancel, void *cancel_ctx);
QwStatus qwimage_scan_priv_view_snap(const ScanSnap *snap, QwiView *view);
QwStatus qwimage_scan_priv_view_buf(void *buf, uint32_t w, uint32_t h, QwiView *view);
uint64_t qwimage_scan_priv_snap_bytes(const ScanSnap *s);
uint64_t qwimage_scan_priv_retained_bytes(const QwImageScanSession *s);
QwStatus qwimage_scan_priv_check_new_bytes(const QwImageScanSession *s, uint64_t bytes,
                                     QwImageScanStage stage,
                                     QwImageScanDiagnostic *diag);
int qwimage_scan_priv_make_room(QwImageScanSession *s, uint64_t extra_bytes,
                          uint32_t slots);
QwStatus qwimage_scan_priv_admit_apply_bytes(QwImageScanSession *s, uint64_t bytes,
                                       uint32_t slots, QwImageScanStage stage,
                                       QwImageScanDiagnostic *diag,
                                       const char *detail);
QwStatus qwimage_scan_priv_validate_dimensions(const QwImageScanSession *s,
                                         uint32_t w, uint32_t h,
                                         QwImageScanStage stage,
                                         QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_priv_add_snapshot(QwImageScanSession *s, uint8_t *pixels,
                                  uint32_t w, uint32_t h, ScanSnap *parent,
                                  int make_current, uint64_t *out_id,
                                  QwImageScanStage stage,
                                  QwImageScanDiagnostic *diag);
int qwimage_scan_priv_struct_ok(size_t sz, size_t expected);
QwvInkPolarity qwimage_scan_priv_map_ink(QwImageScanInkPolarity p);
QwvPagePolarity qwimage_scan_priv_map_page(QwImageScanPagePolarity p);
QwStatus qwimage_scan_priv_apply_opts_resolve(const QwImageScanApplyOptions *in,
                                        QwImageScanApplyOptions *out,
                                        QwImageScanStage stage,
                                        QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_priv_detect_opts_resolve(const QwImageScanDetectOptions *in,
                                         QwImageScanDetectOptions *out,
                                         QwImageScanStage stage,
                                         QwImageScanDiagnostic *diag);
QwStatus qwimage_scan_priv_cancel_fail(QwImageScanDiagnostic *diag,
                                 QwImageScanStage stage);
int qwimage_scan_priv_apply_cancel_requested(const QwImageScanApplyOptions *opts);
QwStatus qwimage_scan_priv_from_qwv(QwImageScanDiagnostic *diag, QwImageScanStage stage,
                              const QwvDiagnostic *vd, const char *detail);
QwStatus qwimage_scan_priv_from_qwi(QwImageScanDiagnostic *diag, QwImageScanStage stage,
                              const QwiDiagnostic *id, const char *detail);
QwImageScanGeometryMode qwimage_scan_priv_geom_mode(const QwImageScanApplyOptions *opts);
QwiScanCoordinateMode qwimage_scan_priv_map_coords(QwImageScanGeometryMode m);
uint8_t qwimage_scan_priv_fill(const QwImageScanApplyOptions *opts);

#endif /* QWIMAGE_SCAN_INTERNAL_H */
