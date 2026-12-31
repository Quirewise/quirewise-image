/* Quirewise::Image optional scan session: detection, apply and preview.
 *
 * Image owns immutable snapshots, previews, atomic apply, undo/reset,
 * old-snapshot access, budgets, cancellation and diagnostics.  Detection is
 * delegated to Vision and pixel transforms to ImgProc; this file contains no
 * scan algorithm.  v1 accepts GRAY8 only.  Split from image_scan_session.c
 * to stay within the repository source-size limits. */

#include "image_scan_internal.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static QwStatus scan_scale_view(const QwImageScanSession *s,
                                uint32_t max_dim, const ScanSnap *snap,
                                uint8_t **out_buf, uint32_t *out_w,
                                uint32_t *out_h, QwiView *out_view,
                                QwImageScanStage stage,
                                QwImageScanDiagnostic *diag) {
    uint32_t dim = 0u, nw = 0u, nh = 0u;
    uint8_t *buf;
    QwiView sv, dv;
    QwiScaleParams sp;
    QwiOptions io;
    QwiDiagnostic id;
    QwStatus st;
    uint64_t bytes;
    dim = snap->width > snap->height ? snap->width : snap->height;
    if (max_dim == 0u || max_dim >= dim) {
        *out_buf = NULL; *out_w = snap->width; *out_h = snap->height;
        st = qwimage_scan_priv_view_snap(snap, out_view);
        return st;
    }
    if (qwimg_scale_size(snap->width, max_dim, dim, &nw) != QWI_OK ||
        qwimg_scale_size(snap->height, max_dim, dim, &nh) != QWI_OK ||
        nw == 0u || nh == 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, max_dim, 0,
                         "analysis preview dimensions overflow");
    }
    bytes = (uint64_t)nw * nh;
    if (bytes > s->opts.max_bytes) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes,
                         s->opts.max_bytes, 0, "analysis view exceeds max_bytes");
    }
    buf = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)bytes);
    if (buf == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "analysis view allocation failed");
    }
    st = qwimage_scan_priv_view_snap(snap, &sv);
    if (st != QW_STATUS_OK || qwimage_scan_priv_view_buf(buf, nw, nh, &dv) != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, buf);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INTERNAL, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "analysis view init failed");
    }
    memset(&sp, 0, sizeof(sp));
    sp.mode = QWI_SAMPLE_BILINEAR; sp.edge = QWI_EDGE_CLAMP;
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current),
                       NULL, NULL);
    qwimg_diagnostic_init(&id);
    if (qwimg_scale(&sv, &dv, &sp, &io, &id) != QWI_OK) {
        qwimage_scan_priv_free(s, buf);
        return qwimage_scan_priv_from_qwi(diag, stage, &id, "analysis view scaling failed");
    }
    *out_buf = buf; *out_w = nw; *out_h = nh;
    st = qwimage_scan_priv_view_buf(buf, nw, nh, out_view);
    if (st != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, buf); *out_buf = NULL;
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INTERNAL, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "analysis view init failed");
    }
    return QW_STATUS_OK;
}

/* Shared preview dimension calculation used both for the real preview scale
 * and for the allocation-free preview_split peak preflight. */
static QwStatus scan_preview_dimensions(uint32_t w, uint32_t h,
                                        uint32_t max_dim, uint32_t *out_w,
                                        uint32_t *out_h, QwImageScanStage stage,
                                        QwImageScanDiagnostic *diag) {
    uint32_t dim = w > h ? w : h;
    uint32_t nw = w, nh = h;
    if (max_dim > QWIMAGE_SCAN_MAX_DIMENSION) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, max_dim,
                         QWIMAGE_SCAN_MAX_DIMENSION, 0,
                         "preview max_dimension is invalid");
    }
    if (max_dim == 0u || max_dim >= dim) {
        nw = w; nh = h;
    } else {
        if (qwimg_scale_size(w, max_dim, dim, &nw) != QWI_OK ||
            qwimg_scale_size(h, max_dim, dim, &nh) != QWI_OK ||
            nw == 0u || nh == 0u) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, max_dim, 0,
                             "preview dimensions overflow");
        }
    }
    *out_w = nw;
    *out_h = nh;
    return QW_STATUS_OK;
}

static QwStatus scan_scale_preview(const QwImageScanSession *s,
                                   const uint8_t *src, uint32_t w, uint32_t h,
                                   uint32_t max_dim, QwImagePixels *out,
                                   QwImageScanStage stage,
                                   QwImageScanDiagnostic *diag,
                                   uint64_t reserved_bytes,
                                   QwImagePixelsCancelFn cancel, void *cancel_ctx) {
    uint8_t *buf = NULL;
    uint32_t nw = 0u, nh = 0u;
    size_t bytes;
    QwiOptions io;
    QwiDiagnostic id;
    QwStatus st;
    memset(out, 0, sizeof(*out));
    st = scan_preview_dimensions(w, h, max_dim, &nw, &nh, stage, diag);
    if (st != QW_STATUS_OK) return st;
    bytes = (size_t)nw * nh;
    if (reserved_bytes + (uint64_t)w * h + bytes >
        (uint64_t)s->opts.max_bytes) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0,
                         reserved_bytes + (uint64_t)w * h + bytes,
                         (uint64_t)s->opts.max_bytes, 0,
                         "preview working/output bytes exceed session max_bytes");
    }
    buf = (uint8_t *)malloc(bytes);
    if (buf == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "preview allocation failed");
    }
    if (nw == w && nh == h) {
        memcpy(buf, src, bytes);
    } else {
        QwiView sv, dv;
        QwiScaleParams sp;
        QwStatus vs = qwimage_scan_priv_view_buf((void *)src, w, h, &sv);
        if (vs == QW_STATUS_OK) vs = qwimage_scan_priv_view_buf(buf, nw, nh, &dv);
        if (vs != QW_STATUS_OK) { free(buf); return vs; }
        memset(&sp, 0, sizeof(sp));
        sp.mode = QWI_SAMPLE_BILINEAR; sp.edge = QWI_EDGE_CLAMP;
        qwimage_scan_priv_lower_options(s, &io, reserved_bytes, cancel, cancel_ctx);
        qwimg_diagnostic_init(&id);
        if (qwimg_scale(&sv, &dv, &sp, &io, &id) != QWI_OK) {
            free(buf);
            return qwimage_scan_priv_from_qwi(diag, stage, &id, "preview scaling failed");
        }
    }
    out->pixels = buf;
    out->size = bytes;
    out->stride = nw;
    out->width = nw;
    out->height = nh;
    out->format = QWIMAGE_PIXEL_GRAY8;
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------ detection --- */

static QwStatus scan_detect_prepare(const QwImageScanSession *s,
                                    QwImageScanStage stage,
                                    const QwImageScanDetectOptions *in,
                                    QwImageScanDetectOptions *opts,
                                    QwImageScanDiagnostic *diag) {
    QwStatus st;
    if (s == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "scan session is NULL");
    }
    st = qwimage_scan_priv_detect_opts_resolve(in, opts, stage, diag);
    return st;
}

