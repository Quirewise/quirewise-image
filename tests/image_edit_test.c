/* ALG3 Phase B slice B0: Image-owned project/edit state tests. */
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/edit.h"

static int failures;
#define CHECK(c, m) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, m); } } while (0)

#define W 37u
#define H 23u
#define STRIDE ((size_t)W * 4u + 8u)

static uint8_t pattern(unsigned x, unsigned y, unsigned c)
{
    switch (c) {
        case 0u: return (uint8_t)((x * 3u + y * 5u + 11u) & 0xffu);
        case 1u: return (uint8_t)((x * 7u + y * 13u + 29u) & 0xffu);
        case 2u: return (uint8_t)((x * 17u + y * 19u + 41u) & 0xffu);
        default: return (uint8_t)((x + y * 2u + 3u) & 0xffu);
    }
}

static void fill_rgba(uint8_t *pixels, uint32_t w, uint32_t h, size_t stride)
{
    uint32_t x, y;
    unsigned c;

    for (y = 0u; y < h; y++) {
        for (x = 0u; x < w; x++) {
            for (c = 0u; c < 4u; c++) {
                pixels[(size_t)y * stride + (size_t)x * 4u + c] =
                    pattern(x, y, c);
            }
        }
        if (stride > (size_t)w * 4u) {
            memset(pixels + (size_t)y * stride + (size_t)w * 4u, 0xeeu,
                   stride - (size_t)w * 4u);
        }
    }
}

static uint64_t fnv_rgba(const uint8_t *pixels, uint32_t w, uint32_t h,
                         size_t stride)
{
    uint64_t hash = UINT64_C(1469598103934665603);
    uint32_t x, y;
    unsigned c;

    for (y = 0u; y < h; y++) {
        for (x = 0u; x < w; x++) {
            for (c = 0u; c < 4u; c++) {
                hash ^= pixels[(size_t)y * stride + (size_t)x * 4u + c];
                hash *= UINT64_C(1099511628211);
            }
        }
    }
    return hash;
}

/* Independent reference: apply 90-degree clockwise quarter turns. */
static uint8_t *rotate_reference(const uint8_t *src, uint32_t w, uint32_t h,
                                 unsigned turns, uint32_t *out_w,
                                 uint32_t *out_h)
{
    uint8_t *cur = (uint8_t *)malloc((size_t)w * h * 4u);
    uint32_t cw = w, ch = h;
    unsigned t;
    uint32_t x, y;
    unsigned c;

    if (cur == NULL) {
        return NULL;
    }
    memcpy(cur, src, (size_t)w * h * 4u);
    for (t = 0u; t < turns; t++) {
        uint8_t *next = (uint8_t *)malloc((size_t)cw * ch * 4u);
        if (next == NULL) {
            free(cur);
            return NULL;
        }
        for (y = 0u; y < ch; y++) {
            for (x = 0u; x < cw; x++) {
                /* old(x, y) -> new(ch-1-y, x); new width = ch, height = cw */
                size_t dst = ((size_t)x * ch + (size_t)(ch - 1u - y)) * 4u;
                size_t s = ((size_t)y * cw + x) * 4u;
                for (c = 0u; c < 4u; c++) {
                    next[dst + c] = cur[s + c];
                }
            }
        }
        free(cur);
        cur = next;
        x = cw;
        cw = ch;
        ch = x;
    }
    *out_w = cw;
    *out_h = ch;
    return cur;
}

static uint8_t *grayscale_reference(const uint8_t *src, uint32_t w, uint32_t h)
{
    uint8_t *out = (uint8_t *)malloc((size_t)w * h * 4u);
    size_t count = (size_t)w * h, i;

    if (out == NULL) {
        return NULL;
    }
    for (i = 0u; i < count; i++) {
        const uint8_t *s = src + i * 4u;
        unsigned grey =
            (77u * s[0] + 150u * s[1] + 29u * s[2] + 128u) >> 8;
        out[i * 4u + 0u] = (uint8_t)grey;
        out[i * 4u + 1u] = (uint8_t)grey;
        out[i * 4u + 2u] = (uint8_t)grey;
        out[i * 4u + 3u] = s[3];
    }
    return out;
}

static uint8_t *crop_reference(const uint8_t *src, uint32_t w, uint32_t h,
                               uint32_t left, uint32_t top, uint32_t cw,
                               uint32_t ch)
{
    uint8_t *out = (uint8_t *)malloc((size_t)cw * ch * 4u);
    uint32_t y;

    (void)w;
    (void)h;
    if (out == NULL) {
        return NULL;
    }
    for (y = 0u; y < ch; y++) {
        memcpy(out + (size_t)y * cw * 4u,
               src + ((size_t)(top + y) * w + left) * 4u,
               (size_t)cw * 4u);
    }
    return out;
}

static uint64_t scale_dimension_ref(uint64_t value, uint64_t num,
                                    uint64_t den)
{
    uint64_t scaled = (value * num + den / 2u) / den;

    return scaled == 0u ? 1u : scaled;
}

static uint8_t *scale_reference(const uint8_t *src, uint32_t w, uint32_t h,
                                uint32_t num, uint32_t den, uint32_t *out_w,
                                uint32_t *out_h)
{
    uint32_t ow = (uint32_t)scale_dimension_ref(w, num, den);
    uint32_t oh = (uint32_t)scale_dimension_ref(h, num, den);
    uint8_t *out = (uint8_t *)malloc((size_t)ow * oh * 4u);
    uint32_t dx, dy;

    if (out == NULL) {
        return NULL;
    }
    for (dy = 0u; dy < oh; dy++) {
        uint64_t sy = ((uint64_t)(2u * dy + 1u) * den) /
                      (UINT64_C(2) * num);
        if (sy >= (uint64_t)h) {
            sy = (uint64_t)h - 1u;
        }
        for (dx = 0u; dx < ow; dx++) {
            uint64_t sx = ((uint64_t)(2u * dx + 1u) * den) /
                          (UINT64_C(2) * num);
            if (sx >= (uint64_t)w) {
                sx = (uint64_t)w - 1u;
            }
            memcpy(out + ((size_t)dy * ow + dx) * 4u,
                   src + ((size_t)sy * w + (size_t)sx) * 4u, 4u);
        }
    }
    *out_w = ow;
    *out_h = oh;
    return out;
}

static QwStatus make_edit(const QwImageEditOptions *options,
                          QwImageEdit **out_edit, uint64_t *out_hash)
{
    static uint8_t buffer[STRIDE * H];
    QwImagePixels src;

    fill_rgba(buffer, W, H, STRIDE);
    memset(&src, 0, sizeof(src));
    src.pixels = buffer;
    src.size = sizeof(buffer);
    src.stride = STRIDE;
    src.width = W;
    src.height = H;
    src.format = QWIMAGE_PIXEL_RGBA32;
    if (out_hash != NULL) {
        *out_hash = fnv_rgba(buffer, W, H, STRIDE);
    }
    return qwimage_edit_create_rgba(&src, options, out_edit);
}

