/* ALG3 Phase B B2: Image arbitrary-angle rotation tests. */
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

static int info_is(const QwImageEditSnapshot *snap, uint32_t w, uint32_t h,
                   uint32_t count)
{
    QwImageEditCanvasInfo info;

    if (qwimage_edit_snapshot_info(snap, &info) != QW_STATUS_OK) {
        return 0;
    }
    return strcmp(info.canvas_id, "canvas") == 0 && info.width == w &&
           info.height == h && info.instance_count == count;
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

static int cancel_now(void *context)
{
    (void)context;
    return 1;
}

static void test_rotate_angle(void)
{
    QwImageEdit *edit = NULL;
    QwImageEditSnapshot *pre = NULL, *cur = NULL;
    QwImageEditRotateAngleOptions options;
    QwImageEditHistoryInfo hist;
    QwImagePixels raster;
    uint8_t tight[W * H * 4u];
    uint8_t *expected = NULL;
    uint32_t ew = 0u, eh = 0u;
    uint64_t base;

    fill_rgba(tight, W, H, (size_t)W * 4u);
    base = fnv_rgba(tight, W, H, (size_t)W * 4u);
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "angle create");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "angle pre");
    /* 0 and 360 are no-ops without adding history. */
    CHECK(qwimage_edit_rotate_angle(edit, 0.0, NULL) == QW_STATUS_OK,
          "angle zero no-op");
    CHECK(qwimage_edit_rotate_angle(edit, 360.0, NULL) == QW_STATUS_OK,
          "angle 360 no-op");
    CHECK(qwimage_edit_rotate_angle(edit, -720.0, NULL) == QW_STATUS_OK,
          "angle -720 no-op");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 0u,
          "zero-turn angles add no history");

    /* Exact 90-degree route is the lossless quarter-turn path. */
    CHECK(qwimage_edit_rotate_angle(edit, 90.0, NULL) == QW_STATUS_OK,
          "angle 90 route");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "angle 90 snap");
    CHECK(info_is(cur, H, W, 1u) &&
              instance_is(cur, 0u, "first", "source", 0, 0, 0, H, W, 1u),
          "angle 90 geometry equals quarter-turn");
    expected = rotate_reference(tight, W, H, 1u, &ew, &eh);
    CHECK(expected != NULL && ew == H && eh == W &&
              raster_hash(cur, 0u) ==
                  fnv_rgba(expected, ew, eh, ew * 4u),
          "angle 90 pixels equal lossless quarter reference");
    free(expected);
    expected = NULL;
    qwimage_edit_snapshot_release(cur);
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "angle undo");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "angle undo snap");
    CHECK(info_is(cur, W, H, 1u) && raster_hash(cur, 0u) == base,
          "angle 90 undo restores state");
    qwimage_edit_snapshot_release(cur);
    /* Negative angle -90 normalizes to 270. */
    CHECK(qwimage_edit_rotate_angle(edit, -90.0, NULL) == QW_STATUS_OK,
          "angle -90 route");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "angle -90 snap");
    CHECK(info_is(cur, H, W, 1u) &&
              instance_is(cur, 0u, "first", "source", 0, 0, 0, H, W, 1u),
          "angle -90 geometry");
    expected = rotate_reference(tight, W, H, 3u, &ew, &eh);
    CHECK(expected != NULL &&
              raster_hash(cur, 0u) ==
                  fnv_rgba(expected, ew, eh, ew * 4u),
          "angle -90 pixels equal 270 quarter reference");
    free(expected);
    expected = NULL;
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_release(edit);
    qwimage_edit_snapshot_release(pre);

    /* Non-multiple angle: symmetric bounds, sharing, placement centres. */
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "angle45 create");
    CHECK(qwimage_edit_duplicate(edit, "first", 5, 0, NULL) ==
              QW_STATUS_OK,
          "angle45 duplicate");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "angle45 pre");
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, NULL) == QW_STATUS_OK,
          "angle 45 rotate");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "angle45 snap");
    CHECK(info_is(cur, 46u, 46u, 2u), "angle 45 symmetric canvas 46x46");
    CHECK(instance_is(cur, 0u, "first", "source", 0, 0, 0, 43u, 43u, 2u) &&
              instance_is(cur, 1u, "second", "source", 3, 3, 1, 43u, 43u, 2u),
          "angle 45 resource bounds and rotated placement centres");
    {
        QwImagePixels r0, r1;
        CHECK(qwimage_edit_snapshot_instance_raster(cur, 0u, &r0) ==
                  QW_STATUS_OK &&
                  qwimage_edit_snapshot_instance_raster(cur, 1u, &r1) ==
                      QW_STATUS_OK &&
                  r0.pixels == r1.pixels && r0.width == 43u &&
                  r0.height == 43u,
              "angle 45 shared rotated resource");
        CHECK(r0.pixels[3] == 0u, "angle 45 transparent corner fill");
        CHECK(fnv_rgba(r0.pixels, r0.width, r0.height, r0.stride) != base,
              "angle 45 resampled pixels differ from source");
    }
    CHECK(info_is(pre, 42u, 23u, 2u), "angle45 pre snapshot unchanged");
    qwimage_edit_snapshot_release(cur);
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "angle45 undo");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "angle45 undo");
    CHECK(info_is(cur, 42u, 23u, 2u) &&
              instance_is(cur, 0u, "first", "source", 0, 0, 0, W, H, 2u) &&
              raster_hash(cur, 0u) == base,
          "angle45 undo restores unrotated state");
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);

    /* Sampling options, cancellation, limits and invalid arguments. */
    CHECK(make_edit(NULL, &edit, NULL) == QW_STATUS_OK, "angle err create");
    CHECK(qwimage_edit_snapshot(edit, &pre) == QW_STATUS_OK, "angle err pre");
    qwimage_edit_rotate_angle_options_init(&options);
    CHECK(options.struct_size == sizeof(options), "angle options init");
    options.sampling = QWIMAGE_EDIT_ROTATE_NEAREST;
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, &options) == QW_STATUS_OK,
          "angle 45 nearest");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "undo nearest");
    qwimage_edit_rotate_angle_options_init(&options);
    options.sampling = QWIMAGE_EDIT_ROTATE_AREA;
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, &options) == QW_STATUS_OK,
          "angle 45 area");
    CHECK(qwimage_edit_undo(edit) == QW_STATUS_OK, "undo area");
    qwimage_edit_rotate_angle_options_init(&options);
    options.cancel = cancel_now;
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, &options) ==
              QW_STATUS_ERR_CANCELLED,
          "angle 45 pre-cancel");
    qwimage_edit_rotate_angle_options_init(&options);
    options.max_output_bytes = 8u;
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, &options) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "angle output byte cap");
    qwimage_edit_rotate_angle_options_init(&options);
    options.sampling = 99u;
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, &options) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "angle bad sampling");
    qwimage_edit_rotate_angle_options_init(&options);
    options.flags = 1u;
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, &options) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "angle nonzero flags");
    qwimage_edit_rotate_angle_options_init(&options);
    options.struct_size = 1u;
    CHECK(qwimage_edit_rotate_angle(edit, 45.0, &options) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "angle bad struct_size");
    {
        double nan_angle = NAN;
        CHECK(qwimage_edit_rotate_angle(edit, nan_angle, NULL) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "angle NaN rejected");
    }
    CHECK(qwimage_edit_rotate_angle(NULL, 45.0, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "angle null edit");
    CHECK(qwimage_edit_snapshot(edit, &cur) == QW_STATUS_OK, "angle err snap");
    CHECK(info_is(cur, W, H, 1u) && raster_hash(cur, 0u) == base,
          "failed angle rotations leave state");
    CHECK(qwimage_edit_history_info(edit, &hist) == QW_STATUS_OK &&
              hist.undo_depth == 0u,
          "failed angle rotations add no history");
    qwimage_edit_snapshot_release(cur);
    qwimage_edit_snapshot_release(pre);
    qwimage_edit_release(edit);
}


int main(void)
{
    test_rotate_angle();
    if (failures != 0) {
        fprintf(stderr, "image_edit_angle_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("image_edit_angle_test passed\n");
    return 0;
}