QwStatus qwimage_scan_detect_skew(
    const QwImageScanSession *session, const QwImageScanSkewParams *params,
    const QwImageScanDetectOptions *options, QwImageScanSkew *result,
    QwImageScanDiagnostic *diag) {
    QwImageScanDetectOptions dopts;
    QwImageScanSkewParams p;
    QwvSkewParams vp;
    QwvSkewResult vr;
    QwvDiagnostic vd;
    QwiView sv;
    QwiOptions io;
    QwStatus st;
    uint32_t analysis_w = 0, analysis_h = 0;
    uint8_t *analysis_buf = NULL;
    QwiView av;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_DETECT);
    if (result == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "skew result is NULL");
    }
    memset(result, 0, sizeof(*result));
    result->struct_size = sizeof(*result);
    st = scan_detect_prepare(session, QWIMAGE_SCAN_STAGE_DETECT, options, &dopts, diag);
    if (st != QW_STATUS_OK) return st;
    if (params != NULL) {
        if (!qwimage_scan_priv_struct_ok(params->struct_size, sizeof(*params))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "skew params struct_size is invalid");
        }
        p = *params;
    } else qwimage_scan_skew_params_init(&p);
    vp.polarity = qwimage_scan_priv_map_ink(p.polarity);
    vp.max_dimension = p.max_dimension;
    vp.coarse_range_degrees = p.coarse_range_degrees;
    vp.coarse_step_degrees = p.coarse_step_degrees;
    vp.fine_range_degrees = p.fine_range_degrees;
    vp.fine_step_degrees = p.fine_step_degrees;
    vp.min_confidence = p.min_confidence;
    if (dopts.max_analysis_dimension != 0u &&
        dopts.max_analysis_dimension < vp.max_dimension)
        vp.max_dimension = dopts.max_analysis_dimension;
    st = qwimage_scan_priv_view_snap(session->current, &sv);
    if (st != QW_STATUS_OK) {
        return qwimage_scan_priv_fail(diag, st, QWIMAGE_SCAN_STAGE_DETECT, QWIMAGE_SCAN_SOURCE_IMAGE,
                         0, 0, 0, 0, 0, 0, "source view failed");
    }
    (void)analysis_w; (void)analysis_h; (void)analysis_buf; (void)av;
    qwimage_scan_priv_lower_options(session, &io,
                       qwimage_scan_priv_retained_bytes(session) - qwimage_scan_priv_snap_bytes(session->current),
                       dopts.cancel, dopts.cancel_context);
    qwv_diagnostic_init(&vd);
    if (qwv_estimate_skew(&sv, &vp, &vr, &io, &vd) != QWV_OK)
        return qwimage_scan_priv_from_qwv(diag, QWIMAGE_SCAN_STAGE_DETECT, &vd,
                             "Vision skew estimation failed");
    result->state = (QwImageScanDetectionState)vr.state;
    result->snapshot_id = session->current->id;
    result->baseline_angle_degrees = vr.baseline_angle_degrees;
    result->correction_angle_degrees = vr.correction_angle_degrees;
    result->confidence = vr.confidence;
    result->ink_pixels = vr.ink_pixels;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_DETECT);
}

QwStatus qwimage_scan_detect_crop(
    const QwImageScanSession *session, const QwImageScanCropParams *params,
    const QwImageScanDetectOptions *options, QwImageScanCrop *result,
    QwImageScanDiagnostic *diag) {
    QwImageScanDetectOptions dopts;
    QwImageScanCropParams p;
    QwvContentRegionParams vp;
    QwvContentRegionResult vr;
    QwvDiagnostic vd;
    QwiView sv;
    QwiOptions io;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_DETECT);
    if (result == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "crop result is NULL");
    }
    memset(result, 0, sizeof(*result));
    result->struct_size = sizeof(*result);
    if (scan_detect_prepare(session, QWIMAGE_SCAN_STAGE_DETECT, options, &dopts, diag) !=
        QW_STATUS_OK) return diag != NULL ? diag->status : QW_STATUS_ERR_INVALID_ARGUMENT;
    if (dopts.max_analysis_dimension != 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "content region detection requires full-resolution analysis");
    }
    if (params != NULL) {
        if (!qwimage_scan_priv_struct_ok(params->struct_size, sizeof(*params))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "crop params struct_size is invalid");
        }
        p = *params;
    } else qwimage_scan_crop_params_init(&p);
    qwv_content_region_params_init(&vp);
    vp.polarity = qwimage_scan_priv_map_ink(p.polarity);
    vp.padding = p.padding;
    vp.min_width = p.min_width;
    vp.min_height = p.min_height;
    vp.min_width_fraction = p.min_width_fraction;
    vp.min_height_fraction = p.min_height_fraction;
    if (qwimage_scan_priv_view_snap(session->current, &sv) != QW_STATUS_OK)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INTERNAL, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "source view failed");
    qwimage_scan_priv_lower_options(session, &io,
                       qwimage_scan_priv_retained_bytes(session) - qwimage_scan_priv_snap_bytes(session->current),
                       dopts.cancel, dopts.cancel_context);
    qwv_diagnostic_init(&vd);
    if (qwv_detect_content_region(&sv, &vp, &vr, &io, &vd) != QWV_OK)
        return qwimage_scan_priv_from_qwv(diag, QWIMAGE_SCAN_STAGE_DETECT, &vd,
                             "Vision content region detection failed");
    result->state = (QwImageScanDetectionState)vr.state;
    result->snapshot_id = session->current->id;
    result->x = vr.x; result->y = vr.y;
    result->width = vr.width; result->height = vr.height;
    result->confidence = vr.confidence;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_DETECT);
}

QwStatus qwimage_scan_detect_perspective(
    const QwImageScanSession *session, const QwImageScanPerspectiveParams *params,
    const QwImageScanDetectOptions *options, QwImageScanPerspective *result,
    QwImageScanDiagnostic *diag) {
    QwImageScanDetectOptions dopts;
    QwImageScanPerspectiveParams p;
    QwvQuadParams vp;
    QwvQuadResult vr;
    QwvDiagnostic vd;
    QwiView sv, av;
    QwiOptions io;
    uint32_t ax = 0, ah = 0;
    uint8_t *abuf = NULL;
    QwStatus st;
    int scaled = 0;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_DETECT);
    if (result == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "perspective result is NULL");
    }
    memset(result, 0, sizeof(*result));
    result->struct_size = sizeof(*result);
    st = scan_detect_prepare(session, QWIMAGE_SCAN_STAGE_DETECT, options, &dopts, diag);
    if (st != QW_STATUS_OK) return st;
    if (dopts.max_analysis_dimension != 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "perspective detection requires full-resolution analysis");
    }
    if (params != NULL) {
        if (!qwimage_scan_priv_struct_ok(params->struct_size, sizeof(*params))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "perspective params struct_size is invalid");
        }
        p = *params;
    } else qwimage_scan_perspective_params_init(&p);
    vp.polarity = qwimage_scan_priv_map_page(p.polarity);
    vp.min_confidence = p.min_confidence;
    vp.min_area_fraction = p.min_area_fraction;
    vp.max_line_rms_fraction = p.max_line_rms_fraction;
    vp.min_side_points = p.min_side_points;
    st = scan_scale_view(session, 0u, session->current,
                         &abuf, &ax, &ah, &av, QWIMAGE_SCAN_STAGE_DETECT, diag);
    if (st != QW_STATUS_OK) return st;
    if (abuf != NULL) { scaled = 1; sv = av; }
    else {
        if (qwimage_scan_priv_view_snap(session->current, &sv) != QW_STATUS_OK) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INTERNAL, QWIMAGE_SCAN_STAGE_DETECT,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "source view failed");
        }
    }
    qwimage_scan_priv_lower_options(session, &io,
                       qwimage_scan_priv_retained_bytes(session) - qwimage_scan_priv_snap_bytes(session->current),
                       dopts.cancel, dopts.cancel_context);
    qwv_diagnostic_init(&vd);
    if (qwv_detect_document_quad(&sv, &vp, &vr, &io, &vd) != QWV_OK) {
        if (abuf) qwimage_scan_priv_free(session, abuf);
        return qwimage_scan_priv_from_qwv(diag, QWIMAGE_SCAN_STAGE_DETECT, &vd,
                             "Vision document quad failed");
    }
    result->state = (QwImageScanDetectionState)vr.state;
    result->snapshot_id = session->current->id;
    result->confidence = vr.confidence;
    result->line_rms = vr.line_rms;
    result->area_fraction = vr.area_fraction;
    if (scaled) {
        double sx = (double)session->current->width / (double)ax;
        double sy = (double)session->current->height / (double)ah;
        int i;
        for (i = 0; i < 4; ++i) {
            result->corners[i][0] = vr.corners[i].x * sx;
            result->corners[i][1] = vr.corners[i].y * sy;
        }
        result->rect_width = (uint32_t)floor((double)vr.rect_width * sx + 0.5);
        result->rect_height = (uint32_t)floor((double)vr.rect_height * sy + 0.5);
        if (result->rect_width == 0u) result->rect_width = 1u;
        if (result->rect_height == 0u) result->rect_height = 1u;
        {
            QwvQuadResult mr = vr;
            int j;
            for (j = 0; j < 4; ++j) {
                mr.corners[j].x = result->corners[j][0];
                mr.corners[j].y = result->corners[j][1];
            }
            mr.rect_width = result->rect_width;
            mr.rect_height = result->rect_height;
            qwv_diagnostic_init(&vd);
            if (qwv_quad_homography(&mr, result->homography, &io, &vd) != QWV_OK) {
                for (j = 0; j < 9; ++j) result->homography[j] = vr.homography[j];
            }
        }
    } else {
        int i;
        for (i = 0; i < 4; ++i) {
            result->corners[i][0] = vr.corners[i].x;
            result->corners[i][1] = vr.corners[i].y;
        }
        result->rect_width = vr.rect_width;
        result->rect_height = vr.rect_height;
        for (i = 0; i < 9; ++i) result->homography[i] = vr.homography[i];
    }
    if (abuf) qwimage_scan_priv_free(session, abuf);
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_DETECT);
}

