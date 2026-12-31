/* Public Image scan-session tests (Vision backend).  Only installed public
 * headers are included: no private processing/image_processing.h API. */
#include "quirewise/image/scan.h"
#include "quirewise/image/pixels.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_IMAGE_SCAN_DATA_DIR
#define QUIREWISE_IMAGE_SCAN_DATA_DIR ""
#endif

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg)                                                     \
    do {                                                                     \
        ++checks;                                                            \
        if (!(cond)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg);    \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

static void set_pixels(QwImagePixels *p, uint8_t *data, uint32_t w, uint32_t h) {
    memset(p, 0, sizeof(*p));
    p->pixels = data; p->size = (size_t)w * h; p->stride = w;
    p->width = w; p->height = h; p->format = QWIMAGE_PIXEL_GRAY8;
}

typedef struct CancelState { int calls; int at; } CancelState;
static int cancel_cb(void *ctx) {
    CancelState *s = (CancelState *)ctx;
    s->calls++;
    return s->at > 0 && s->calls >= s->at;
}

typedef struct AllocState { int calls; int fail_at; } AllocState;
static void *alloc_cb(void *user, size_t bytes) {
    AllocState *s = (AllocState *)user;
    s->calls++;
    if (s->fail_at > 0 && s->calls >= s->fail_at) return NULL;
    return malloc(bytes);
}
static void free_cb(void *user, void *ptr) { (void)user; free(ptr); }

/* Custom allocator that also tracks the requested-byte high-water mark. */
typedef union PeakHeader {
    size_t bytes;
    max_align_t align;
} PeakHeader;
typedef struct PeakAllocState { size_t live, peak; int calls; } PeakAllocState;
static void *peak_alloc_cb(void *user, size_t bytes) {
    PeakAllocState *s = (PeakAllocState *)user;
    PeakHeader *h = (PeakHeader *)malloc(sizeof(PeakHeader) + bytes);
    if (h == NULL) return NULL;
    h->bytes = bytes;
    s->live += bytes;
    if (s->live > s->peak) s->peak = s->live;
    s->calls++;
    return (void *)(h + 1);
}
static void peak_free_cb(void *user, void *ptr) {
    PeakAllocState *s = (PeakAllocState *)user;
    PeakHeader *h;
    if (ptr == NULL) return;
    h = ((PeakHeader *)ptr) - 1;
    if (s->live >= h->bytes) s->live -= h->bytes; else s->live = 0;
    free(h);
}

static QwStatus make_session_pixels(QwImageScanSession **out, uint8_t *pixels,
                                    uint32_t w, uint32_t h,
                                    const QwImageScanOptions *opts);

/* 32x32 source -> illumination id2 -> illumination id3 -> undo to id2.
 * At this point id3 is an inactive branch eligible for eviction. */
static QwStatus make_evictable_session(QwImageScanSession **out, uint8_t *img,
                                       uint32_t max_snapshots, size_t max_bytes) {
    QwImageScanOptions o;
    QwImageScanDiagnostic d;
    QwImageScanIlluminationParams ip;
    QwImageScanApplyOptions aopts;
    QwImageScanSession *s = NULL;
    uint64_t id = 0;
    QwStatus st;
    qwimage_scan_options_init(&o);
    o.max_snapshots = max_snapshots;
    o.max_bytes = max_bytes;
    qwimage_scan_diagnostic_init(&d);
    qwimage_scan_illumination_params_init(&ip);
    qwimage_scan_apply_options_init(&aopts);
    st = make_session_pixels(&s, img, 32u, 32u, &o);
    if (st == QW_STATUS_OK)
        st = qwimage_scan_apply_illumination(s, &ip, &aopts, &id, &d);
    if (st == QW_STATUS_OK)
        st = qwimage_scan_apply_illumination(s, &ip, &aopts, &id, &d);
    if (st == QW_STATUS_OK)
        st = qwimage_scan_session_undo(s, NULL, &d);
    if (st != QW_STATUS_OK) {
        qwimage_scan_session_release(s);
        s = NULL;
    }
    *out = s;
    return st;
}

static uint8_t *read_file(const char *name, size_t *out_size) {
    char path[1024]; FILE *f; long len; uint8_t *b;
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_SCAN_DATA_DIR, name);
    f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0L, SEEK_END); len = ftell(f); fseek(f, 0L, SEEK_SET);
    if (len <= 0) { fclose(f); return NULL; }
    b = (uint8_t *)malloc((size_t)len);
    if (!b || fread(b, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
    fclose(f); *out_size = (size_t)len; return b;
}

static QwStatus make_session_pixels(QwImageScanSession **out, uint8_t *pixels,
                                    uint32_t w, uint32_t h,
                                    const QwImageScanOptions *opts) {
    QwImagePixels p;
    QwImageScanDiagnostic d;
    qwimage_scan_diagnostic_init(&d);
    set_pixels(&p, pixels, w, h);
    return qwimage_scan_session_create_from_pixels(&p, opts, out, &d);
}

static void test_lifecycle_crop(void) {
    uint8_t img[32 * 32], copy[32 * 32];
    uint32_t x, y;
    QwImageScanSession *s = NULL;
    QwImageScanDiagnostic d;
    QwImageScanCropParams cp;
    QwImageScanCrop det;
    QwImageScanApplyOptions aopts;
    QwImageScanCallOptions copts;
    QwImageScanDetectOptions dopts;
    QwImagePixels got, prev;
    uint64_t id = 0;
    qwimage_scan_diagnostic_init(&d);
    for (y = 0; y < 32u; ++y)
        for (x = 0; x < 32u; ++x)
            img[y * 32u + x] = (x >= 8u && x < 24u && y >= 8u && y < 24u) ? 0u : 255u;
    memcpy(copy, img, sizeof(img));
    CHECK(qwimage_scan_abi_version() == 1u, "scan ABI 1");
    {
        QwImageScanOptions oo;
        qwimage_scan_options_init(&oo);
        CHECK(oo.max_snapshots == 8u && oo.max_pixels == QWIMAGE_SCAN_MAX_PIXELS &&
                  oo.max_bytes == QWIMAGE_SCAN_DEFAULT_MAX_BYTES,
              "scan option defaults");
    }
    CHECK(make_session_pixels(&s, img, 32u, 32u, NULL) == QW_STATUS_OK &&
              s != NULL, "create from pixels");
    CHECK(qwimage_scan_session_current_id(s) == 1u &&
              qwimage_scan_session_snapshot_count(s) == 1u &&
              !qwimage_scan_session_can_undo(s), "initial snapshot state");
    CHECK(memcmp(img, copy, sizeof(img)) == 0, "source bytes unchanged");
    memset(&got, 0, sizeof(got));
    CHECK(qwimage_scan_session_snapshot_copy(s, 1u, &got, NULL, &d) == QW_STATUS_OK &&
              got.width == 32u && got.height == 32u &&
              got.format == QWIMAGE_PIXEL_GRAY8 &&
              memcmp(got.pixels, img, sizeof(img)) == 0, "snapshot 1 copy");
    qwimage_pixels_release(&got);
    CHECK(qwimage_scan_session_original_encoded_copy(s, (void **)&got.pixels,
              &got.size, NULL, &d) == QW_STATUS_ERR_UNSUPPORTED &&
              got.pixels == NULL && got.size == 0u, "pixels session has no encoded original");

    qwimage_scan_crop_params_init(&cp);
    cp.padding = 2u;
    qwimage_scan_detect_options_init(&dopts);
    memset(&det, 0, sizeof(det));
    CHECK(qwimage_scan_detect_crop(s, &cp, &dopts, &det, &d) == QW_STATUS_OK &&
              det.struct_size == sizeof(det) &&
              det.state == QWIMAGE_SCAN_DETECTION_FOUND &&
              det.snapshot_id == 1u && det.x == 6u && det.y == 6u &&
              det.width == 20u && det.height == 20u, "detect crop old ROI");
    CHECK(qwimage_scan_session_current_id(s) == 1u, "detect does not change current");
    memset(&got, 0, sizeof(got));
    qwimage_scan_apply_options_init(&aopts);
    CHECK(qwimage_scan_preview_crop(s, &det, 10u, &aopts, &got, &d) == QW_STATUS_OK &&
              got.width == 10u && got.height == 10u, "crop preview 10x10");
    CHECK(qwimage_scan_session_current_id(s) == 1u &&
              qwimage_scan_session_snapshot_count(s) == 1u, "preview does not publish");
    qwimage_pixels_release(&got);

    CHECK(qwimage_scan_apply_crop(s, &det, &aopts, &id, &d) == QW_STATUS_OK &&
              id == 2u && qwimage_scan_session_current_id(s) == 2u &&
              qwimage_scan_session_snapshot_count(s) == 2u &&
              qwimage_scan_session_can_undo(s), "apply crop new snapshot");
    memset(&got, 0, sizeof(got));
    CHECK(qwimage_scan_session_snapshot_copy(s, 2u, &got, NULL, &d) == QW_STATUS_OK &&
              got.width == 20u && got.height == 20u, "new snapshot copy");
    qwimage_pixels_release(&got);
    memset(&prev, 0, sizeof(prev));
    CHECK(qwimage_scan_session_snapshot_copy(s, 1u, &prev, NULL, &d) == QW_STATUS_OK &&
              prev.width == 32u && memcmp(prev.pixels, img, sizeof(img)) == 0,
          "old snapshot immutable");
    qwimage_pixels_release(&prev);
    qwimage_scan_apply_crop(s, &det, &aopts, &id, &d);
    CHECK(id == 0u && qwimage_scan_session_current_id(s) == 2u, "stale detection rejected");
    qwimage_scan_call_options_init(&copts);
    CHECK(qwimage_scan_session_undo(s, &copts, &d) == QW_STATUS_OK &&
              qwimage_scan_session_current_id(s) == 1u &&
              !qwimage_scan_session_can_undo(s), "undo to original");
    CHECK(qwimage_scan_session_undo(s, &copts, &d) == QW_STATUS_ERR_INVALID_ARGUMENT &&
              qwimage_scan_session_current_id(s) == 1u, "undo at original rejected");
    CHECK(qwimage_scan_session_reset(s, &copts, &d) == QW_STATUS_OK &&
              qwimage_scan_session_current_id(s) == 1u, "reset");
    /* weak detection gate */
    det.state = QWIMAGE_SCAN_DETECTION_LOW_CONFIDENCE;
    id = 99u;
    CHECK(qwimage_scan_apply_crop(s, &det, &aopts, &id, &d) == QW_STATUS_ERR_INVALID_ARGUMENT &&
              id == 0u && qwimage_scan_session_current_id(s) == 1u,
          "weak detection requires confirmation");
    aopts.confirm_weak_detection = 1;
    CHECK(qwimage_scan_apply_crop(s, &det, &aopts, &id, &d) == QW_STATUS_OK &&
              id != 0u, "weak detection explicit confirmation");
    qwimage_scan_session_release(s);
}

static void test_encoded_illumination_budget(void) {
    size_t fsize = 0; uint8_t *fb = read_file("png_gray4_24x16.png", &fsize);
    QwImageScanSession *s = NULL;
    QwImageScanDiagnostic d;
    QwImagePixels got;
    void *orig = NULL; size_t orig_size = 0;
    qwimage_scan_diagnostic_init(&d);
    if (fb != NULL) {
        CHECK(qwimage_scan_session_create_from_encoded(fb, fsize, NULL, &s, &d) ==
                  QW_STATUS_OK && s != NULL, "create from encoded GRAY8");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 1u, &got, NULL, &d) == QW_STATUS_OK &&
                  got.width == 24u && got.height == 16u &&
                  got.format == QWIMAGE_PIXEL_GRAY8, "encoded decoded snapshot dims");
        qwimage_pixels_release(&got);
        CHECK(qwimage_scan_session_original_encoded_copy(s, &orig, &orig_size,
                  NULL, &d) == QW_STATUS_OK && orig_size == fsize &&
                  memcmp(orig, fb, fsize) == 0, "original encoded copy");
        qwimage_pixels_buffer_release(orig);
        qwimage_scan_session_release(s);
        s = NULL;
        free(fb);
    } else {
        CHECK(0, "GRAY8 PNG fixture unavailable");
    }

    {
        uint8_t img[64];
        QwImageScanSession *ss = NULL;
        QwImageScanIlluminationParams ip;
        QwImageScanApplyOptions aopts;
        uint64_t id = 0;
        uint32_t i;
        memset(img, 64, sizeof(img));
        CHECK(make_session_pixels(&ss, img, 8u, 8u, NULL) == QW_STATUS_OK,
              "illum session");
        qwimage_scan_illumination_params_init(&ip);
        qwimage_scan_apply_options_init(&aopts);
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_preview_illumination(ss, &ip, 4u, &aopts, &got, &d) ==
                  QW_STATUS_OK && got.width == 4u && got.height == 4u &&
                  got.pixels[0] == 102u, "illumination preview");
        qwimage_pixels_release(&got);
        CHECK(qwimage_scan_session_current_id(ss) == 1u, "illumination preview no publish");
        CHECK(qwimage_scan_apply_illumination(ss, &ip, &aopts, &id, &d) == QW_STATUS_OK &&
                  id == 2u, "illumination apply");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(ss, 2u, &got, NULL, &d) == QW_STATUS_OK,
              "illum snapshot copy");
        for (i = 0; i < 64u; ++i) if (got.pixels[i] != 102u) break;
        CHECK(i == 64u, "illumination old 64->102");
        qwimage_pixels_release(&got);
        qwimage_scan_session_release(ss);
    }
    {
        uint8_t img[32 * 32];
        QwImageScanOptions o;
        QwImageScanSession *bs = NULL;
        QwImageScanIlluminationParams ip;
        QwImageScanApplyOptions aopts;
        uint64_t id = 0;
        memset(img, 200, sizeof(img));
        qwimage_scan_options_init(&o);
        o.max_bytes = 2050u; /* source+dst+3-byte flatten workspace is 2051 */
        CHECK(make_session_pixels(&bs, img, 32u, 32u, &o) == QW_STATUS_OK, "budget session");
        qwimage_scan_illumination_params_init(&ip);
        qwimage_scan_apply_options_init(&aopts);
        CHECK(qwimage_scan_apply_illumination(bs, &ip, &aopts, &id, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && id == 0u &&
                  qwimage_scan_session_current_id(bs) == 1u, "budget one byte short");
        qwimage_scan_session_release(bs);
        bs = NULL;
        o.max_bytes = 2051u;
        o.max_snapshots = 2u;
        CHECK(make_session_pixels(&bs, img, 32u, 32u, &o) == QW_STATUS_OK, "budget exact session");
        CHECK(qwimage_scan_apply_illumination(bs, &ip, &aopts, &id, &d) == QW_STATUS_OK &&
                  id == 2u, "budget exact succeeds");
        CHECK(qwimage_scan_apply_illumination(bs, &ip, &aopts, &id, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && id == 0u &&
                  qwimage_scan_session_current_id(bs) == 2u, "max_snapshots 2 second apply rejected");
        qwimage_scan_session_release(bs);
        bs = NULL;
        o.max_bytes = 1000000u; o.max_snapshots = 2u;
        CHECK(make_session_pixels(&bs, img, 8u, 8u, &o) == QW_STATUS_OK,
              "snapshot quota session");
        CHECK(qwimage_scan_apply_illumination(bs, &ip, &aopts, &id, &d) == QW_STATUS_OK &&
                  id == 2u, "snapshot quota first apply");
        CHECK(qwimage_scan_apply_illumination(bs, &ip, &aopts, &id, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && id == 0u &&
                  qwimage_scan_session_current_id(bs) == 2u &&
                  qwimage_scan_session_snapshot_count(bs) == 2u,
              "snapshot quota second apply rejected without eviction");
        qwimage_scan_session_release(bs);
    }
    {
        size_t n = (size_t)5000u * 4000u;
        uint8_t *big = (uint8_t *)malloc(n);
        QwImageScanSession *bs = NULL;
        QwImageScanIlluminationParams ip;
        QwImageScanApplyOptions aopts;
        uint64_t id = 0;
        CHECK(big != NULL, "20M source allocation");
        if (big != NULL) {
            memset(big, 200, n);
            CHECK(make_session_pixels(&bs, big, 5000u, 4000u, NULL) == QW_STATUS_OK,
                  "20M create");
            qwimage_scan_illumination_params_init(&ip);
            qwimage_scan_apply_options_init(&aopts);
            CHECK(qwimage_scan_apply_illumination(bs, &ip, &aopts, &id, &d) == QW_STATUS_OK &&
                      id == 2u && qwimage_scan_session_current_id(bs) == 2u,
                  "20M source one apply under defaults");
            qwimage_scan_session_release(bs);
            free(big);
        }
    }
}

static void test_split_boundaries_and_alloc_failure(void) {
    struct SplitCase { uint32_t w, h; double sx; uint32_t left; };
    static const struct SplitCase cases[] = {
        {2u, 2u, 0.0, 1u}, {2u, 2u, 2.0, 1u}, {3u, 2u, 0.5, 1u},
        {3u, 2u, 1.49, 1u}, {3u, 2u, 1.5, 2u}, {3u, 2u, 2.5, 2u},
        {3u, 2u, 0.0, 1u}, {3u, 2u, 3.0, 2u}, {16u, 8u, 8.0, 8u}};
    size_t ci;
    for (ci = 0; ci < sizeof(cases) / sizeof(cases[0]); ++ci) {
        uint8_t img[16 * 8], before[16 * 8];
        QwImageScanSession *s = NULL;
        QwImageScanSplit det;
        QwImageScanApplyOptions aopts;
        QwImageScanDiagnostic d;
        QwImagePixels lp, rp;
        uint64_t lid = 0, rid = 0;
        uint32_t x, y;
        qwimage_scan_diagnostic_init(&d);
        for (y = 0; y < cases[ci].h; ++y)
            for (x = 0; x < cases[ci].w; ++x)
                img[y * cases[ci].w + x] = x < cases[ci].w / 2u ? 255u : 0u;
        memcpy(before, img, sizeof(img));
        CHECK(make_session_pixels(&s, img, cases[ci].w, cases[ci].h, NULL) == QW_STATUS_OK,
              "split session");
        memset(&det, 0, sizeof(det));
        det.struct_size = sizeof(det);
        det.state = QWIMAGE_SCAN_DETECTION_FOUND;
        det.snapshot_id = 1u;
        det.split_x = cases[ci].sx;
        qwimage_scan_apply_options_init(&aopts);
        CHECK(qwimage_scan_apply_split(s, &det, &aopts, &lid, &rid, &d) == QW_STATUS_OK &&
                  lid != 0u && rid != 0u &&
                  qwimage_scan_session_current_id(s) == 1u &&
                  qwimage_scan_session_snapshot_count(s) == 3u,
              "split all-or-nothing children");
        memset(&lp, 0, sizeof(lp)); memset(&rp, 0, sizeof(rp));
        CHECK(qwimage_scan_session_snapshot_copy(s, lid, &lp, NULL, &d) == QW_STATUS_OK &&
                  lp.width > 0u, "left snapshot readable");
        CHECK(qwimage_scan_session_snapshot_copy(s, rid, &rp, NULL, &d) == QW_STATUS_OK &&
                  lp.width == cases[ci].left &&
                  rp.width == cases[ci].w - cases[ci].left &&
                  lp.height == cases[ci].h && rp.height == cases[ci].h,
              "split boundary rounding");
        qwimage_pixels_release(&lp); qwimage_pixels_release(&rp);
        CHECK(memcmp(img, before, sizeof(img)) == 0, "split source unchanged");
        qwimage_scan_session_release(s);
    }
    {
        uint8_t img[16 * 8];
        AllocState astate;
        QwImageScanOptions o;
        QwImageScanSession *s = NULL;
        QwImageScanSplit det;
        QwImageScanApplyOptions aopts;
        QwImageScanDiagnostic d;
        uint64_t lid = 1u, rid = 1u;
        memset(img, 128, sizeof(img));
        astate.calls = 0; astate.fail_at = 4; /* create uses alloc 1,2; split fails at rb (4) */
        qwimage_scan_options_init(&o);
        o.alloc = alloc_cb; o.free_fn = free_cb; o.allocator_user = &astate;
        qwimage_scan_diagnostic_init(&d);
        CHECK(make_session_pixels(&s, img, 16u, 8u, &o) == QW_STATUS_OK,
              "allocator create split session");
        memset(&det, 0, sizeof(det));
        det.struct_size = sizeof(det); det.state = QWIMAGE_SCAN_DETECTION_FOUND;
        det.snapshot_id = 1u; det.split_x = 8.0;
        qwimage_scan_apply_options_init(&aopts);
        CHECK(qwimage_scan_apply_split(s, &det, &aopts, &lid, &rid, &d) ==
                  QW_STATUS_ERR_OUT_OF_MEMORY && lid == 0u && rid == 0u &&
                  qwimage_scan_session_current_id(s) == 1u &&
                  qwimage_scan_session_snapshot_count(s) == 1u,
              "split second allocation failure all-or-nothing");
        qwimage_scan_session_release(s);
    }
    {
        uint8_t img[16 * 8];
        QwImageScanSession *s = NULL;
        QwImageScanSplit sp;
        QwImageScanCrop crop;
        QwImageScanApplyOptions aopts;
        QwImageScanDiagnostic d;
        uint64_t lid = 7u, rid = 7u, id = 7u;
        memset(img, 255, sizeof(img));
        qwimage_scan_diagnostic_init(&d);
        CHECK(make_session_pixels(&s, img, 16u, 8u, NULL) == QW_STATUS_OK, "blank session");
        memset(&sp, 0, sizeof(sp));
        sp.struct_size = sizeof(sp); sp.state = QWIMAGE_SCAN_DETECTION_NONE;
        sp.snapshot_id = 1u;
        qwimage_scan_apply_options_init(&aopts);
        CHECK(qwimage_scan_apply_split(s, &sp, &aopts, &lid, &rid, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && lid == 0u && rid == 0u &&
                  qwimage_scan_session_snapshot_count(s) == 1u &&
                  qwimage_scan_session_current_id(s) == 1u,
              "NONE split rejected without mutation");
        memset(&crop, 0, sizeof(crop));
        crop.struct_size = sizeof(crop); crop.state = QWIMAGE_SCAN_DETECTION_NONE;
        crop.snapshot_id = 1u;
        CHECK(qwimage_scan_apply_crop(s, &crop, &aopts, &id, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && id == 0u &&
                  qwimage_scan_session_snapshot_count(s) == 1u,
              "NONE crop rejected without mutation");
        qwimage_scan_session_release(s);
    }
}

static void test_evictable_branch_budget(void) {
    uint8_t img[32 * 32];
    QwImageScanDiagnostic d;
    QwImageScanIlluminationParams ip;
    QwImageScanApplyOptions aopts;
    QwImagePixels got;
    QwImageScanSplit det;
    uint64_t id = 0, lid = 0, rid = 0;
    memset(img, 200, sizeof(img));
    qwimage_scan_diagnostic_init(&d);
    qwimage_scan_illumination_params_init(&ip);
    qwimage_scan_apply_options_init(&aopts);

    /* F1 single apply: byte-only pressure, oldest inactive branch id3 goes. */
    {
        QwImageScanSession *s = NULL;
        CHECK(make_evictable_session(&s, img, 8u, 3500u) == QW_STATUS_OK,
              "evict single apply setup");
        CHECK(qwimage_scan_session_snapshot_count(s) == 3u &&
                  qwimage_scan_session_current_id(s) == 2u,
              "evict single apply branch state");
        id = 99u;
        CHECK(qwimage_scan_apply_illumination(s, &ip, &aopts, &id, &d) ==
                  QW_STATUS_OK && id == 4u &&
                  qwimage_scan_session_current_id(s) == 4u &&
                  qwimage_scan_session_snapshot_count(s) == 3u,
              "single apply evicts inactive branch under byte pressure");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 3u, &got, NULL, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && got.pixels == NULL,
              "single apply evicted oldest inactive branch id3");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 1u, &got, NULL, &d) ==
                  QW_STATUS_OK && got.width == 32u,
              "original retained after byte eviction");
        qwimage_pixels_release(&got);
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 2u, &got, NULL, &d) ==
                  QW_STATUS_OK && got.width == 32u,
              "current ancestor retained after byte eviction");
        qwimage_pixels_release(&got);
        CHECK(qwimage_scan_session_can_undo(s), "new apply remains undoable");
        qwimage_scan_session_release(s);
    }

    /* Byte and snapshot quota both force the same inactive-branch eviction. */
    {
        QwImageScanSession *s = NULL;
        CHECK(make_evictable_session(&s, img, 3u, 3500u) == QW_STATUS_OK,
              "evict quota+byte setup");
        id = 99u;
        CHECK(qwimage_scan_apply_illumination(s, &ip, &aopts, &id, &d) ==
                  QW_STATUS_OK && id == 4u &&
                  qwimage_scan_session_current_id(s) == 4u &&
                  qwimage_scan_session_snapshot_count(s) == 3u,
              "single apply evicts for byte and snapshot quota together");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 3u, &got, NULL, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && got.pixels == NULL,
              "quota+byte apply evicted inactive id3");
        qwimage_scan_session_release(s);
    }

    /* F1 split: byte pressure, both child ids reserved from next_id. */
    memset(&det, 0, sizeof(det));
    det.struct_size = sizeof(det);
    det.state = QWIMAGE_SCAN_DETECTION_FOUND;
    det.snapshot_id = 2u;
    det.split_x = 16.0;
    {
        QwImageScanSession *s = NULL;
        QwImagePixels lp, rp;
        CHECK(make_evictable_session(&s, img, 8u, 3500u) == QW_STATUS_OK,
              "evict split setup");
        lid = 7u; rid = 7u;
        CHECK(qwimage_scan_apply_split(s, &det, &aopts, &lid, &rid, &d) ==
                  QW_STATUS_OK && lid == 4u && rid == 5u &&
                  qwimage_scan_session_current_id(s) == 2u &&
                  qwimage_scan_session_snapshot_count(s) == 4u,
              "split evicts inactive branch under byte pressure");
        memset(&lp, 0, sizeof(lp)); memset(&rp, 0, sizeof(rp));
        CHECK(qwimage_scan_session_snapshot_copy(s, lid, &lp, NULL, &d) ==
                  QW_STATUS_OK && lp.width == 16u && lp.height == 32u,
              "split left child readable after eviction");
        CHECK(qwimage_scan_session_snapshot_copy(s, rid, &rp, NULL, &d) ==
                  QW_STATUS_OK && rp.width == 16u && rp.height == 32u,
              "split right child readable after eviction");
        qwimage_pixels_release(&lp); qwimage_pixels_release(&rp);
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 3u, &got, NULL, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && got.pixels == NULL,
              "split evicted inactive branch id3");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 1u, &got, NULL, &d) ==
                  QW_STATUS_OK && got.width == 32u,
              "split keeps original snapshot");
        qwimage_pixels_release(&got);
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 2u, &got, NULL, &d) ==
                  QW_STATUS_OK && got.width == 32u,
              "split keeps current ancestor snapshot");
        qwimage_pixels_release(&got);
        qwimage_scan_session_release(s);
    }

    /* Split where both quota (+2 children) and bytes need the same eviction. */
    {
        QwImageScanSession *s = NULL;
        CHECK(make_evictable_session(&s, img, 4u, 3500u) == QW_STATUS_OK,
              "evict split quota+byte setup");
        lid = 7u; rid = 7u;
        CHECK(qwimage_scan_apply_split(s, &det, &aopts, &lid, &rid, &d) ==
                  QW_STATUS_OK && lid == 4u && rid == 5u &&
                  qwimage_scan_session_current_id(s) == 2u &&
                  qwimage_scan_session_snapshot_count(s) == 4u,
              "split evicts for quota and bytes together");
        qwimage_scan_session_release(s);
    }

    /* Quota cannot fit the two split children even after evicting id3: no
     * eviction may happen and no child id may be published. */
    {
        QwImageScanSession *s = NULL;
        CHECK(make_evictable_session(&s, img, 3u, 1000000u) == QW_STATUS_OK,
              "split quota-only setup");
        lid = 7u; rid = 7u;
        CHECK(qwimage_scan_apply_split(s, &det, &aopts, &lid, &rid, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && lid == 0u && rid == 0u &&
                  qwimage_scan_session_current_id(s) == 2u &&
                  qwimage_scan_session_snapshot_count(s) == 3u,
              "split quota failure keeps history unchanged");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 3u, &got, NULL, &d) ==
                  QW_STATUS_OK && got.width == 32u,
              "split quota failure did not evict inactive id3");
        qwimage_pixels_release(&got);
        qwimage_scan_session_release(s);
    }

    /* Evicting every eligible branch is still not enough: fail without
     * evicting; an inactive 16x16 crop branch remains retained. */
    {
        uint8_t limg[32 * 32];
        QwImageScanOptions o;
        QwImageScanSession *s = NULL;
        QwImageScanCrop crop;
        QwImageScanCallOptions co;
        QwImagePixels lgot;
        uint64_t cid = 0, iid = 99u;
        memset(limg, 200, sizeof(limg));
        qwimage_scan_options_init(&o);
        o.max_bytes = 2047u;
        CHECK(make_session_pixels(&s, limg, 32u, 32u, &o) == QW_STATUS_OK,
              "post-eviction insufficient setup create");
        memset(&crop, 0, sizeof(crop));
        crop.struct_size = sizeof(crop);
        crop.state = QWIMAGE_SCAN_DETECTION_FOUND;
        crop.snapshot_id = 1u;
        crop.width = 16u; crop.height = 16u;
        CHECK(qwimage_scan_apply_crop(s, &crop, &aopts, &cid, &d) == QW_STATUS_OK &&
                  cid == 2u && qwimage_scan_session_snapshot_count(s) == 2u,
              "post-eviction insufficient setup inactive crop branch");
        qwimage_scan_call_options_init(&co);
        CHECK(qwimage_scan_session_undo(s, &co, &d) == QW_STATUS_OK &&
                  qwimage_scan_session_current_id(s) == 1u,
              "post-eviction insufficient setup undo");
        iid = 99u;
        CHECK(qwimage_scan_apply_illumination(s, &ip, &aopts, &iid, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && iid == 0u &&
                  qwimage_scan_session_current_id(s) == 1u &&
                  qwimage_scan_session_snapshot_count(s) == 2u &&
                  d.required_bytes == 2304u && d.limit_bytes == 2047u,
              "failed byte admission after eviction leaves history unchanged");
        memset(&lgot, 0, sizeof(lgot));
        CHECK(qwimage_scan_session_snapshot_copy(s, 2u, &lgot, NULL, &d) ==
                  QW_STATUS_OK && lgot.width == 16u,
              "post-eviction insufficient keeps inactive crop branch");
        qwimage_pixels_release(&lgot);
        qwimage_scan_session_release(s);
    }

    /* Previews are read-only and cannot borrow evictable inactive bytes. */
    {
        QwImageScanSession *s = NULL;
        QwImagePixels pv;
        CHECK(make_evictable_session(&s, img, 8u, 3500u) == QW_STATUS_OK,
              "preview no-evict setup");
        memset(&pv, 0, sizeof(pv));
        CHECK(qwimage_scan_preview_illumination(s, &ip, 0u, &aopts, &pv, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && pv.pixels == NULL &&
                  qwimage_scan_session_current_id(s) == 2u &&
                  qwimage_scan_session_snapshot_count(s) == 3u,
              "preview rejects without evicting inactive branch");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 3u, &got, NULL, &d) ==
                  QW_STATUS_OK && got.width == 32u,
              "preview rejection keeps inactive branch");
        qwimage_pixels_release(&got);
        qwimage_scan_session_release(s);
    }

    /* A pre-cancelled apply must not perform admission eviction. */
    {
        QwImageScanSession *s = NULL;
        QwImageScanApplyOptions ca;
        CancelState cs;
        CHECK(make_evictable_session(&s, img, 8u, 3500u) == QW_STATUS_OK,
              "pre-cancel evict setup");
        qwimage_scan_apply_options_init(&ca);
        cs.calls = 0; cs.at = 1;
        ca.cancel = cancel_cb; ca.cancel_context = &cs;
        id = 99u;
        CHECK(qwimage_scan_apply_illumination(s, &ip, &ca, &id, &d) ==
                  QW_STATUS_ERR_CANCELLED && id == 0u && cs.calls == 1 &&
                  qwimage_scan_session_current_id(s) == 2u &&
                  qwimage_scan_session_snapshot_count(s) == 3u,
              "pre-cancelled apply does not evict inactive branch");
        memset(&got, 0, sizeof(got));
        CHECK(qwimage_scan_session_snapshot_copy(s, 3u, &got, NULL, &d) ==
                  QW_STATUS_OK && got.width == 32u,
              "pre-cancel keeps inactive branch");
        qwimage_pixels_release(&got);
        qwimage_scan_session_release(s);
    }
}