static int info_is_canvas(const QwImageEditSnapshot *snap,
                          const char *canvas, uint32_t w, uint32_t h,
                          uint32_t count)
{
    QwImageEditCanvasInfo info;

    if (qwimage_edit_snapshot_info(snap, &info) != QW_STATUS_OK) {
        return 0;
    }
    return strcmp(info.canvas_id, canvas) == 0 && info.width == w &&
           info.height == h && info.instance_count == count;
}

static int info_is(const QwImageEditSnapshot *snap, uint32_t w, uint32_t h,
                   uint32_t count)
{
    return info_is_canvas(snap, "canvas", w, h, count);
}

static int instance_is(const QwImageEditSnapshot *snap, uint32_t index,
                       const char *id, const char *resource, int64_t x,
                       int64_t y, int64_t order, uint32_t w, uint32_t h,
                       uint32_t refs)
{
    QwImageEditInstanceInfo info;

    if (qwimage_edit_snapshot_instance(snap, index, &info) != QW_STATUS_OK) {
        return 0;
    }
    return strcmp(info.id, id) == 0 &&
           strcmp(info.resource, resource) == 0 && info.x == x &&
           info.y == y && info.order == order && info.width == w &&
           info.height == h && info.resource_refs == refs;
}

static uint64_t raster_hash(const QwImageEditSnapshot *snap, uint32_t index)
{
    QwImagePixels pixels;
    uint64_t hash = 0u;

    if (qwimage_edit_snapshot_instance_raster(snap, index, &pixels) ==
        QW_STATUS_OK) {
        hash = fnv_rgba(pixels.pixels, pixels.width, pixels.height,
                        pixels.stride);
    }
    return hash;
}

static void test_create_and_snapshot(void)
{
    QwImageEditOptions options;
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *snap = NULL, *snap2 = NULL;
    QwImageEditInstanceInfo inst;
    QwImagePixels raster;
    QwImageEditHistoryInfo hist;
    uint32_t count = 0u;
    uint64_t base = 0u, h0 = 0u;

    qwimage_edit_options_init(&options);
    CHECK(options.struct_size == sizeof(options), "options init size");
    CHECK(options.max_dimension == 0u && options.max_instances == 0u,
          "options init zero defaults");
    CHECK(make_edit(&options, &edit, &base) == QW_STATUS_OK && edit != NULL,
          "create 37x23 from strided RGBA");
    CHECK(qwimage_edit_snapshot(edit, &snap) == QW_STATUS_OK && snap != NULL,
          "snapshot created");
    CHECK(qwimage_edit_snapshot(edit, &snap2) == QW_STATUS_OK,
          "second snapshot created");
    CHECK(info_is(snap, W, H, 1u), "initial canvas info");
    CHECK(qwimage_edit_snapshot_instance_count(snap, &count) == QW_STATUS_OK &&
              count == 1u,
          "instance count 1");
    CHECK(instance_is(snap, 0u, "first", "source", 0, 0, 0, W, H, 1u),
          "initial instance fields");
    CHECK(qwimage_edit_snapshot_instance_raster(snap, 0u, &raster) ==
              QW_STATUS_OK,
          "borrow initial raster");
    CHECK(raster.width == W && raster.height == H &&
              raster.format == QWIMAGE_PIXEL_RGBA32 &&
              raster.stride == (size_t)W * 4u,
          "raster descriptor dims/format/stride");
    h0 = fnv_rgba(raster.pixels, raster.width, raster.height, raster.stride);
    CHECK(h0 == base, "tight copy ignores stride padding");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 0u && hist.undo_capacity == 0u &&
              hist.undo_limit == 32u,
          "initial history info defaults");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_ERR_EMPTY,
          "undo on empty history returns EMPTY");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 0u,
          "empty undo leaves history empty");
    qwimage_edit_snapshot_release(snap);
    qwimage_edit_snapshot_release(snap2);
    qwimage_edit_release(edit);
    (void)inst;
}

static void test_create_source_provenance(void)
{
    uint8_t tight[W * H * 4u];
    QwImagePixels src;
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *snap = NULL;
    QwImageEditCanvasInfo info;

    fill_rgba(tight, W, H, (size_t)W * 4u);
    memset(&src, 0, sizeof(src));
    src.pixels = tight;
    src.size = sizeof(tight);
    src.stride = (size_t)W * 4u;
    src.width = W;
    src.height = H;
    src.format = QWIMAGE_PIXEL_RGBA32;
    CHECK(qwimage_edit_create_rgba_source(&src, NULL, 7u, 6u, 1u, &edit) ==
                  QW_STATUS_OK &&
              edit != NULL,
          "create with source provenance");
    CHECK(qwimage_edit_snapshot(edit, &snap) == QW_STATUS_OK, "source snap");
    CHECK(qwimage_edit_snapshot_info(snap, &info) == QW_STATUS_OK &&
              info.source_format == 7u && info.exif_orientation == 6u &&
              info.metadata_discarded == 1u,
          "source provenance exposed on snapshot");
    qwimage_edit_snapshot_release(snap);
    snap = NULL;
    CHECK(qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK &&
              qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK &&
              qwimage_edit_scale(edit, 1u, 1u) == QW_STATUS_OK &&
              qwimage_edit_crop(edit, 0, 0, W, H) == QW_STATUS_OK,
          "edits after provenance create");
    CHECK(qwimage_edit_snapshot(edit, &snap) == QW_STATUS_OK, "edited snap");
    CHECK(qwimage_edit_snapshot_info(snap, &info) == QW_STATUS_OK &&
              info.source_format == 7u && info.exif_orientation == 6u &&
              info.metadata_discarded == 1u,
          "source provenance survives rotate/scale/crop");
    qwimage_edit_snapshot_release(snap);
    qwimage_edit_release(edit);
}