QwStatus qwimage_scan_detect_split(
    const QwImageScanSession *session, const QwImageScanSplitParams *params,
    const QwImageScanDetectOptions *options, QwImageScanSplit *result,
    QwImageScanDiagnostic *diag) {
    QwImageScanDetectOptions dopts;
    QwImageScanSplitParams p;
    QwvSplitParams vp;
    QwvSplitResult vr;
    QwvDiagnostic vd;
    QwiView sv, av;
    QwiOptions io;
    uint32_t ax = 0, ah = 0;
    uint8_t *abuf = NULL;
    QwStatus st;
    int scaled = 0;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_DETECT);
    if (result == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "split result is NULL");
    }
    memset(result, 0, sizeof(*result));
    result->struct_size = sizeof(*result);
    st = scan_detect_prepare(session, QWIMAGE_SCAN_STAGE_DETECT, options, &dopts, diag);
    if (st != QW_STATUS_OK) return st;
    if (dopts.max_analysis_dimension != 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "split detection requires full-resolution analysis");
    }
    if (params != NULL) {
        if (!qwimage_scan_priv_struct_ok(params->struct_size, sizeof(*params))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "split params struct_size is invalid");
        }
        p = *params;
    } else qwimage_scan_split_params_init(&p);
    vp.search_fraction = p.search_fraction; vp.min_contrast = p.min_contrast;
    vp.min_confidence = p.min_confidence;
    st = scan_scale_view(session, 0u, session->current,
                         &abuf, &ax, &ah, &av, QWIMAGE_SCAN_STAGE_DETECT, diag);
    if (st != QW_STATUS_OK) return st;
    if (abuf != NULL) { scaled = 1; sv = av; }
    else {
        if (qwimage_scan_priv_view_snap(session->current, &sv) != QW_STATUS_OK)
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INTERNAL, QWIMAGE_SCAN_STAGE_DETECT,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "source view failed");
    }
    qwimage_scan_priv_lower_options(session, &io,
                       qwimage_scan_priv_retained_bytes(session) - qwimage_scan_priv_snap_bytes(session->current),
                       dopts.cancel, dopts.cancel_context);
    qwv_diagnostic_init(&vd);
    if (qwv_detect_split(&sv, &vp, &vr, &io, &vd) != QWV_OK) {
        if (abuf) qwimage_scan_priv_free(session, abuf);
        return qwimage_scan_priv_from_qwv(diag, QWIMAGE_SCAN_STAGE_DETECT, &vd,
                             "Vision split detection failed");
    }
    result->state = (QwImageScanDetectionState)vr.state;
    result->snapshot_id = session->current->id;
    result->split_x = scaled ? vr.split_x * ((double)session->current->width / (double)ax)
                             : vr.split_x;
    result->confidence = vr.confidence;
    result->contrast = vr.contrast;
    if (abuf) qwimage_scan_priv_free(session, abuf);
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_DETECT);
}

QwStatus qwimage_scan_detect_dewarp(
    const QwImageScanSession *session, const QwImageScanDewarpParams *params,
    const QwImageScanDetectOptions *options, double *column_shift,
    size_t column_capacity, QwImageScanDewarp *result,
    QwImageScanDiagnostic *diag) {
    QwImageScanDetectOptions dopts;
    QwImageScanDewarpParams p;
    QwvDewarpParams vp;
    QwvDewarpResult vr;
    QwvDiagnostic vd;
    QwiView sv;
    QwiOptions io;
    QwStatus st;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_DETECT);
    if (result == NULL || column_shift == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "dewarp result/column_shift is NULL");
    }
    memset(result, 0, sizeof(*result));
    result->struct_size = sizeof(*result);
    st = scan_detect_prepare(session, QWIMAGE_SCAN_STAGE_DETECT, options, &dopts, diag);
    if (st != QW_STATUS_OK) return st;
    if (dopts.max_analysis_dimension != 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "dewarp estimation requires full-resolution analysis");
    }
    if (column_capacity < session->current->width) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0,
                         (uint64_t)session->current->width, 0, 0,
                         "column_shift capacity is smaller than source width");
    }
    if (params != NULL) {
        if (!qwimage_scan_priv_struct_ok(params->struct_size, sizeof(*params))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_DETECT,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "dewarp params struct_size is invalid");
        }
        p = *params;
    } else qwimage_scan_dewarp_params_init(&p);
    vp.band_width = p.band_width; vp.max_profile_height = p.max_profile_height;
    vp.min_correlation = p.min_correlation; vp.min_mean_quality = p.min_mean_quality;
    vp.min_valid_fraction = p.min_valid_fraction;
    if (qwimage_scan_priv_view_snap(session->current, &sv) != QW_STATUS_OK)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INTERNAL, QWIMAGE_SCAN_STAGE_DETECT,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "source view failed");
    qwimage_scan_priv_lower_options(session, &io,
                       qwimage_scan_priv_retained_bytes(session) - qwimage_scan_priv_snap_bytes(session->current),
                       dopts.cancel, dopts.cancel_context);
    qwv_diagnostic_init(&vd);
    if (qwv_estimate_dewarp(&sv, &vp, column_shift, (uint32_t)column_capacity,
                            &vr, &io, &vd) != QWV_OK)
        return qwimage_scan_priv_from_qwv(diag, QWIMAGE_SCAN_STAGE_DETECT, &vd,
                             "Vision dewarp estimation failed");
    result->state = (QwImageScanDetectionState)vr.state;
    result->snapshot_id = session->current->id;
    result->column_shift = column_shift;
    result->column_count = session->current->width;
    result->band_count = vr.band_count;
    result->band_width = vr.band_width;
    result->profile_height = vr.profile_height;
    result->mean_quality = vr.mean_quality;
    result->min_shift = vr.min_shift;
    result->max_shift = vr.max_shift;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_DETECT);
}

/* --------------------------------------------------------------- gating --- */