static void test_preview_split_peak_budget(void) {
    uint8_t img[32 * 32];
    QwImageScanDiagnostic d;
    QwImageScanSplit det;
    QwImageScanApplyOptions aopts;
    QwImagePixels lp, rp;
    memset(img, 200, sizeof(img));
    qwimage_scan_diagnostic_init(&d);
    qwimage_scan_apply_options_init(&aopts);
    memset(&det, 0, sizeof(det));
    det.struct_size = sizeof(det);
    det.state = QWIMAGE_SCAN_DETECTION_FOUND;
    det.snapshot_id = 1u;
    det.split_x = 16.0;

    /* F2 failure path: retained 1024 + halves 1024 + preview 128 = 2176 >
     * 1500.  No temporary allocation may occur. */
    {
        PeakAllocState as;
        QwImageScanOptions o;
        QwImageScanSession *s = NULL;
        size_t base_peak, base_live;
        int base_calls;
        memset(&as, 0, sizeof(as));
        qwimage_scan_options_init(&o);
        o.max_bytes = 1500u;
        o.alloc = peak_alloc_cb; o.free_fn = peak_free_cb;
        o.allocator_user = &as;
        CHECK(make_session_pixels(&s, img, 32u, 32u, &o) == QW_STATUS_OK,
              "preview peak failure setup");
        base_peak = as.peak; base_live = as.live; base_calls = as.calls;
        CHECK(base_peak <= o.max_bytes && base_live == base_peak,
              "preview peak failure create stays inside budget");
        memset(&lp, 0, sizeof(lp)); memset(&rp, 0, sizeof(rp));
        CHECK(qwimage_scan_preview_split(s, &det, 16u, &aopts, &lp, &rp, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT &&
                  lp.pixels == NULL && rp.pixels == NULL &&
                  qwimage_scan_session_current_id(s) == 1u &&
                  qwimage_scan_session_snapshot_count(s) == 1u,
              "preview_split rejects oversized peak before allocation");
        CHECK(as.calls == base_calls && as.peak == base_peak &&
                  as.live == base_live && as.peak <= o.max_bytes,
              "preview_split failure makes no allocator calls above budget");
        CHECK(d.required_bytes == 2176u && d.limit_bytes == 1500u,
              "preview_split failure diagnostic reports full peak");
        qwimage_scan_session_release(s);
        CHECK(as.live == 0u, "preview peak failure allocator leak-free");
    }

    /* Full-size previews need 512 bytes each: retained 1024 + halves 1024 +
     * preview 512 = 2560 > 2200, even though the two halves alone (2048) fit. */
    {
        PeakAllocState as;
        QwImageScanOptions o;
        QwImageScanSession *s = NULL;
        size_t base_peak, base_live;
        int base_calls;
        memset(&as, 0, sizeof(as));
        qwimage_scan_options_init(&o);
        o.max_bytes = 2200u;
        o.alloc = peak_alloc_cb; o.free_fn = peak_free_cb;
        o.allocator_user = &as;
        CHECK(make_session_pixels(&s, img, 32u, 32u, &o) == QW_STATUS_OK,
              "preview full-size peak setup");
        base_peak = as.peak; base_live = as.live; base_calls = as.calls;
        memset(&lp, 0, sizeof(lp)); memset(&rp, 0, sizeof(rp));
        CHECK(qwimage_scan_preview_split(s, &det, 0u, &aopts, &lp, &rp, &d) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT &&
                  lp.pixels == NULL && rp.pixels == NULL &&
                  as.calls == base_calls && as.peak == base_peak &&
                  as.live == base_live && as.peak <= o.max_bytes,
              "preview_split counts both preview buffers in peak preflight");
        CHECK(d.required_bytes == 2560u && d.limit_bytes == 2200u,
              "preview_split full-size failure reports peak");
        qwimage_scan_session_release(s);
        CHECK(as.live == 0u, "preview full-size failure allocator leak-free");
    }

    /* Success at the exact logical peak: 1024 + 1024 + 128 = 2176. */
    {
        PeakAllocState as;
        QwImageScanOptions o;
        QwImageScanSession *s = NULL;
        size_t k;
        int uniform = 1;
        memset(&as, 0, sizeof(as));
        qwimage_scan_options_init(&o);
        o.max_bytes = 2176u;
        o.alloc = peak_alloc_cb; o.free_fn = peak_free_cb;
        o.allocator_user = &as;
        CHECK(make_session_pixels(&s, img, 32u, 32u, &o) == QW_STATUS_OK,
              "preview peak success setup");
        memset(&lp, 0, sizeof(lp)); memset(&rp, 0, sizeof(rp));
        CHECK(qwimage_scan_preview_split(s, &det, 16u, &aopts, &lp, &rp, &d) ==
                  QW_STATUS_OK && lp.width == 8u && lp.height == 16u &&
                  rp.width == 8u && rp.height == 16u &&
                  lp.size == 128u && rp.size == 128u,
              "preview_split succeeds at exact peak budget");
        CHECK(as.peak <= o.max_bytes && as.live <= o.max_bytes,
              "preview_split success allocator peak stays inside max_bytes");
        for (k = 0; k < lp.size; ++k) if (lp.pixels[k] != 200u) uniform = 0;
        for (k = 0; k < rp.size; ++k) if (rp.pixels[k] != 200u) uniform = 0;
        CHECK(uniform, "preview_split scaled preview pixels");
        CHECK(qwimage_scan_session_current_id(s) == 1u &&
                  qwimage_scan_session_snapshot_count(s) == 1u,
              "preview_split success does not publish");
        qwimage_pixels_release(&lp); qwimage_pixels_release(&rp);
        qwimage_scan_session_release(s);
        CHECK(as.live == 0u, "preview peak success allocator leak-free");
    }
}

static void test_validation_cancel_d7(void) {
    uint8_t img[32];
    QwImageScanSession *s = NULL;
    QwImageScanDiagnostic d;
    QwImageScanCrop crop;
    QwImageScanSkew skew;
    QwImageScanPerspective persp;
    QwImageScanSplit split;
    QwImageScanDewarp dew;
    QwImageScanApplyOptions aopts;
    QwImageScanDetectOptions dopts;
    QwImageScanCropParams cp;
    uint64_t id = 0, lid = 1u, rid = 1u;
    uint32_t i;
    for (i = 0; i < 32u; ++i) img[i] = (uint8_t)(i * 7u + 3u);
    qwimage_scan_diagnostic_init(&d);
    CHECK(make_session_pixels(&s, img, 8u, 4u, NULL) == QW_STATUS_OK, "validation session");
    qwimage_scan_apply_options_init(&aopts);

    memset(&crop, 0, sizeof(crop));
    crop.struct_size = sizeof(crop); crop.state = QWIMAGE_SCAN_DETECTION_FOUND;
    crop.snapshot_id = 1u; crop.x = 7u; crop.y = 3u; crop.width = 4u; crop.height = 4u;
    CHECK(qwimage_scan_apply_crop(s, &crop, &aopts, &id, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT && id == 0u &&
              qwimage_scan_session_current_id(s) == 1u, "crop ROI out of bounds rejected");
    crop.x = 1u; crop.struct_size = 1u;
    CHECK(qwimage_scan_apply_crop(s, &crop, &aopts, &id, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "crop result struct_size rejected");
    crop.struct_size = sizeof(crop);

    memset(&skew, 0, sizeof(skew));
    skew.struct_size = sizeof(skew); skew.state = QWIMAGE_SCAN_DETECTION_FOUND;
    skew.snapshot_id = 1u; skew.correction_angle_degrees = NAN;
    CHECK(qwimage_scan_apply_skew(s, &skew, &aopts, &id, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "skew NaN angle rejected");
    skew.correction_angle_degrees = 720.0;
    CHECK(qwimage_scan_apply_skew(s, &skew, &aopts, &id, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "skew angle range rejected");

    memset(&persp, 0, sizeof(persp));
    persp.struct_size = sizeof(persp); persp.state = QWIMAGE_SCAN_DETECTION_FOUND;
    persp.snapshot_id = 1u; persp.rect_width = 8u; persp.rect_height = 4u;
    for (i = 0; i < 4u; ++i) { persp.corners[i][0] = i == 0 || i == 3 ? 0.0 : 7.0;
        persp.corners[i][1] = i < 2 ? 0.0 : 3.0; }
    CHECK(qwimage_scan_apply_perspective(s, &persp, &aopts, &id, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT && id == 0u, "singular perspective rejected");
    for (i = 0; i < 9u; ++i) persp.homography[i] = 0.0;
    persp.homography[0] = 1.0; persp.homography[4] = 1.0; persp.homography[8] = 1.0;
    persp.homography[2] = NAN;
    CHECK(qwimage_scan_apply_perspective(s, &persp, &aopts, &id, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "perspective NaN rejected");

    memset(&split, 0, sizeof(split));
    split.struct_size = sizeof(split); split.state = QWIMAGE_SCAN_DETECTION_FOUND;
    split.snapshot_id = 1u; split.split_x = -1.0;
    CHECK(qwimage_scan_apply_split(s, &split, &aopts, &lid, &rid, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT && lid == 0u && rid == 0u,
          "split_x outside rejected");
    split.split_x = NAN;
    CHECK(qwimage_scan_apply_split(s, &split, &aopts, &lid, &rid, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT && lid == 0u && rid == 0u,
          "split_x NaN rejected");

    memset(&dew, 0, sizeof(dew));
    dew.struct_size = sizeof(dew); dew.state = QWIMAGE_SCAN_DETECTION_FOUND;
    dew.snapshot_id = 1u; dew.column_count = 8u; dew.column_shift = NULL;
    CHECK(qwimage_scan_apply_dewarp(s, &dew, &aopts, &id, &d) ==
              QW_STATUS_ERR_INVALID_ARGUMENT && id == 0u, "dewarp null dy rejected");
    {
        double bad[8]; QwImagePixels pv;
        for (i = 0; i < 8u; ++i) bad[i] = 0.0;
        bad[3] = NAN;
        dew.column_shift = bad;
        CHECK(qwimage_scan_apply_dewarp(s, &dew, &aopts, &id, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT, "dewarp NaN dy rejected");
        dew.column_count = 7u;
        CHECK(qwimage_scan_apply_dewarp(s, &dew, &aopts, &id, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT, "dewarp dy length rejected");
        dew.column_count = 8u; bad[3] = 0.0;
        memset(&pv, 0, sizeof(pv));
        CHECK(qwimage_scan_preview_dewarp(s, &dew, 8u, &aopts, &pv, &d) ==
                  QW_STATUS_OK, "dewarp preview with valid dy");
        qwimage_pixels_release(&pv);
    }
    CHECK(qwimage_scan_session_current_id(s) == 1u &&
              qwimage_scan_session_snapshot_count(s) == 1u, "validation leaves session unchanged");

    /* D7: only skew accepts a reduced analysis dimension. */
    qwimage_scan_crop_params_init(&cp);
    qwimage_scan_detect_options_init(&dopts);
    dopts.max_analysis_dimension = 64u;
    {
        QwImageScanDetectOptions dc;
        QwImageScanCropParams cp2;
        QwImageScanCrop cr2;
        CancelState cs;
        qwimage_scan_detect_options_init(&dc);
        qwimage_scan_crop_params_init(&cp2);
        cs.calls = 0; cs.at = 1;
        dc.cancel = cancel_cb; dc.cancel_context = &cs;
        CHECK(qwimage_scan_detect_crop(s, &cp2, &dc, &cr2, &d) ==
                  QW_STATUS_ERR_CANCELLED && cs.calls == 1 &&
                  qwimage_scan_session_current_id(s) == 1u,
              "detect per-call cancel");
    }
    {
        QwImageScanCrop cr;
        CHECK(qwimage_scan_detect_crop(s, &cp, &dopts, &cr, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT, "crop reduced analysis rejected");
    }
    {
        QwImageScanPerspective pr;
        QwImageScanSplit sr;
        QwImageScanDewarp dr;
        double dy[8];
        memset(dy, 0, sizeof(dy));
        CHECK(qwimage_scan_detect_perspective(s, NULL, &dopts, &pr, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "perspective reduced analysis rejected");
        CHECK(qwimage_scan_detect_split(s, NULL, &dopts, &sr, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "split reduced analysis rejected");
        CHECK(qwimage_scan_detect_dewarp(s, NULL, &dopts, dy, 8u, &dr, &d) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "dewarp reduced analysis rejected");
        CHECK(qwimage_scan_session_current_id(s) == 1u &&
                  qwimage_scan_session_snapshot_count(s) == 1u,
              "reduced analysis rejections leave session unchanged");
    }
    {
        uint8_t pat[32];
        QwImageScanSession *ls = NULL;
        QwImageScanPerspective lp;
        QwImageScanApplyOptions lo;
        uint64_t lid2 = 0;
        for (i = 0; i < 32u; ++i) pat[i] = (uint8_t)(i * 5u + 1u);
        CHECK(make_session_pixels(&ls, pat, 8u, 4u, NULL) == QW_STATUS_OK,
              "legacy H session");
        memset(&lp, 0, sizeof(lp));
        lp.struct_size = sizeof(lp); lp.state = QWIMAGE_SCAN_DETECTION_FOUND;
        lp.snapshot_id = 1u; lp.rect_width = 8u; lp.rect_height = 4u;
        for (i = 0; i < 4u; ++i) {
            lp.corners[i][0] = i == 0 || i == 3 ? 0.0 : 7.0;
            lp.corners[i][1] = i < 2 ? 0.0 : 3.0;
        }
        qwimage_scan_apply_options_init(&lo);
        lo.geometry_mode = QWIMAGE_SCAN_GEOMETRY_LEGACY_INDEX;
        CHECK(qwimage_scan_apply_perspective(ls, &lp, &lo, &lid2, &d) ==
                  QW_STATUS_OK && lid2 == 2u, "legacy index H recomputed from corners");
        qwimage_scan_session_release(ls);
    }

    /* D1 per-call cancellation for detect/apply/snapshot/undo. */
    {
        CancelState cs;
        QwImageScanIlluminationParams ip;
        qwimage_scan_illumination_params_init(&ip);
        qwimage_scan_apply_options_init(&aopts);
        cs.calls = 0; cs.at = 1;
        aopts.cancel = cancel_cb; aopts.cancel_context = &cs;
        CHECK(qwimage_scan_apply_illumination(s, &ip, &aopts, &id, &d) ==
                  QW_STATUS_ERR_CANCELLED && id == 0u &&
                  qwimage_scan_session_current_id(s) == 1u,
              "apply per-call pre-cancel");
        cs.calls = 0; cs.at = 3;
        CHECK(qwimage_scan_apply_illumination(s, &ip, &aopts, &id, &d) ==
                  QW_STATUS_ERR_CANCELLED && id == 0u &&
                  qwimage_scan_session_current_id(s) == 1u &&
                  qwimage_scan_session_snapshot_count(s) == 1u,
              "apply per-call mid-run cancel");
        cs.calls = 0; cs.at = 1;
        qwimage_scan_apply_options_init(&aopts);
        aopts.cancel = cancel_cb; aopts.cancel_context = &cs;
        {
            QwImagePixels p;
            CHECK(qwimage_scan_session_snapshot_copy(s, 1u, &p, NULL, &d) == QW_STATUS_OK,
                  "snapshot copy without cancel");
            qwimage_pixels_release(&p);
        }
        {
            QwImageScanCallOptions co;
            QwImagePixels p;
            qwimage_scan_call_options_init(&co);
            co.cancel = cancel_cb; co.cancel_context = &cs;
            CHECK(qwimage_scan_session_snapshot_copy(s, 1u, &p, &co, &d) ==
                      QW_STATUS_ERR_CANCELLED && p.pixels == NULL, "snapshot copy per-call cancel");
            cs.calls = 0; cs.at = 1;
            CHECK(qwimage_scan_session_reset(s, &co, &d) == QW_STATUS_ERR_CANCELLED,
                  "reset per-call cancel");
            cs.calls = 0; cs.at = 1;
            CHECK(qwimage_scan_session_original_encoded_copy(s, (void **)&p.pixels, &p.size,
                      &co, &d) == QW_STATUS_ERR_CANCELLED, "original copy per-call cancel");
        }
    }
    qwimage_scan_session_release(s);
}

static void test_crop_low_confidence_detect(void) {
    uint8_t img[16 * 8];
    QwImageScanSession *s = NULL;
    QwImageScanDiagnostic d;
    QwImageScanSplit sp;
    QwImageScanCrop cr;
    QwImageScanDetectOptions dopts;
    QwImageScanSplitParams spp;
    QwImageScanCropParams cpp;
    memset(img, 255, sizeof(img));
    qwimage_scan_diagnostic_init(&d);
    CHECK(make_session_pixels(&s, img, 16u, 8u, NULL) == QW_STATUS_OK, "blank detect session");
    qwimage_scan_detect_options_init(&dopts);
    qwimage_scan_split_params_init(&spp);
    qwimage_scan_crop_params_init(&cpp);
    memset(&sp, 0, sizeof(sp));
    memset(&cr, 0, sizeof(cr));
    CHECK(qwimage_scan_detect_split(s, &spp, &dopts, &sp, &d) == QW_STATUS_OK &&
              sp.struct_size == sizeof(sp) &&
              sp.state != QWIMAGE_SCAN_DETECTION_FOUND && sp.snapshot_id == 1u,
          "blank split not FOUND");
    CHECK(qwimage_scan_detect_crop(s, &cpp, &dopts, &cr, &d) == QW_STATUS_OK &&
              cr.struct_size == sizeof(cr) && cr.state == QWIMAGE_SCAN_DETECTION_NONE,
          "blank crop NONE");
    CHECK(qwimage_scan_session_current_id(s) == 1u &&
              qwimage_scan_session_snapshot_count(s) == 1u, "blank detect no mutation");
    qwimage_scan_session_release(s);
}

int main(void) {
    test_lifecycle_crop();
    test_encoded_illumination_budget();
    test_split_boundaries_and_alloc_failure();
    test_evictable_branch_budget();
    test_preview_split_peak_budget();
    test_validation_cancel_d7();
    test_crop_low_confidence_detect();
    if (failures != 0) {
        fprintf(stderr, "image_scan_test: %d of %d check(s) failed\n", failures, checks);
        return 1;
    }
    printf("image_scan_test: %d check(s) passed\n", checks);
    return 0;
}