static void test_duplicate_grayscale_undo(void)
{
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *s0 = NULL, *s1 = NULL, *s2 = NULL, *cur = NULL;
    QwImageEditInstanceInfo inst;
    QwImageEditHistoryInfo hist;
    uint64_t base = 0u, h0 = 0u, h1 = 0u;
    uint32_t w = W;
    uint64_t h0_ref = 0u;

    CHECK(make_edit(NULL, &edit, &base) == QW_STATUS_OK, "create edit");
    CHECK(qwimage_edit_snapshot(edit, &s0) == QW_STATUS_OK, "s0");
    CHECK(qwimage_edit_duplicate(edit, "first", 40, 5, &inst) ==
              QW_STATUS_OK,
          "duplicate first at (40,5)");
    CHECK(strcmp(inst.id, "second") == 0 &&
              strcmp(inst.resource, "source") == 0 && inst.x == 40 &&
              inst.y == 5 && inst.order == 1 && inst.width == W &&
              inst.height == H && inst.resource_refs == 2u,
          "duplicate instance fields");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 1u,
          "undo depth 1 after duplicate");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "cur after dup1");
    CHECK(info_is(cur, 77u, 28u, 2u), "canvas grows to 77x28");
    CHECK(instance_is(cur, 0u, "first", "source", 0, 0, 0, W, H, 2u) &&
              instance_is(cur, 1u, "second", "source", 40, 5, 1, W, H, 2u),
          "duplicate shares resource");
    CHECK(raster_hash(cur, 0u) == base && raster_hash(cur, 1u) == base,
          "duplicate raster pixels identical");
    qwimage_edit_snapshot_release(cur);

    CHECK(qwimage_edit_duplicate(edit, "first", 0, 30, &inst) ==
              QW_STATUS_OK &&
              strcmp(inst.id, "second-2") == 0 && inst.order == 2 &&
              inst.resource_refs == 3u,
          "second duplicate id second-2 and refs 3");
    CHECK(qwimage_edit_duplicate(edit, "second", 0, 0, &inst) ==
              QW_STATUS_OK &&
              strcmp(inst.id, "second-copy") == 0 && inst.order == 3 &&
              inst.resource_refs == 4u,
          "duplicate non-first id second-copy and refs 4");
    CHECK(qwimage_edit_snapshot(edit, &s1) == QW_STATUS_OK, "s1 before gray");
    CHECK(info_is(s1, 77u, 53u, 4u), "canvas 77x53 with 4 instances");
    CHECK(instance_is(s1, 0u, "first", "source", 0, 0, 0, W, H, 4u) &&
              instance_is(s1, 3u, "second-copy", "source", 0, 0, 3, W, H,
                          4u),
          "four placements share source");
    CHECK(info_is(s0, W, H, 1u) && raster_hash(s0, 0u) == base,
          "old snapshot unaffected by duplicates");

    CHECK(qwimage_edit_apply_grayscale(edit, "second") == QW_STATUS_OK,
          "grayscale second");
    CHECK(qwimage_edit_snapshot(edit, &s2) == QW_STATUS_OK, "s2 after gray");
    CHECK(instance_is(s2, 1u, "second", "second-gray", 40, 5, 1, W, H, 1u),
          "second rebound to second-gray");
    CHECK(instance_is(s2, 0u, "first", "source", 0, 0, 0, W, H, 3u) &&
              instance_is(s2, 3u, "second-copy", "source", 0, 0, 3, W, H,
                          3u),
          "other placements keep shared source");
    {
        QwImagePixels raster;
        uint8_t *tight = (uint8_t *)malloc((size_t)W * H * 4u);
        uint8_t *gray = NULL;
        CHECK(tight != NULL, "alloc tight");
        if (tight != NULL) {
            CHECK(qwimage_edit_snapshot_instance_raster(s0, 0u, &raster) ==
                      QW_STATUS_OK,
                  "raster s0");
            fill_rgba(tight, W, H, (size_t)W * 4u);
            gray = grayscale_reference(tight, W, H);
            h0_ref = fnv_rgba(tight, W, H, (size_t)W * 4u);
            free(tight);
        }
        if (gray != NULL) {
            h1 = fnv_rgba(gray, W, H, (size_t)W * 4u);
            free(gray);
        }
        CHECK(raster_hash(s2, 1u) == h1, "grayscale pixel formula");
        CHECK(raster_hash(s2, 0u) == h0_ref, "source raster unchanged");
    }
    CHECK(info_is(s1, 77u, 53u, 4u) &&
              instance_is(s1, 1u, "second", "source", 40, 5, 1, W, H, 4u),
          "pre-gray snapshot preserved");

    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "undo grayscale");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "cur after undo");
    CHECK(instance_is(cur, 1u, "second", "source", 40, 5, 1, W, H, 4u),
          "undo restores source resource and refs");
    CHECK(raster_hash(cur, 1u) == h0_ref, "undo restores source pixels");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 3u,
          "undo depth 3 after undo");
    qwimage_edit_snapshot_release(cur);
    CHECK(instance_is(s2, 1u, "second", "second-gray", 40, 5, 1, W, H, 1u),
          "post-gray snapshot survives undo");

    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "undo second-copy");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "undo second-2");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "undo second");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_ERR_EMPTY,
          "history exhausted");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "cur initial");
    CHECK(info_is(cur, W, H, 1u) &&
              instance_is(cur, 0u, "first", "source", 0, 0, 0, W, H, 1u),
          "all undos restore initial state");
    CHECK(raster_hash(cur, 0u) == base, "initial pixels restored");
    CHECK(info_is(s0, W, H, 1u) && info_is(s1, 77u, 53u, 4u) &&
              info_is(s2, 77u, 53u, 4u),
          "snapshots survive full undo");
    CHECK(instance_is(s1, 1u, "second", "source", 40, 5, 1, W, H, 4u) &&
              instance_is(s2, 1u, "second", "second-gray", 40, 5, 1, W, H,
                          1u),
          "snapshot sharing views unchanged");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 0u,
          "history empty after full undo");
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_snapshot_release(s0);
    qwimage_edit_snapshot_release(s1);
    qwimage_edit_snapshot_release(s2);
    qwimage_edit_release(edit);
    (void)w;
    (void)h0;
}