static QwStatus scan_gate(const QwImageScanSession *s, int present,
                          QwImageScanDetectionState state, uint64_t snapshot_id,
                          const QwImageScanApplyOptions *opts,
                          QwImageScanStage stage, QwImageScanDiagnostic *diag) {
    if (!present) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, (uint32_t)state,
                         "detection result is NULL");
    }
    if (snapshot_id != s->current->id) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, (uint32_t)state,
                         "detection result is stale for the current snapshot");
    }
    if (state == QWIMAGE_SCAN_DETECTION_NONE) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, (uint32_t)state,
                         "detection state NONE cannot be applied");
    }
    if (state == QWIMAGE_SCAN_DETECTION_LOW_CONFIDENCE &&
        (opts == NULL || !opts->confirm_weak_detection)) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, (uint32_t)state,
                         "weak detection requires explicit confirmation");
    }
    if (state != QWIMAGE_SCAN_DETECTION_FOUND &&
        state != QWIMAGE_SCAN_DETECTION_LOW_CONFIDENCE) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, (uint32_t)state,
                         "invalid detection state");
    }
    return QW_STATUS_OK;
}

/* ---------------------------------------------------------------- build --- */

static QwStatus scan_build_illum(QwImageScanSession *s,
                                 const QwImageScanIlluminationParams *in,
                                 const QwImageScanApplyOptions *aopts,
                                 int allow_evict,
                                 uint8_t **out_buf, uint32_t *ow, uint32_t *oh,
                                 QwImageScanStage stage, QwImageScanDiagnostic *diag) {
    QwImageScanIlluminationParams p;
    QwiFlattenIlluminationParams fp;
    QwiView sv, dv;
    QwiOptions io;
    QwiDiagnostic id;
    uint8_t *buf;
    uint64_t bytes;
    QwStatus st;
    if (in != NULL) {
        if (!qwimage_scan_priv_struct_ok(in->struct_size, sizeof(*in))) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "illumination params struct_size is invalid");
        }
        p = *in;
    } else qwimage_scan_illumination_params_init(&p);
    fp.struct_size = sizeof(fp); fp.tile_size = p.tile_size;
    fp.tile_percentile = p.tile_percentile; fp.target_floor = p.target_floor;
    fp.background_floor = p.background_floor; fp.smooth_radius = p.smooth_radius;
    bytes = (uint64_t)s->current->width * s->current->height;
    if (allow_evict) {
        if (qwimage_scan_priv_apply_cancel_requested(aopts))
            return qwimage_scan_priv_cancel_fail(diag, stage);
        st = qwimage_scan_priv_admit_apply_bytes(s, bytes, 1u, stage, diag,
                                    "scan snapshot budget/retention limit");
    } else {
        st = qwimage_scan_priv_check_new_bytes(s, bytes, stage, diag);
    }
    if (st != QW_STATUS_OK) return st;
    buf = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)bytes);
    if (buf == NULL)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "illumination output allocation failed");
    st = qwimage_scan_priv_view_snap(s->current, &sv);
    if (st == QW_STATUS_OK) st = qwimage_scan_priv_view_buf(buf, s->current->width, s->current->height, &dv);
    if (st != QW_STATUS_OK) { qwimage_scan_priv_free(s, buf); return st; }
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current),
                       aopts->cancel, aopts->cancel_context);
    qwimg_diagnostic_init(&id);
    if (qwimg_flatten_illumination(&sv, &dv, &fp, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, stage, &id, "ImgProc illumination flatten failed");
        qwimage_scan_priv_free(s, buf);
        return es;
    }
    *out_buf = buf; *ow = s->current->width; *oh = s->current->height;
    return QW_STATUS_OK;
}

static QwStatus scan_build_rotate(QwImageScanSession *s,
                                  const QwImageScanSkew *det,
                                  const QwImageScanApplyOptions *aopts,
                                  int allow_evict,
                                  uint8_t **out_buf, uint32_t *ow, uint32_t *oh,
                                  QwImageScanStage stage, QwImageScanDiagnostic *diag) {
    uint32_t w, h;
    QwiScanRotateParams rp;
    QwiView sv, dv;
    QwiOptions io;
    QwiDiagnostic id;
    uint8_t *buf;
    uint64_t bytes;
    QwStatus st;
    if (!qwimage_scan_priv_struct_ok(det->struct_size, sizeof(*det)) ||
        !isfinite(det->correction_angle_degrees) ||
        fabs(det->correction_angle_degrees) > 360.0) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "skew detection angle is invalid");
    }
    if (qwimg_scan_rotate_bounds(s->current->width, s->current->height,
                               det->correction_angle_degrees, &w, &h) != QWI_OK) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "rotation bounds overflow");
    }
    st = qwimage_scan_priv_validate_dimensions(s, w, h, stage, diag);
    if (st != QW_STATUS_OK) return st;
    bytes = (uint64_t)w * h;
    if (allow_evict) {
        if (qwimage_scan_priv_apply_cancel_requested(aopts))
            return qwimage_scan_priv_cancel_fail(diag, stage);
        st = qwimage_scan_priv_admit_apply_bytes(s, bytes, 1u, stage, diag,
                                    "scan snapshot budget/retention limit");
    } else {
        st = qwimage_scan_priv_check_new_bytes(s, bytes, stage, diag);
    }
    if (st != QW_STATUS_OK) return st;
    buf = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)bytes);
    if (buf == NULL)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "rotate output allocation failed");
    if (qwimage_scan_priv_view_snap(s->current, &sv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(buf, w, h, &dv) != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, buf); return QW_STATUS_ERR_INTERNAL;
    }
    qwimg_scan_rotate_params_init(&rp);
    rp.angle_degrees = det->correction_angle_degrees;
    rp.coordinates = qwimage_scan_priv_map_coords(qwimage_scan_priv_geom_mode(aopts));
    rp.mode = QWI_SAMPLE_BILINEAR;
    rp.fill_value = qwimage_scan_priv_fill(aopts);
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current),
                       aopts->cancel, aopts->cancel_context);
    qwimg_diagnostic_init(&id);
    if (qwimg_scan_rotate_u8(&sv, &dv, &rp, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, stage, &id, "ImgProc scan rotate failed");
        qwimage_scan_priv_free(s, buf); return es;
    }
    *out_buf = buf; *ow = w; *oh = h;
    return QW_STATUS_OK;
}