static void test_rotate(void)
{
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *pre = NULL, *cur = NULL;
    QwImageEditInstanceInfo inst;
    QwImageEditHistoryInfo hist;
    uint8_t tight[W * H * 4u];
    uint8_t *expected = NULL;
    uint32_t ew = 0u, eh = 0u;
    uint64_t base = 0u;
    QwImagePixels r0, r1;

    fill_rgba(tight, W, H, (size_t)W * 4u);
    base = fnv_rgba(tight, W, H, (size_t)W * 4u);
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "create for rotate");
    CHECK(qwimage_edit_duplicate(edit, "first", 40, 5, NULL) ==
              QW_STATUS_OK,
          "duplicate before rotate");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "pre-rotate snap");
    CHECK(qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK, "rotate 90 CW");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "post-rotate snap");
    CHECK(info_is(cur, 28u, 77u, 2u), "rotate 1 canvas 28x77");
    CHECK(instance_is(cur, 0u, "first", "source", 5, 0, 0, 23u, 37u, 2u) &&
              instance_is(cur, 1u, "second", "source", 0, 40, 1, 23u, 37u,
                          2u),
          "rotate 1 placement positions and dims");
    CHECK(qwimage_edit_snapshot_instance_raster(cur, 0u, &r0) ==
              QW_STATUS_OK &&
              qwimage_edit_snapshot_instance_raster(cur, 1u, &r1) ==
                  QW_STATUS_OK &&
              r0.pixels == r1.pixels,
          "rotated placements share one resource");
    expected = rotate_reference(tight, W, H, 1u, &ew, &eh);
    CHECK(expected != NULL && ew == 23u && eh == 37u, "reference rotate 1");
    CHECK(expected != NULL && raster_hash(cur, 0u) ==
                                  fnv_rgba(expected, ew, eh, (size_t)ew * 4u),
          "rotate 1 pixels match independent reference");
    CHECK(info_is(pre, 77u, 28u, 2u) &&
              instance_is(pre, 0u, "first", "source", 0, 0, 0, W, H, 2u),
          "pre-rotate snapshot unchanged");
    qwimage_edit_snapshot_release(cur);
    free(expected);
    expected = NULL;

    CHECK(qwimage_edit_rotate(edit, 2u) == QW_STATUS_OK, "rotate 2 more");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "snap total 3");
    CHECK(info_is(cur, 28u, 77u, 2u), "total 3 turns dims 28x77");
    CHECK(instance_is(cur, 0u, "first", "source", 0, 40, 0, 23u, 37u, 2u) &&
              instance_is(cur, 1u, "second", "source", 5, 0, 1, 23u, 37u,
                          2u),
          "total 3 turn positions");
    expected = rotate_reference(tight, W, H, 3u, &ew, &eh);
    CHECK(expected != NULL && raster_hash(cur, 0u) ==
                                  fnv_rgba(expected, ew, eh, (size_t)ew * 4u),
          "total 3 turn pixels match reference");
    qwimage_edit_snapshot_release(cur);
    free(expected);
    expected = NULL;

    CHECK(qwimage_edit_rotate(edit, 3u) == QW_STATUS_OK, "rotate 3 more");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "snap total 6");
    CHECK(info_is(cur, 77u, 28u, 2u), "total 6 turns dims 77x28");
    CHECK(instance_is(cur, 0u, "first", "source", 40, 5, 0, W, H, 2u) &&
              instance_is(cur, 1u, "second", "source", 0, 0, 1, W, H, 2u),
          "total 6 turn positions");
    expected = rotate_reference(tight, W, H, 6u, &ew, &eh);
    CHECK(expected != NULL && raster_hash(cur, 0u) ==
                                  fnv_rgba(expected, ew, eh, (size_t)ew * 4u),
          "total 6 turn pixels match reference");
    CHECK(raster_hash(pre, 0u) == base, "pre snapshot intact");
    qwimage_edit_snapshot_release(cur);
    free(expected);
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);

    /* Four 90-degree turns restore the exact initial state and pixels. */
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "create identity");
    CHECK(qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK &&
              qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK &&
              qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK &&
              qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK,
          "four quarter turns");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "identity snap");
    CHECK(info_is(cur, W, H, 1u) &&
              instance_is(cur, 0u, "first", "source", 0, 0, 0, W, H, 1u),
          "identity geometry restored");
    CHECK(raster_hash(cur, 0u) == base, "identity pixels restored");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 4u && hist.undo_limit == 32u,
          "rotate pushes four undo states");
    qwimage_edit_snapshot_release(cur);

    /* Reject 0 and 4 without mutating state or history. */
    CHECK(qwimage_edit_rotate(edit, 0u) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "rotate 0 rejected");
    CHECK(qwimage_edit_rotate(edit, 4u) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "rotate 4 rejected");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 4u,
          "rejected rotations leave history");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "snap after neg");
    CHECK(info_is(cur, W, H, 1u) && raster_hash(cur, 0u) == base,
          "rejected rotations leave state");
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_release(edit);
    (void)inst;
}

static int create_with_options(const QwImageEditOptions *options)
{
    static uint8_t buffer[STRIDE * H];
    QwImagePixels src;
    QwImageEdit *edit = NULL;
    QwStatus st;

    fill_rgba(buffer, W, H, STRIDE);
    memset(&src, 0, sizeof(src));
    src.pixels = buffer;
    src.size = sizeof(buffer);
    src.stride = STRIDE;
    src.width = W;
    src.height = H;
    src.format = QWIMAGE_PIXEL_RGBA32;
    st = qwimage_edit_create_rgba(&src, options, &edit);
    if (st == QW_STATUS_OK && edit != NULL) {
        qwimage_edit_release(edit);
        return (int)QW_STATUS_OK;
    }
    return (int)st;
}

static void test_errors_limits(void)
{
    QwImageEditOptions options;
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *snap = NULL, *cur = NULL;
    QwImageEditInstanceInfo inst;
    QwImageEditCanvasInfo cinfo;
    QwImageEditHistoryInfo hist;
    QwImagePixels src, raster;
    uint8_t buffer[STRIDE * H];
    uint32_t count = 0u;

    CHECK(qwimage_edit_create_rgba(NULL, NULL, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "create null args");
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "create base");
    CHECK(qwimage_edit_create_rgba(NULL, NULL, &edit) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "create null rgba");
    memset(&src, 0, sizeof(src));
    fill_rgba(buffer, W, H, STRIDE);
    src.pixels = buffer;
    src.size = sizeof(buffer);
    src.stride = STRIDE;
    src.width = W;
    src.height = H;
    src.format = QWIMAGE_PIXEL_GRAY8;
    CHECK(qwimage_edit_create_rgba(&src, NULL, &edit) ==
              QW_STATUS_ERR_UNSUPPORTED,
          "create non-RGBA32 unsupported");
    {
        QwImageEditOptions bad;
        QwImageEdit *probe = (QwImageEdit *)&options;
        QwImageEditSnapshot *sprobe = (QwImageEditSnapshot *)&options;

        CHECK(qwimage_edit_create_rgba(&src, NULL, &probe) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  probe == NULL,
              "failed create resets out NULL on bad format");
        src.format = QWIMAGE_PIXEL_RGBA32;
        qwimage_edit_options_init(&bad);
        bad.struct_size = 1u;
        probe = (QwImageEdit *)&options;
        CHECK(qwimage_edit_create_rgba(&src, &bad, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "failed create resets out NULL on bad options");
        probe = (QwImageEdit *)&options;
        CHECK(qwimage_edit_create_rgba(NULL, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "failed create resets out NULL on null raster");
        CHECK(qwimage_edit_snapshot(NULL, &sprobe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  sprobe == NULL,
              "failed snapshot resets out NULL");
    }
    src.format = QWIMAGE_PIXEL_RGBA32;
    src.pixels = NULL;
    CHECK(qwimage_edit_create_rgba(&src, NULL, &edit) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "create null pixels");
    src.pixels = buffer;
    src.stride = (size_t)W * 4u - 1u;
    CHECK(qwimage_edit_create_rgba(&src, NULL, &edit) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "create stride too small");
    src.stride = STRIDE;
    src.size = sizeof(buffer) - 1u;
    CHECK(qwimage_edit_create_rgba(&src, NULL, &edit) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "create size too small");
    src.size = sizeof(buffer);
    src.width = 0u;
    CHECK(qwimage_edit_create_rgba(&src, NULL, &edit) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "create zero width rejected");
    src.width = W;

    qwimage_edit_options_init(&options);
    options.max_dimension = 30u;
    CHECK(create_with_options(&options) == (int)QW_STATUS_ERR_RESOURCE_LIMIT,
          "create exceeds max_dimension");
    qwimage_edit_options_init(&options);
    options.max_pixels = 850u;
    CHECK(create_with_options(&options) == (int)QW_STATUS_ERR_RESOURCE_LIMIT,
          "create exceeds max_pixels");
    qwimage_edit_options_init(&options);
    options.max_dimension = QWIMAGE_EDIT_HARD_MAX_DIMENSION + 1u;
    CHECK(create_with_options(&options) ==
              (int)QW_STATUS_ERR_INVALID_ARGUMENT,
          "create rejects max_dimension above hard max");
    qwimage_edit_options_init(&options);
    options.max_pixels = QWIMAGE_EDIT_HARD_MAX_PIXELS + 1u;
    CHECK(create_with_options(&options) ==
              (int)QW_STATUS_ERR_INVALID_ARGUMENT,
          "create rejects max_pixels above hard max");
    qwimage_edit_options_init(&options);
    options.max_instances = QWIMAGE_EDIT_HARD_MAX_INSTANCES + 1u;
    CHECK(create_with_options(&options) ==
              (int)QW_STATUS_ERR_INVALID_ARGUMENT,
          "create rejects max_instances above hard max");
    qwimage_edit_options_init(&options);
    options.max_undo_depth = QWIMAGE_EDIT_HARD_MAX_UNDO_DEPTH + 1u;
    CHECK(create_with_options(&options) ==
              (int)QW_STATUS_ERR_INVALID_ARGUMENT,
          "create rejects max_undo_depth above hard max");
    qwimage_edit_options_init(&options);
    options.struct_size = 1u;
    CHECK(create_with_options(&options) ==
              (int)QW_STATUS_ERR_INVALID_ARGUMENT,
          "create rejects bad struct_size");
    qwimage_edit_options_init(&options);
    options.reserved0 = 1u;
    CHECK(create_with_options(&options) ==
              (int)QW_STATUS_ERR_INVALID_ARGUMENT,
          "create rejects nonzero reserved");
    qwimage_edit_options_init(&options);
    options.max_instances = 1u;
    CHECK(make_edit(&options, &edit, NULL) == QW_STATUS_OK, "create max1");
    CHECK(qwimage_edit_duplicate(edit, "first", 0, 0, &inst) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "duplicate rejects max_instances");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 0u,
          "failed duplicate pushes no undo");
    qwimage_edit_release(edit);
    edit = NULL;

    qwimage_edit_options_init(&options);
    options.max_dimension = 40u;
    CHECK(make_edit(&options, &edit, NULL) == QW_STATUS_OK, "create maxdim40");
    CHECK(qwimage_edit_duplicate(edit, "first", 10, 0, NULL) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "duplicate beyond max_dimension");
    CHECK(qwimage_edit_duplicate(edit, "first", -1, 0, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "duplicate negative x rejected");
    CHECK(qwimage_edit_duplicate(edit, "missing", 0, 0, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "duplicate unknown id");
    CHECK(qwimage_edit_duplicate(NULL, "first", 0, 0, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "duplicate null edit");
    CHECK(qwimage_edit_duplicate(edit, NULL, 0, 0, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "duplicate null id");
    CHECK(qwimage_edit_duplicate(edit, "first", INT64_MAX, 0, NULL) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "duplicate coordinate overflow");
    qwimage_edit_release(edit);
    edit = NULL;

    qwimage_edit_options_init(&options);
    options.max_pixels = 860u;
    CHECK(make_edit(&options, &edit, NULL) == QW_STATUS_OK, "create maxpix");
    CHECK(qwimage_edit_duplicate(edit, "first", 1, 0, NULL) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "duplicate beyond max_pixels");
    CHECK(qwimage_edit_apply_grayscale(edit, "missing") ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "grayscale unknown id");
    CHECK(qwimage_edit_apply_grayscale(NULL, "first") ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "grayscale null edit");
    CHECK(qwimage_edit_apply_grayscale(edit, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "grayscale null id");
    CHECK(qwimage_edit_rotate(NULL, 1u) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "rotate null edit");
    CHECK(qwimage_edit_undo(NULL) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "undo null edit");
    CHECK(qwimage_edit_history_info(NULL, &hist) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "history null edit");
    CHECK(qwimage_edit_history_info(edit, NULL) == QW_STATUS_OK,
          "history null out allowed");
    CHECK(qwimage_edit_snapshot(NULL, &snap) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot null edit");
    CHECK(qwimage_edit_snapshot(edit, NULL) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot null out");
    CHECK(qwimage_edit_snapshot(edit, &snap) == QW_STATUS_OK, "snapshot valid");
    CHECK(qwimage_edit_snapshot_info(NULL, &cinfo) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot info null snap");
    CHECK(qwimage_edit_snapshot_info(snap, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot info null out");
    CHECK(qwimage_edit_snapshot_instance_count(NULL, &count) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot count null snap");
    CHECK(qwimage_edit_snapshot_instance_count(snap, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot count null out");
    CHECK(qwimage_edit_snapshot_instance(snap, 1u, &inst) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot instance out of range");
    CHECK(qwimage_edit_snapshot_instance(snap, 0u, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot instance null out");
    CHECK(qwimage_edit_snapshot_instance_raster(snap, 1u, &raster) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot raster out of range");
    CHECK(qwimage_edit_snapshot_instance_raster(snap, 0u, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "snapshot raster null out");
    qwimage_edit_snapshot_release(snap);
    qwimage_edit_snapshot_release(NULL);
    qwimage_edit_release(edit);
    qwimage_edit_release(NULL);
    (void)cur;
    (void)info_is;
    (void)instance_is;
}

static void test_history_depth(void)
{
    QwImageEditOptions options;
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *s = NULL;
    QwImageEditHistoryInfo hist;
    uint8_t tight[W * H * 4u];
    uint8_t *expected = NULL;
    uint32_t ew = 0u, eh = 0u;

    fill_rgba(tight, W, H, (size_t)W * 4u);
    qwimage_edit_options_init(&options);
    options.max_undo_depth = 2u;
    CHECK(make_edit(&options, &edit, NULL) == QW_STATUS_OK, "create depth2");
    CHECK(qwimage_edit_rotate(edit, 1u) == QW_STATUS_OK, "depth rotate1");
    CHECK(qwimage_edit_rotate(edit, 2u) == QW_STATUS_OK, "depth rotate2");
    CHECK(qwimage_edit_rotate(edit, 3u) == QW_STATUS_OK, "depth rotate3");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 2u && hist.undo_capacity == 2u &&
              hist.undo_limit == 2u,
          "bounded history drops oldest");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "depth undo1");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "depth undo2");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_ERR_EMPTY,
          "bounded history third undo empty");
    CHECK(qwimage_edit_snapshot(edit, &s) == QW_STATUS_OK, "depth final snap");
    expected = rotate_reference(tight, W, H, 1u, &ew, &eh);
    CHECK(expected != NULL && ew == 23u && eh == 37u, "depth ref dims");
    CHECK(expected != NULL && info_is(s, 23u, 37u, 1u) &&
              raster_hash(s, 0u) == fnv_rgba(expected, ew, eh, (size_t)ew * 4u),
          "two undos land on state after first rotation");
    qwimage_edit_snapshot_release(s);
    free(expected);
    qwimage_edit_release(edit);
}

static void test_crop(void)
{
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *pre = NULL, *cur = NULL;
    QwImagePixels r0, r1, pre0, pre1;
    uint8_t tight[W * H * 4u];
    uint8_t *expected = NULL;
    uint64_t base;

    fill_rgba(tight, W, H, (size_t)W * 4u);
    base = fnv_rgba(tight, W, H, (size_t)W * 4u);
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "crop create");
    CHECK(qwimage_edit_duplicate(edit, "first", 40, 5, NULL) ==
              QW_STATUS_OK,
          "crop duplicate");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "crop pre snap");
    CHECK(qwimage_edit_crop(edit, 10, 3, 50u, 20u) == QW_STATUS_OK,
          "crop (10,3,50,20)");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "crop snap");
    CHECK(info_is(cur, 50u, 20u, 2u), "crop canvas 50x20");
    CHECK(instance_is(cur, 0u, "first", "source-crop-10-3-27-20", 0, 0, 0,
                      27u, 20u, 1u),
          "first cropped resource/position/order");
    CHECK(instance_is(cur, 1u, "second", "source-crop-0-0-20-18", 30, 2, 1,
                      20u, 18u, 1u),
          "second cropped resource/position/order");
    expected = crop_reference(tight, W, H, 10u, 3u, 27u, 20u);
    CHECK(expected != NULL &&
              raster_hash(cur, 0u) ==
                  fnv_rgba(expected, 27u, 20u, 27u * 4u),
          "first cropped pixels match independent reference");
    free(expected);
    expected = crop_reference(tight, W, H, 0u, 0u, 20u, 18u);
    CHECK(expected != NULL &&
              raster_hash(cur, 1u) ==
                  fnv_rgba(expected, 20u, 18u, 20u * 4u),
          "second cropped pixels match independent reference");
    free(expected);
    CHECK(qwimage_edit_snapshot_instance_raster(cur, 0u, &r0) ==
              QW_STATUS_OK &&
              qwimage_edit_snapshot_instance_raster(cur, 1u, &r1) ==
                  QW_STATUS_OK &&
              r0.pixels != r1.pixels,
          "different crops produce different resources");
    CHECK(info_is(pre, 77u, 28u, 2u) &&
              instance_is(pre, 0u, "first", "source", 0, 0, 0, W, H, 2u),
          "pre-crop snapshot unchanged");
    CHECK(raster_hash(pre, 0u) == base, "pre-crop pixels unchanged");
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);

    /* Fully contained resources keep the exact same shared objects. */
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "crop2 create");
    CHECK(qwimage_edit_duplicate(edit, "first", 40, 5, NULL) ==
              QW_STATUS_OK,
          "crop2 duplicate");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "crop2 pre");
    CHECK(qwimage_edit_crop(edit, 0, 0, 77u, 28u) == QW_STATUS_OK,
          "full-canvas crop");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "crop2 cur");
    CHECK(qwimage_edit_snapshot_instance_raster(pre, 0u, &pre0) ==
              QW_STATUS_OK &&
              qwimage_edit_snapshot_instance_raster(pre, 1u, &pre1) ==
                  QW_STATUS_OK &&
              qwimage_edit_snapshot_instance_raster(cur, 0u, &r0) ==
                  QW_STATUS_OK &&
              qwimage_edit_snapshot_instance_raster(cur, 1u, &r1) ==
                  QW_STATUS_OK &&
              pre0.pixels == r0.pixels && pre1.pixels == r1.pixels,
          "fully contained crop keeps resource objects shared");
    CHECK(instance_is(cur, 0u, "first", "source", 0, 0, 0, W, H, 2u) &&
              instance_is(cur, 1u, "second", "source", 40, 5, 1, W, H, 2u),
          "full crop preserves placement fields");
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);

    /* Invalid rectangles leave state/history untouched. */
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "crop3 create");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "crop3 pre");
    CHECK(qwimage_edit_crop(edit, -1, 0, 1u, 1u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "crop negative x rejected");
    CHECK(qwimage_edit_crop(edit, 0, -1, 1u, 1u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "crop negative y rejected");
    CHECK(qwimage_edit_crop(edit, 0, 0, 0u, 1u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "crop zero width rejected");
    CHECK(qwimage_edit_crop(edit, 0, 0, W, 0u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "crop zero height rejected");
    CHECK(qwimage_edit_crop(edit, 1, 0, W, H) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "crop beyond canvas rejected");
    CHECK(qwimage_edit_crop(edit, 0, 0, W, H) == QW_STATUS_OK,
          "valid full crop");
    {
        QwImageEditHistoryInfo hist;
        CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
                  hist.undo_depth == 1u,
              "rejected crops push no history");
    }
    CHECK(qwimage_edit_crop(NULL, 0, 0, 1u, 1u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "crop null edit");
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);
}

static void test_scale(void)
{
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *pre = NULL, *cur = NULL;
    QwImagePixels r0, r1;
    uint8_t tight[W * H * 4u];
    uint8_t *expected = NULL;
    uint32_t ew = 0u, eh = 0u;
    uint64_t base;
    QwImageEditHistoryInfo hist;

    fill_rgba(tight, W, H, (size_t)W * 4u);
    base = fnv_rgba(tight, W, H, (size_t)W * 4u);
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "scale create");
    CHECK(qwimage_edit_duplicate(edit, "first", 40, 5, NULL) ==
              QW_STATUS_OK,
          "scale duplicate");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "scale pre");
    CHECK(qwimage_edit_scale(edit, 1u, 2u) == QW_STATUS_OK, "scale 1/2");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "scale cur");
    CHECK(info_is(cur, 39u, 14u, 2u), "scale 1/2 canvas 39x14");
    CHECK(instance_is(cur, 0u, "first", "source", 0, 0, 0, 19u, 12u, 2u) &&
              instance_is(cur, 1u, "second", "source", 20, 2, 1, 19u, 12u,
                          2u),
          "scale 1/2 placement positions and sharing");
    CHECK(qwimage_edit_snapshot_instance_raster(cur, 0u, &r0) ==
              QW_STATUS_OK &&
              qwimage_edit_snapshot_instance_raster(cur, 1u, &r1) ==
                  QW_STATUS_OK &&
              r0.pixels == r1.pixels,
          "scaled placements share one resource");
    expected = scale_reference(tight, W, H, 1u, 2u, &ew, &eh);
    CHECK(expected != NULL && ew == 19u && eh == 12u &&
              raster_hash(cur, 0u) ==
                  fnv_rgba(expected, ew, eh, ew * 4u),
          "scale 1/2 pixels match independent reference");
    free(expected);
    expected = NULL;
    CHECK(info_is(pre, 77u, 28u, 2u) &&
              instance_is(pre, 0u, "first", "source", 0, 0, 0, W, H, 2u),
          "pre-scale snapshot unchanged");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "undo scale");
    qwimage_edit_snapshot_release(cur);
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "post undo");
    CHECK(info_is(cur, 77u, 28u, 2u) &&
              instance_is(cur, 0u, "first", "source", 0, 0, 0, W, H, 2u) &&
              raster_hash(cur, 0u) == base,
          "undo restores unscaled state/pixels");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 1u,
          "undo removes scale history entry");
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);

    /* 2x upscale and exact 1:1 copy. */
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "scale2 create");
    CHECK(qwimage_edit_scale(edit, 2u, 1u) == QW_STATUS_OK, "scale 2/1");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "scale2 snap");
    CHECK(info_is(cur, 74u, 46u, 1u) &&
              instance_is(cur, 0u, "first", "source", 0, 0, 0, 74u, 46u, 1u),
          "2x canvas/resource dims");
    expected = scale_reference(tight, W, H, 2u, 1u, &ew, &eh);
    CHECK(expected != NULL && ew == 74u && eh == 46u &&
              raster_hash(cur, 0u) ==
                  fnv_rgba(expected, ew, eh, ew * 4u),
          "2x pixels match independent reference");
    free(expected);
    expected = NULL;
    qwimage_edit_snapshot_release(cur);
    CHECK(qwimage_edit_scale(edit, 1u, 1u) == QW_STATUS_OK, "scale 1/1");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "scale 1/1 snap");
    CHECK(info_is(cur, 74u, 46u, 1u), "1/1 keeps dims");
    expected = scale_reference(tight, W, H, 2u, 1u, &ew, &eh);
    CHECK(expected != NULL && raster_hash(cur, 0u) ==
                                  fnv_rgba(expected, ew, eh, ew * 4u),
          "1/1 copies pixels exactly");
    free(expected);
    expected = NULL;
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_release(edit);

    /* Invalid ratios/limits. */
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "scale3 create");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "scale3 pre");
    CHECK(qwimage_edit_scale(edit, 0u, 1u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "zero numerator rejected");
    CHECK(qwimage_edit_scale(edit, 1u, 0u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "zero denominator rejected");
    CHECK(qwimage_edit_scale(NULL, 1u, 1u) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "scale null edit");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 0u,
          "failed scales push no history");
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);

    {
        QwImageEditOptions options;
        qwimage_edit_options_init(&options);
        options.max_dimension = 40u;
        CHECK(make_edit(&options, &edit, NULL) == QW_STATUS_OK,
              "scale limit create");
        CHECK(qwimage_edit_scale(edit, 2u, 1u) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT,
              "scale beyond max_dimension");
        CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "limit snap");
        CHECK(info_is(cur, W, H, 1u), "failed scale leaves state");
        qwimage_edit_snapshot_release(cur);
        qwimage_edit_release(edit);
    }
}