static QwStatus scan_build_perspective(QwImageScanSession *s,
                                       const QwImageScanPerspective *det,
                                       const QwImageScanApplyOptions *aopts,
                                       int allow_evict,
                                       uint8_t **out_buf, uint32_t *ow, uint32_t *oh,
                                       QwImageScanStage stage,
                                       QwImageScanDiagnostic *diag) {
    uint32_t w = det->rect_width, h = det->rect_height;
    QwiScanPerspectiveParams pp;
    QwiView sv, dv;
    QwiOptions io;
    QwiDiagnostic id;
    uint8_t *buf;
    uint64_t bytes;
    QwStatus st;
    int i;
    double det9;
    if (!qwimage_scan_priv_struct_ok(det->struct_size, sizeof(*det)) ||
        det->rect_width == 0u || det->rect_height == 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "perspective detection size/result is invalid");
    }
    for (i = 0; i < 4; ++i) {
        double cx = det->corners[i][0], cy = det->corners[i][1];
        if (!isfinite(cx) || !isfinite(cy) || cx < -2.0 ||
            cx > (double)s->current->width + 2.0 || cy < -2.0 ||
            cy > (double)s->current->height + 2.0) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "perspective detection corners are outside the source");
        }
    }
    st = qwimage_scan_priv_validate_dimensions(s, w, h, stage, diag);
    if (st != QW_STATUS_OK) return st;
    bytes = (uint64_t)w * h;
    /* Validate/fill the homography before budget admission so an invalid
     * detection cannot evict history. */
    qwimg_scan_perspective_params_init(&pp);
    if (qwimage_scan_priv_geom_mode(aopts) == QWIMAGE_SCAN_GEOMETRY_LEGACY_INDEX) {
        QwvPoint dst[4] = {{0.0, 0.0}, {(double)w - 1.0, 0.0},
                           {(double)w - 1.0, (double)h - 1.0},
                           {0.0, (double)h - 1.0}};
        QwvPoint src[4];
        QwvDiagnostic vd;
        for (i = 0; i < 4; ++i) {
            src[i].x = det->corners[i][0];
            src[i].y = det->corners[i][1];
        }
        qwimage_scan_priv_lower_options(s, &io,
                           qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current),
                           aopts->cancel, aopts->cancel_context);
        qwv_diagnostic_init(&vd);
        if (qwv_homography_solve(dst, src, pp.H, &io, &vd) != QWV_OK) {
            return qwimage_scan_priv_from_qwv(diag, stage, &vd,
                                 "Vision legacy homography solve failed");
        }
        pp.coordinates = QWI_SCAN_COORDS_PIXEL_INDEX;
    } else {
        for (i = 0; i < 9; ++i) {
            double v = det->homography[i];
            if (!isfinite(v)) {
                return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                                 QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                                 "perspective homography contains non-finite values");
            }
            pp.H[i] = v;
        }
        det9 = pp.H[0] * (pp.H[4] * pp.H[8] - pp.H[5] * pp.H[7]) -
               pp.H[1] * (pp.H[3] * pp.H[8] - pp.H[5] * pp.H[6]) +
               pp.H[2] * (pp.H[3] * pp.H[7] - pp.H[4] * pp.H[6]);
        if (!isfinite(det9) || det9 == 0.0) {
            return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                             QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                             "perspective homography is singular");
        }
        pp.coordinates = QWI_SCAN_COORDS_CONTINUOUS;
    }
    pp.mode = QWI_SAMPLE_BILINEAR;
    pp.fill_value = qwimage_scan_priv_fill(aopts);
    if (allow_evict) {
        if (qwimage_scan_priv_apply_cancel_requested(aopts))
            return qwimage_scan_priv_cancel_fail(diag, stage);
        st = qwimage_scan_priv_admit_apply_bytes(s, bytes, 1u, stage, diag,
                                    "scan snapshot budget/retention limit");
    } else {
        st = qwimage_scan_priv_check_new_bytes(s, bytes, stage, diag);
    }
    if (st != QW_STATUS_OK) return st;
    buf = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)bytes);
    if (buf == NULL)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "perspective output allocation failed");
    if (qwimage_scan_priv_view_snap(s->current, &sv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(buf, w, h, &dv) != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, buf); return QW_STATUS_ERR_INTERNAL;
    }
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current),
                       aopts->cancel, aopts->cancel_context);
    qwimg_diagnostic_init(&id);
    if (qwimg_scan_perspective_u8(&sv, &dv, &pp, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, stage, &id, "ImgProc scan perspective failed");
        qwimage_scan_priv_free(s, buf); return es;
    }
    *out_buf = buf; *ow = w; *oh = h;
    return QW_STATUS_OK;
}

static QwStatus scan_build_crop(QwImageScanSession *s,
                                const QwImageScanCrop *det,
                                const QwImageScanApplyOptions *aopts,
                                int allow_evict,
                                uint8_t **out_buf, uint32_t *ow, uint32_t *oh,
                                QwImageScanStage stage, QwImageScanDiagnostic *diag) {
    uint32_t w = det->width, h = det->height;
    QwiRect rect;
    QwiView sv, dv;
    QwiOptions io;
    QwiDiagnostic id;
    uint8_t *buf;
    uint64_t bytes;
    QwStatus st;
    if (!qwimage_scan_priv_struct_ok(det->struct_size, sizeof(*det))) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "crop detection result size is invalid");
    }
    st = qwimage_scan_priv_validate_dimensions(s, w, h, stage, diag);
    if (st != QW_STATUS_OK) return st;
    if ((uint64_t)det->x + w > s->current->width ||
        (uint64_t)det->y + h > s->current->height || w == 0u || h == 0u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "crop ROI is outside the source snapshot");
    }
    bytes = (uint64_t)w * h;
    if (allow_evict) {
        if (qwimage_scan_priv_apply_cancel_requested(aopts))
            return qwimage_scan_priv_cancel_fail(diag, stage);
        st = qwimage_scan_priv_admit_apply_bytes(s, bytes, 1u, stage, diag,
                                    "scan snapshot budget/retention limit");
    } else {
        st = qwimage_scan_priv_check_new_bytes(s, bytes, stage, diag);
    }
    if (st != QW_STATUS_OK) return st;
    buf = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)bytes);
    if (buf == NULL)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "crop output allocation failed");
    if (qwimage_scan_priv_view_snap(s->current, &sv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(buf, w, h, &dv) != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, buf); return QW_STATUS_ERR_INTERNAL;
    }
    rect.x = det->x; rect.y = det->y; rect.width = w; rect.height = h;
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current),
                       aopts->cancel, aopts->cancel_context);
    qwimg_diagnostic_init(&id);
    if (qwimg_crop(&sv, &dv, &rect, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, stage, &id, "ImgProc crop failed");
        qwimage_scan_priv_free(s, buf); return es;
    }
    *out_buf = buf; *ow = w; *oh = h;
    return QW_STATUS_OK;
}

static QwStatus scan_build_dewarp(QwImageScanSession *s,
                                  const QwImageScanDewarp *det,
                                  const QwImageScanApplyOptions *aopts,
                                  int allow_evict,
                                  uint8_t **out_buf, uint32_t *ow, uint32_t *oh,
                                  QwImageScanStage stage,
                                  QwImageScanDiagnostic *diag) {
    uint32_t w = s->current->width, h = s->current->height;
    QwiScanColumnRemapParams cp;
    QwiView sv, dv;
    QwiOptions io;
    QwiDiagnostic id;
    uint8_t *buf = NULL;
    uint64_t bytes;
    QwStatus st;
    memset(&cp, 0, sizeof(cp));
    if (!qwimage_scan_priv_struct_ok(det->struct_size, sizeof(*det)) ||
        det->column_shift == NULL || det->column_count != w) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "dewarp column field does not match the current snapshot");
    }
    {
        uint32_t k;
        for (k = 0; k < w; ++k) {
            if (!isfinite(det->column_shift[k])) {
                return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, stage,
                                 QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                                 "dewarp column field contains non-finite values");
            }
        }
    }
    bytes = (uint64_t)w * h;
    if (allow_evict) {
        if (qwimage_scan_priv_apply_cancel_requested(aopts))
            return qwimage_scan_priv_cancel_fail(diag, stage);
        st = qwimage_scan_priv_admit_apply_bytes(s, bytes, 1u, stage, diag,
                                    "scan snapshot budget/retention limit");
    } else {
        st = qwimage_scan_priv_check_new_bytes(s, bytes, stage, diag);
    }
    if (st != QW_STATUS_OK) return st;
    buf = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)bytes);
    if (buf == NULL)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, stage,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "dewarp output allocation failed");
    if (qwimage_scan_priv_view_snap(s->current, &sv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(buf, w, h, &dv) != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, buf); return QW_STATUS_ERR_INTERNAL;
    }
    cp.struct_size = sizeof(cp);
    cp.column_dy = det->column_shift;
    cp.mode = QWI_SAMPLE_BILINEAR;
    cp.coordinates = qwimage_scan_priv_map_coords(qwimage_scan_priv_geom_mode(aopts));
    cp.fill_value = qwimage_scan_priv_fill(aopts);
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current),
                       aopts->cancel, aopts->cancel_context);
    qwimg_diagnostic_init(&id);
    if (qwimg_scan_remap_columns_u8(&sv, &dv, &cp, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, stage, &id, "ImgProc column remap failed");
        qwimage_scan_priv_free(s, buf); return es;
    }
    *out_buf = buf; *ow = w; *oh = h;
    return QW_STATUS_OK;
}