static void test_create_parts(void)
{
    uint8_t pat_a[8u * 6u * 4u];
    uint8_t pat_b[8u * 6u * 4u];
    QwImageEditResourcePart resources[3];
    QwImageEditPlacementPart placements[2];
    QwImageEditParts parts;
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *snap = NULL, *pre = NULL;
    QwImageEditCanvasInfo info;
    QwImageEditInstanceInfo inst;
    QwImagePixels raster;
    uint8_t badbuf[8u * 6u * 4u];

    fill_rgba(pat_a, 8u, 6u, 8u * 4u);
    fill_rgba(pat_b, 8u, 6u, 8u * 4u);
    memset(resources, 0, sizeof(resources));
    resources[0].id = "r1";
    resources[0].rgba = pat_a;
    resources[0].width = 8u;
    resources[0].height = 6u;
    resources[1].id = "r2";
    resources[1].rgba = pat_b;
    resources[1].width = 8u;
    resources[1].height = 6u;
    resources[2].id = "unused";
    resources[2].rgba = pat_a;
    resources[2].width = 8u;
    resources[2].height = 6u;
    memset(placements, 0, sizeof(placements));
    placements[0].id = "p2";
    placements[0].resource_index = 1u;
    placements[0].x = 8;
    placements[0].y = 0;
    placements[0].order = 5;
    placements[1].id = "p1";
    placements[1].resource_index = 0u;
    placements[1].x = 0;
    placements[1].y = 0;
    placements[1].order = 1;
    memset(&parts, 0, sizeof(parts));
    parts.canvas_id = "custom";
    parts.width = 16u;
    parts.height = 12u;
    parts.source_format = 7u;
    parts.exif_orientation = 6u;
    parts.metadata_discarded = 1u;
    parts.resources = resources;
    parts.resource_count = 3u;
    parts.placements = placements;
    parts.placement_count = 2u;

    CHECK(qwimage_edit_create_parts(&parts, NULL, &edit) == QW_STATUS_OK &&
              edit != NULL,
          "create parts");
    CHECK(qwimage_edit_snapshot(edit, &snap) == QW_STATUS_OK, "parts snap");
    CHECK(qwimage_edit_snapshot_info(snap, &info) == QW_STATUS_OK &&
              strcmp(info.canvas_id, "custom") == 0 && info.width == 16u &&
              info.height == 12u && info.instance_count == 2u &&
              info.source_format == 7u && info.exif_orientation == 6u &&
              info.metadata_discarded == 1u,
          "parts canvas/provenance info");
    CHECK(instance_is(snap, 0u, "p1", "r1", 0, 0, 1, 8u, 6u, 1u) &&
              instance_is(snap, 1u, "p2", "r2", 8, 0, 5, 8u, 6u, 1u),
          "parts sorted by paint order");
    CHECK(raster_hash(snap, 0u) ==
                  fnv_rgba(pat_a, 8u, 6u, 8u * 4u) &&
              raster_hash(snap, 1u) ==
                  fnv_rgba(pat_b, 8u, 6u, 8u * 4u),
          "parts raster pixels copied");
    CHECK(qwimage_edit_snapshot_instance_raster(snap, 0u, &raster) ==
              QW_STATUS_OK &&
              raster.pixels != pat_a,
          "builder copies pixels instead of retaining caller memory");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "parts pre");
    CHECK(qwimage_edit_duplicate(edit, "p1", 0, 6, &inst) == QW_STATUS_OK &&
              strcmp(inst.id, "p1-copy") == 0 &&
              inst.resource_refs == 2u && inst.order == 6,
          "duplicate in built state uses -copy id");
    CHECK(info_is_canvas(pre, "custom", 16u, 12u, 2u),
          "pre snapshot unchanged");
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_snapshot_release(snap);
    qwimage_edit_release(edit);
    edit = NULL;

    /* Empty placement list is a valid built state. */
    parts.placements = NULL;
    parts.placement_count = 0u;
    parts.resource_count = 0u;
    parts.resources = NULL;
    CHECK(qwimage_edit_create_parts(&parts, NULL, &edit) == QW_STATUS_OK,
          "create parts with zero placements");
    CHECK(qwimage_edit_snapshot(edit, &snap) == QW_STATUS_OK, "empty snap");
    CHECK(info_is_canvas(snap, "custom", 16u, 12u, 0u),
          "empty canvas info");
    qwimage_edit_snapshot_release(snap);
    qwimage_edit_release(edit);
    edit = NULL;

    /* Invalid parts are rejected atomically with *out reset to NULL. */
    memset(&parts, 0, sizeof(parts));
    parts.canvas_id = "custom";
    parts.width = 16u;
    parts.height = 12u;
    parts.resources = resources;
    parts.resource_count = 2u;
    parts.placements = placements;
    parts.placement_count = 2u;
    {
        QwImageEditResourcePart dup_res[2];
        QwImageEditPlacementPart bad_place[2];
        QwImageEdit *probe;
        QwImageEditResourcePart big_res[1];

        dup_res[0] = resources[0];
        dup_res[1] = resources[0];
        parts.resources = dup_res;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "duplicate resource ids rejected");

        parts.resources = resources;
        bad_place[0] = placements[0];
        bad_place[1] = placements[1];
        bad_place[0].id = "r1";
        parts.placements = bad_place;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "placement id colliding with resource rejected");

        bad_place[0] = placements[0];
        bad_place[1] = placements[1];
        bad_place[1].order = bad_place[0].order;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "duplicate paint orders rejected");

        bad_place[0] = placements[0];
        bad_place[1] = placements[1];
        bad_place[1].x = 9;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "placement outside canvas rejected");

        bad_place[0] = placements[0];
        bad_place[1] = placements[1];
        bad_place[0].resource_index = 5u;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "bad resource index rejected");
        parts.placements = placements;

        big_res[0].id = "big";
        big_res[0].rgba = badbuf;
        big_res[0].width = QWIMAGE_EDIT_HARD_MAX_DIMENSION + 1u;
        big_res[0].height = 1u;
        parts.resources = big_res;
        parts.resource_count = 1u;
        parts.placements = NULL;
        parts.placement_count = 0u;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT &&
                  probe == NULL,
              "resource pixel limit rejected");

        parts.canvas_id = "";
        parts.resources = NULL;
        parts.resource_count = 0u;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "empty canvas id rejected");
        parts.canvas_id = "custom";
        parts.width = 0u;
        probe = (QwImageEdit *)&parts;
        CHECK(qwimage_edit_create_parts(&parts, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "zero canvas width rejected");
        CHECK(qwimage_edit_create_parts(NULL, NULL, &probe) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  probe == NULL,
              "null parts rejected");
    }
    (void)raster;
}

static void test_crop_late_order_ids(void)
{
    uint8_t pat_a[5u * 3u * 4u];
    uint8_t pat_b[2u * 2u * 4u];
    QwImageEditResourcePart resources[2];
    QwImageEditPlacementPart placements[4];
    QwImageEditParts parts;
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *snap = NULL;
    uint8_t *expected = NULL;

    fill_rgba(pat_a, 5u, 3u, 5u * 4u);
    fill_rgba(pat_b, 2u, 2u, 2u * 4u);
    memset(resources, 0, sizeof(resources));
    resources[0].id = "source";
    resources[0].rgba = pat_a;
    resources[0].width = 5u;
    resources[0].height = 3u;
    resources[1].id = "source-crop-2-0-3-3";
    resources[1].rgba = pat_b;
    resources[1].width = 2u;
    resources[1].height = 2u;
    memset(placements, 0, sizeof(placements));
    placements[0].id = "first";
    placements[0].resource_index = 0u;
    placements[0].order = 0;
    placements[1].id = "second";
    placements[1].resource_index = 0u;
    placements[1].x = 6;
    placements[1].order = 1;
    placements[2].id = "second-3";
    placements[2].resource_index = 0u;
    placements[2].y = 3;
    placements[2].order = 2;
    placements[3].id = "holder";
    placements[3].resource_index = 1u;
    placements[3].x = 8;
    placements[3].y = 4;
    placements[3].order = 4;
    memset(&parts, 0, sizeof(parts));
    parts.canvas_id = "canvas";
    parts.width = 12u;
    parts.height = 6u;
    parts.resources = resources;
    parts.resource_count = 2u;
    parts.placements = placements;
    parts.placement_count = 4u;
    CHECK(qwimage_edit_create_parts(&parts, NULL, &edit) == QW_STATUS_OK,
          "late-order builder state");
    CHECK(qwimage_edit_crop(edit, 2, 0, 10u, 6u) == QW_STATUS_OK,
          "late-order crop");
    CHECK(qwimage_edit_snapshot(edit, &snap) == QW_STATUS_OK,
          "late-order snapshot");
    CHECK(info_is(snap, 10u, 6u, 4u), "late-order canvas");
    CHECK(instance_is(snap, 0u, "first", "source-crop-2-0-3-3-2", 0, 0, 0,
                      3u, 3u, 2u),
          "derived crop id avoids a later-order kept resource id");
    CHECK(instance_is(snap, 1u, "second", "source", 4, 0, 1, 5u, 3u, 1u),
          "fully contained later placement keeps source");
    CHECK(instance_is(snap, 2u, "second-3", "source-crop-2-0-3-3-2", 0, 3, 2,
                      3u, 3u, 2u),
          "same crop shares the derived resource");
    CHECK(instance_is(snap, 3u, "holder", "source-crop-2-0-3-3", 6, 4, 4,
                      2u, 2u, 1u),
          "later-order holder keeps its distinct resource id");
    expected = crop_reference(pat_a, 5u, 3u, 2u, 0u, 3u, 3u);
    CHECK(expected != NULL &&
              raster_hash(snap, 0u) ==
                  fnv_rgba(expected, 3u, 3u, 3u * 4u),
          "derived crop pixels");
    CHECK(raster_hash(snap, 3u) == fnv_rgba(pat_b, 2u, 2u, 2u * 4u),
          "holder pixels unchanged");
    {
        QwImagePixels r0, r2;
        CHECK(qwimage_edit_snapshot_instance_raster(snap, 0u, &r0) ==
                  QW_STATUS_OK &&
                  qwimage_edit_snapshot_instance_raster(snap, 2u, &r2) ==
                      QW_STATUS_OK &&
                  r0.pixels == r2.pixels,
              "same derived crop shares raster pointer");
    }
    free(expected);
    qwimage_edit_snapshot_release(snap);
    qwimage_edit_release(edit);
}

int main(void)
{
    test_create_and_snapshot();
    test_create_source_provenance();
    test_duplicate_grayscale_undo();
    test_rotate();
    test_errors_limits();
    test_history_depth();
    test_crop();
    test_scale();
    test_create_parts();
    test_crop_late_order_ids();
    if (failures != 0) {
        fprintf(stderr, "image_edit_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("image_edit_test passed\n");
    return 0;
}