/* fit a proposed snapshot before attaching; returns the exact failure via diag */
static QwStatus scan_commit_one(QwImageScanSession *s, uint8_t *buf,
                                uint32_t w, uint32_t h, uint64_t *out_id,
                                QwImageScanStage stage, QwImageScanDiagnostic *diag) {
    QwStatus st;
    uint64_t id = 0;
    st = qwimage_scan_priv_add_snapshot(s, buf, w, h, s->current, 1, &id, stage, diag);
    if (st != QW_STATUS_OK) return st;
    if (out_id != NULL) *out_id = id;
    return QW_STATUS_OK;
}

/* --------------------------------------------------------------- apply ---- */

QwStatus qwimage_scan_apply_illumination(
    QwImageScanSession *session, const QwImageScanIlluminationParams *params,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts;
    QwStatus st;
    uint8_t *buf = NULL; uint32_t w = 0, h = 0;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_APPLY);
    if (out_snapshot_id != NULL) *out_snapshot_id = 0u;
    if (session == NULL || out_snapshot_id == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "session/out_snapshot_id is NULL");
    }
    st = qwimage_scan_priv_apply_opts_resolve(options, &aopts, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_illum(session, params, &aopts, 1, &buf, &w, &h,
                          QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_commit_one(session, buf, w, h, out_snapshot_id, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) { qwimage_scan_priv_free(session, buf); return st; }
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_APPLY);
}

/* Shared apply for detection operations with a built buffer. */
static QwStatus scan_apply_gate_build(QwImageScanSession *session,
                                      const QwImageScanApplyOptions *options,
                                      QwImageScanApplyOptions *aopts,
                                      QwImageScanDetectionState state,
                                      uint64_t snapshot_id, int present,
                                      QwImageScanStage stage,
                                      QwImageScanDiagnostic *diag) {
    QwStatus st;
    st = qwimage_scan_priv_apply_opts_resolve(options, aopts, stage, diag);
    if (st != QW_STATUS_OK) return st;
    return scan_gate(session, present, state, snapshot_id, aopts, stage, diag);
}

QwStatus qwimage_scan_apply_skew(
    QwImageScanSession *session, const QwImageScanSkew *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w = 0, h = 0;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_APPLY);
    if (out_snapshot_id != NULL) *out_snapshot_id = 0u;
    if (session == NULL || out_snapshot_id == NULL || detection == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "session/detection/out_snapshot_id is NULL");
    }
    st = scan_apply_gate_build(session, options, &aopts, detection->state,
                               detection->snapshot_id, 1, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_rotate(session, detection, &aopts, 1, &buf, &w, &h,
                           QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_commit_one(session, buf, w, h, out_snapshot_id, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) { qwimage_scan_priv_free(session, buf); return st; }
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_APPLY);
}

QwStatus qwimage_scan_apply_crop(
    QwImageScanSession *session, const QwImageScanCrop *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w = 0, h = 0;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_APPLY);
    if (out_snapshot_id != NULL) *out_snapshot_id = 0u;
    if (session == NULL || out_snapshot_id == NULL || detection == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "session/detection/out_snapshot_id is NULL");
    }
    st = scan_apply_gate_build(session, options, &aopts, detection->state,
                               detection->snapshot_id, 1, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_crop(session, detection, &aopts, 1, &buf, &w, &h,
                         QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_commit_one(session, buf, w, h, out_snapshot_id, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) { qwimage_scan_priv_free(session, buf); return st; }
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_APPLY);
}

QwStatus qwimage_scan_apply_perspective(
    QwImageScanSession *session, const QwImageScanPerspective *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w = 0, h = 0;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_APPLY);
    if (out_snapshot_id != NULL) *out_snapshot_id = 0u;
    if (session == NULL || out_snapshot_id == NULL || detection == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "session/detection/out_snapshot_id is NULL");
    }
    st = scan_apply_gate_build(session, options, &aopts, detection->state,
                               detection->snapshot_id, 1, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_perspective(session, detection, &aopts, 1, &buf, &w, &h,
                                QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_commit_one(session, buf, w, h, out_snapshot_id, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) { qwimage_scan_priv_free(session, buf); return st; }
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_APPLY);
}

QwStatus qwimage_scan_apply_dewarp(
    QwImageScanSession *session, const QwImageScanDewarp *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_snapshot_id,
    QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w = 0, h = 0;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_APPLY);
    if (out_snapshot_id != NULL) *out_snapshot_id = 0u;
    if (session == NULL || out_snapshot_id == NULL || detection == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "session/detection/out_snapshot_id is NULL");
    }
    st = scan_apply_gate_build(session, options, &aopts, detection->state,
                               detection->snapshot_id, 1, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_dewarp(session, detection, &aopts, 1, &buf, &w, &h,
                           QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_commit_one(session, buf, w, h, out_snapshot_id, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) { qwimage_scan_priv_free(session, buf); return st; }
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_APPLY);
}

QwStatus qwimage_scan_apply_split(
    QwImageScanSession *session, const QwImageScanSplit *detection,
    const QwImageScanApplyOptions *options, uint64_t *out_left_snapshot_id,
    uint64_t *out_right_snapshot_id, QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts;
    QwStatus st;
    uint32_t w, h, boundary, lw, rw;
    QwiRect lr, rr;
    QwiView sv, lv, rv;
    QwiOptions io;
    QwiDiagnostic id;
    uint8_t *lb = NULL, *rb = NULL;
    ScanSnap *ln = NULL, *rn = NULL;
    uint64_t bytes, lbytes, rbytes, idl, idr;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_APPLY);
    if (out_left_snapshot_id != NULL) *out_left_snapshot_id = 0u;
    if (out_right_snapshot_id != NULL) *out_right_snapshot_id = 0u;
    if (session == NULL || detection == NULL || out_left_snapshot_id == NULL ||
        out_right_snapshot_id == NULL) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "session/detection/out ids is NULL");
    }
    if (!qwimage_scan_priv_struct_ok(detection->struct_size, sizeof(*detection))) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "split detection result size is invalid");
    }
    st = scan_apply_gate_build(session, options, &aopts, detection->state,
                               detection->snapshot_id, 1, QWIMAGE_SCAN_STAGE_APPLY, diag);
    if (st != QW_STATUS_OK) return st;
    w = session->current->width; h = session->current->height;
    if (w < 2u) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "split requires width >= 2");
    }
    if (!isfinite(detection->split_x) || detection->split_x < 0.0 ||
        detection->split_x > (double)w) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, 0, 0, 0,
                         "split_x is non-finite or outside [0,width]");
    }
    boundary = (uint32_t)floor(detection->split_x + 0.5);
    if (boundary < 1u) boundary = 1u;
    if (boundary >= w) boundary = w - 1u;
    lw = boundary; rw = w - boundary;
    lbytes = (uint64_t)lw * h; rbytes = (uint64_t)rw * h; bytes = lbytes + rbytes;
    if (qwimage_scan_priv_apply_cancel_requested(&aopts))
        return qwimage_scan_priv_cancel_fail(diag, QWIMAGE_SCAN_STAGE_APPLY);
    st = qwimage_scan_priv_admit_apply_bytes(session, bytes, 2u, QWIMAGE_SCAN_STAGE_APPLY,
                                diag,
                                "split children cannot fit snapshot budget/retention");
    if (st != QW_STATUS_OK) return st;
    lb = (uint8_t *)qwimage_scan_priv_alloc(session, (size_t)lbytes);
    rb = (uint8_t *)qwimage_scan_priv_alloc(session, (size_t)rbytes);
    ln = (ScanSnap *)qwimage_scan_priv_alloc(session, sizeof(*ln));
    rn = (ScanSnap *)qwimage_scan_priv_alloc(session, sizeof(*rn));
    if (lb == NULL || rb == NULL || ln == NULL || rn == NULL) {
        qwimage_scan_priv_free(session, lb); qwimage_scan_priv_free(session, rb);
        qwimage_scan_priv_free(session, ln); qwimage_scan_priv_free(session, rn);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0, bytes, 0, 0,
                         "split allocation failed");
    }
    if (qwimage_scan_priv_view_snap(session->current, &sv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(lb, lw, h, &lv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(rb, rw, h, &rv) != QW_STATUS_OK) {
        qwimage_scan_priv_free(session, lb); qwimage_scan_priv_free(session, rb);
        qwimage_scan_priv_free(session, ln); qwimage_scan_priv_free(session, rn);
        return QW_STATUS_ERR_INTERNAL;
    }
    lr.x = 0u; lr.y = 0u; lr.width = lw; lr.height = h;
    rr.x = boundary; rr.y = 0u; rr.width = rw; rr.height = h;
    qwimg_diagnostic_init(&id);
    qwimage_scan_priv_lower_options(session, &io,
                       qwimage_scan_priv_retained_bytes(session) - qwimage_scan_priv_snap_bytes(session->current) + rbytes,
                       aopts.cancel, aopts.cancel_context);
    if (qwimg_crop(&sv, &lv, &lr, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, QWIMAGE_SCAN_STAGE_APPLY, &id, "split crop failed");
        qwimage_scan_priv_free(session, lb); qwimage_scan_priv_free(session, rb);
        qwimage_scan_priv_free(session, ln); qwimage_scan_priv_free(session, rn);
        return es;
    }
    qwimage_scan_priv_lower_options(session, &io,
                       qwimage_scan_priv_retained_bytes(session) - qwimage_scan_priv_snap_bytes(session->current) + lbytes,
                       aopts.cancel, aopts.cancel_context);
    if (qwimg_crop(&sv, &rv, &rr, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, QWIMAGE_SCAN_STAGE_APPLY, &id, "split crop failed");
        qwimage_scan_priv_free(session, lb); qwimage_scan_priv_free(session, rb);
        qwimage_scan_priv_free(session, ln); qwimage_scan_priv_free(session, rn);
        return es;
    }
    if (!qwimage_scan_priv_make_room(session, bytes, 2u)) {
        qwimage_scan_priv_free(session, lb); qwimage_scan_priv_free(session, rb);
        qwimage_scan_priv_free(session, ln); qwimage_scan_priv_free(session, rn);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT, QWIMAGE_SCAN_STAGE_APPLY,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0, 0, 0,
                         qwimage_scan_priv_retained_bytes(session) + bytes,
                         session->opts.max_bytes, 0,
                         "split children cannot fit snapshot budget/retention");
    }
    idl = session->next_id++;
    idr = session->next_id++;
    ln->id = idl; ln->pixels = lb; ln->width = lw; ln->height = h;
    ln->parent = NULL; ln->next = session->snaps; session->snaps = ln;
    rn->id = idr; rn->pixels = rb; rn->width = rw; rn->height = h;
    rn->parent = NULL; rn->next = session->snaps; session->snaps = rn;
    session->snap_count += 2u;
    *out_left_snapshot_id = idl;
    *out_right_snapshot_id = idr;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_APPLY);
}

/* -------------------------------------------------------------- preview --- */

static QwStatus scan_preview_finish(QwImageScanSession *s, const uint8_t *buf,
                                    uint32_t w, uint32_t h, uint32_t max_dim,
                                    QwImagePixels *out, QwImageScanStage stage,
                                    QwImageScanDiagnostic *diag,
                                    const QwImageScanApplyOptions *aopts) {
    QwStatus st;
    st = scan_scale_preview(s, buf, w, h, max_dim, out, stage, diag,
                            qwimage_scan_priv_retained_bytes(s), aopts->cancel,
                            aopts->cancel_context);
    qwimage_scan_priv_free(s, (void *)buf);
    if (st != QW_STATUS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    return qwimage_scan_priv_success(diag, stage);
}

QwStatus qwimage_scan_preview_illumination(
    const QwImageScanSession *session, const QwImageScanIlluminationParams *params,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w=0,h=0;
    QwImageScanSession *s = (QwImageScanSession *)session;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_PREVIEW);
    if (out_preview == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "preview output is NULL");
    memset(out_preview, 0, sizeof(*out_preview));
    if (s == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "session is NULL");
    st = qwimage_scan_priv_apply_opts_resolve(options, &aopts, QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_illum(s, params, &aopts, 0, &buf, &w, &h,
                          QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    return scan_preview_finish(s, buf, w, h, max_dimension, out_preview,
                               QWIMAGE_SCAN_STAGE_PREVIEW, diag, &aopts);
}

QwStatus qwimage_scan_preview_skew(
    const QwImageScanSession *session, const QwImageScanSkew *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w=0,h=0;
    QwImageScanSession *s = (QwImageScanSession *)session;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_PREVIEW);
    if (out_preview == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "preview output is NULL");
    memset(out_preview, 0, sizeof(*out_preview));
    if (s == NULL || detection == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "session/detection is NULL");
    if (!qwimage_scan_priv_struct_ok(detection->struct_size, sizeof(*detection))) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
                         QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE,
                         0, 0, 0, 0, 0, 0, "split detection result size is invalid");
    }
    st = scan_apply_gate_build(s, options, &aopts, detection->state, detection->snapshot_id,
                               1, QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_rotate(s, detection, &aopts, 0, &buf, &w, &h,
                           QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    return scan_preview_finish(s, buf, w, h, max_dimension, out_preview,
                               QWIMAGE_SCAN_STAGE_PREVIEW, diag, &aopts);
}

QwStatus qwimage_scan_preview_crop(
    const QwImageScanSession *session, const QwImageScanCrop *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w=0,h=0;
    QwImageScanSession *s = (QwImageScanSession *)session;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_PREVIEW);
    if (out_preview == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "preview output is NULL");
    memset(out_preview, 0, sizeof(*out_preview));
    if (s == NULL || detection == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "session/detection is NULL");
    st = scan_apply_gate_build(s, options, &aopts, detection->state, detection->snapshot_id,
                               1, QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_crop(s, detection, &aopts, 0, &buf, &w, &h,
                         QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    return scan_preview_finish(s, buf, w, h, max_dimension, out_preview,
                               QWIMAGE_SCAN_STAGE_PREVIEW, diag, &aopts);
}

QwStatus qwimage_scan_preview_perspective(
    const QwImageScanSession *session, const QwImageScanPerspective *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w=0,h=0;
    QwImageScanSession *s = (QwImageScanSession *)session;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_PREVIEW);
    if (out_preview == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "preview output is NULL");
    memset(out_preview, 0, sizeof(*out_preview));
    if (s == NULL || detection == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "session/detection is NULL");
    st = scan_apply_gate_build(s, options, &aopts, detection->state, detection->snapshot_id,
                               1, QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_perspective(s, detection, &aopts, 0, &buf, &w, &h,
                                QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    return scan_preview_finish(s, buf, w, h, max_dimension, out_preview,
                               QWIMAGE_SCAN_STAGE_PREVIEW, diag, &aopts);
}

QwStatus qwimage_scan_preview_dewarp(
    const QwImageScanSession *session, const QwImageScanDewarp *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_preview, QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts; QwStatus st; uint8_t *buf = NULL; uint32_t w=0,h=0;
    QwImageScanSession *s = (QwImageScanSession *)session;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_PREVIEW);
    if (out_preview == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "preview output is NULL");
    memset(out_preview, 0, sizeof(*out_preview));
    if (s == NULL || detection == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "session/detection is NULL");
    st = scan_apply_gate_build(s, options, &aopts, detection->state, detection->snapshot_id,
                               1, QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_build_dewarp(s, detection, &aopts, 0, &buf, &w, &h,
                           QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    return scan_preview_finish(s, buf, w, h, max_dimension, out_preview,
                               QWIMAGE_SCAN_STAGE_PREVIEW, diag, &aopts);
}

QwStatus qwimage_scan_preview_split(
    const QwImageScanSession *session, const QwImageScanSplit *detection,
    uint32_t max_dimension, const QwImageScanApplyOptions *options,
    QwImagePixels *out_left_preview, QwImagePixels *out_right_preview,
    QwImageScanDiagnostic *diag) {
    QwImageScanApplyOptions aopts;
    QwStatus st;
    QwImageScanSession *s = (QwImageScanSession *)session;
    uint32_t w, h, boundary, lw, rw;
    uint32_t plw, plh, prw, prh;
    uint64_t lbytes, rbytes, full_bytes, plbytes, prbytes, peak;
    uint8_t *lb = NULL, *rb = NULL;
    QwiRect lr, rr;
    QwiView sv, lv, rv;
    QwiOptions io;
    QwiDiagnostic id;
    QwImagePixels lp, rp;
    if (!qwimage_scan_priv_diag_ok(diag)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    qwimage_scan_priv_diag_reset(diag, QWIMAGE_SCAN_STAGE_PREVIEW);
    if (out_left_preview == NULL || out_right_preview == NULL) return qwimage_scan_priv_fail(diag,
        QW_STATUS_ERR_INVALID_ARGUMENT, QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE,
        0,0,0,0,0,0, "preview outputs are NULL");
    memset(out_left_preview, 0, sizeof(*out_left_preview));
    memset(out_right_preview, 0, sizeof(*out_right_preview));
    if (s == NULL || detection == NULL) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "session/detection is NULL");
    if (!qwimage_scan_priv_struct_ok(detection->struct_size, sizeof(*detection))) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
                         QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE,
                         0, 0, 0, 0, 0, 0, "split detection result size is invalid");
    }
    st = scan_apply_gate_build(s, options, &aopts, detection->state, detection->snapshot_id,
                               1, QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    w = s->current->width; h = s->current->height;
    if (w < 2u) return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
        QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0, "split needs width >=2");
    if (!isfinite(detection->split_x) || detection->split_x < 0.0 ||
        detection->split_x > (double)w)
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_INVALID_ARGUMENT,
            QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0,0,0,0,
            "split_x is non-finite or outside [0,width]");
    boundary = (uint32_t)floor(detection->split_x + 0.5);
    if (boundary < 1u) boundary = 1u;
    if (boundary >= w) boundary = w - 1u;
    lw = boundary; rw = w - boundary;
    lbytes = (uint64_t)lw * h;
    rbytes = (uint64_t)rw * h;
    full_bytes = lbytes + rbytes;
    st = scan_preview_dimensions(lw, h, max_dimension, &plw, &plh,
                                 QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    st = scan_preview_dimensions(rw, h, max_dimension, &prw, &prh,
                                 QWIMAGE_SCAN_STAGE_PREVIEW, diag);
    if (st != QW_STATUS_OK) return st;
    plbytes = (uint64_t)plw * plh;
    prbytes = (uint64_t)prw * prh;
    /* Allocation-free peak preflight for this read-only preview.  Retained
     * snapshots stay live throughout.  Both halves are live during the left
     * preview; after that lb is freed and rb+lp+rp overlap on the right.  The
     * maximum of those two phases is bounded by retained + both halves +
     * largest preview.  U8 crop/scale need no extra workspace. */
    peak = qwimage_scan_priv_retained_bytes(s) + full_bytes +
           (plbytes > prbytes ? plbytes : prbytes);
    if (peak > (uint64_t)s->opts.max_bytes) {
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_RESOURCE_LIMIT,
                         QWIMAGE_SCAN_STAGE_PREVIEW, QWIMAGE_SCAN_SOURCE_IMAGE,
                         0, 0, 0, peak, (uint64_t)s->opts.max_bytes, 0,
                         "split preview peak bytes exceed session max_bytes");
    }
    lb = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)lbytes);
    rb = (uint8_t *)qwimage_scan_priv_alloc(s, (size_t)rbytes);
    if (lb == NULL || rb == NULL) {
        qwimage_scan_priv_free(s, lb); qwimage_scan_priv_free(s, rb);
        return qwimage_scan_priv_fail(diag, QW_STATUS_ERR_OUT_OF_MEMORY, QWIMAGE_SCAN_STAGE_PREVIEW,
                         QWIMAGE_SCAN_SOURCE_IMAGE, 0,0,0, full_bytes, 0,0,
                         "split preview allocation failed");
    }
    if (qwimage_scan_priv_view_snap(s->current, &sv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(lb, lw, h, &lv) != QW_STATUS_OK ||
        qwimage_scan_priv_view_buf(rb, rw, h, &rv) != QW_STATUS_OK) {
        qwimage_scan_priv_free(s, lb); qwimage_scan_priv_free(s, rb);
        return QW_STATUS_ERR_INTERNAL;
    }
    lr.x = 0u; lr.y = 0u; lr.width = lw; lr.height = h;
    rr.x = boundary; rr.y = 0u; rr.width = rw; rr.height = h;
    qwimg_diagnostic_init(&id);
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current) + rbytes,
                       aopts.cancel, aopts.cancel_context);
    if (qwimg_crop(&sv, &lv, &lr, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, QWIMAGE_SCAN_STAGE_PREVIEW, &id, "split preview crop failed");
        qwimage_scan_priv_free(s, lb); qwimage_scan_priv_free(s, rb); return es;
    }
    qwimage_scan_priv_lower_options(s, &io,
                       qwimage_scan_priv_retained_bytes(s) - qwimage_scan_priv_snap_bytes(s->current) + lbytes,
                       aopts.cancel, aopts.cancel_context);
    if (qwimg_crop(&sv, &rv, &rr, &io, &id) != QWI_OK) {
        QwStatus es = qwimage_scan_priv_from_qwi(diag, QWIMAGE_SCAN_STAGE_PREVIEW, &id, "split preview crop failed");
        qwimage_scan_priv_free(s, lb); qwimage_scan_priv_free(s, rb); return es;
    }
    memset(&lp, 0, sizeof(lp)); memset(&rp, 0, sizeof(rp));
    st = scan_scale_preview(s, lb, lw, h, max_dimension, &lp, QWIMAGE_SCAN_STAGE_PREVIEW,
                            diag, qwimage_scan_priv_retained_bytes(s) + rbytes,
                            aopts.cancel, aopts.cancel_context);
    qwimage_scan_priv_free(s, lb);
    if (st != QW_STATUS_OK) { qwimage_scan_priv_free(s, rb); return st; }
    st = scan_scale_preview(s, rb, rw, h, max_dimension, &rp, QWIMAGE_SCAN_STAGE_PREVIEW,
                            diag, qwimage_scan_priv_retained_bytes(s) + lbytes,
                            aopts.cancel, aopts.cancel_context);
    qwimage_scan_priv_free(s, rb);
    if (st != QW_STATUS_OK) { qwimage_pixels_release(&lp); return st; }
    *out_left_preview = lp; *out_right_preview = rp;
    return qwimage_scan_priv_success(diag, QWIMAGE_SCAN_STAGE_PREVIEW);
}
