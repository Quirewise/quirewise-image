/*
 * WebP still-image and animation adapter tests.
 *
 * The in-tree WebP codec and animation compositor were replaced by the
 * standalone quirewise-webp package . These tests exercise
 * Image's side of that boundary only:
 *
 *   - public still decode through qwimage_pixels_decode (RGB24 / RGBA32,
 *     transparency preserved, no white compositing);
 *   - the internal WebP animation hooks in image_sequence.h, which are a thin
 *     adapter over qwwebp_animation_* and hand frame access to the sequence
 *     workstream;
 *   - the old RGB24-over-white goldens, which are unchanged by the migration
 *     and remain the compatibility contract for qwimage_webp_animation_read;
 *   - malformed/truncated input, resource limits and deterministic mutation.
 *
 * Deep VP8/VP8L/ALPH white-box coverage (macroblock reconstruction, raw alpha
 * filters, ...) now lives in the standalone package test suite
 * (quirewise_webp_codec_test / quirewise_webp_public_test); Image no longer
 * compiles package internals.
 */

#include "image_internal.h"
#include "image_sequence.h"

#include <quirewise/image/pixels.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR
#define QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "tests/data/webp"
#endif

static int failures = 0;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);               \
            fprintf(stderr, __VA_ARGS__);                                      \
            fprintf(stderr, "\n");                                             \
            failures += 1;                                                     \
        }                                                                      \
    } while (0)

static int read_fixture(const char *name, uint8_t **out_bytes,
                        size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *bytes;
    int written;

    written = snprintf(path, sizeof(path), "%s/%s",
                       QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR, name);
    if (written < 0 || (size_t)written >= sizeof(path)) return 0;
    file = fopen(path, "rb");
    if (file == NULL) {
        fprintf(stderr, "webp_animation_test: cannot open %s\n", path);
        return 0;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 0;
    }
    length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 0;
    }
    bytes = (uint8_t *)malloc((size_t)length);
    if (bytes == NULL || fread(bytes, 1u, (size_t)length, file) !=
                               (size_t)length) {
        free(bytes);
        fclose(file);
        return 0;
    }
    fclose(file);
    *out_bytes = bytes;
    *out_size = (size_t)length;
    return 1;
}

static uint64_t checksum(const uint8_t *bytes, size_t size)
{
    uint64_t value = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < size; ++i) {
        value ^= bytes[i];
        value *= UINT64_C(1099511628211);
    }
    return value;
}

/* Legacy RGB24-over-white composite of an RGBA snapshot: the exact formula of
 * qwimage_webp_animation_read before the standalone package migration. */
static uint64_t white_composite_checksum(const uint8_t *rgba, size_t pixels)
{
    uint64_t value = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < pixels; ++i) {
        uint32_t alpha = rgba[i * 4u + 3u];
        size_t channel;
        for (channel = 0u; channel < 3u; ++channel) {
            uint32_t color = rgba[i * 4u + channel];
            uint8_t out = (uint8_t)((color * alpha +
                                     255u * (255u - alpha) + 127u) /
                                    255u);
            value ^= out;
            value *= UINT64_C(1099511628211);
        }
    }
    return value;
}

static uint32_t read_u32_le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void write_u32_le(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static uint32_t mutation_next(uint32_t *state)
{
    *state = *state * UINT32_C(1664525) + UINT32_C(1013904223);
    return *state;
}

/* ------------------------------------------------------------- stills ---- */

static void test_still_images(void)
{
    static const uint8_t rgba_alpha_expected[32] = {
        0u, 29u, 58u, 87u, 116u, 145u, 174u, 203u,
        47u, 76u, 105u, 134u, 163u, 192u, 221u, 250u,
        94u, 123u, 152u, 181u, 210u, 239u, 12u, 41u,
        141u, 170u, 199u, 228u, 1u, 30u, 59u, 88u
    };
    uint8_t *bytes = NULL;
    size_t size = 0u;
    QwImagePixels image;
    QwStatus status;
    size_t count = 0u;

    /* Opaque lossless still: stays RGB24 with the historical pixel checksum. */
    CHECK(read_fixture("rgb_u1.webp", &bytes, &size), "rgb_u1 fixture");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        CHECK(status == QW_STATUS_OK, "rgb_u1 decode status=%d", (int)status);
        CHECK(image.width == 31u && image.height == 32u &&
                  image.format == QWIMAGE_PIXEL_RGB24 &&
                  image.stride == 31u * 3u && image.size == 31u * 32u * 3u,
              "rgb_u1 shape/format (w=%u h=%u fmt=%d)",
              image.width, image.height, (int)image.format);
        if (status == QW_STATUS_OK && image.pixels != NULL) {
            CHECK(checksum(image.pixels, image.size) ==
                      UINT64_C(5470596801655083028),
                  "rgb_u1 RGB24 golden changed");
        }
        qwimage_pixels_release(&image);
        CHECK(qwimage_pixels_probe(bytes, size) == 1, "rgb_u1 probe");
        CHECK(qwimage_pixels_frame_count(bytes, size, &count) ==
                      QW_STATUS_OK && count == 1u,
              "still WebP frame count is 1");
        free(bytes);
        bytes = NULL;
    }

    /* Lossless alpha still: RGBA32, straight alpha, never composited. */
    CHECK(read_fixture("rgba_lossless.webp", &bytes, &size),
          "rgba_lossless fixture");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        CHECK(status == QW_STATUS_OK, "rgba_lossless decode status=%d",
              (int)status);
        CHECK(image.width == 8u && image.height == 4u &&
                  image.format == QWIMAGE_PIXEL_RGBA32 &&
                  image.size == 8u * 4u * 4u,
              "rgba_lossless RGBA32 shape (fmt=%d)", (int)image.format);
        if (status == QW_STATUS_OK && image.pixels != NULL) {
            CHECK(checksum(image.pixels, image.size) ==
                      UINT64_C(9196594025185228323),
                  "rgba_lossless RGBA golden changed");
            CHECK(white_composite_checksum(image.pixels, 8u * 4u) ==
                      UINT64_C(3875992943014453876),
                  "rgba_lossless white composite != legacy RGB24 golden");
            for (uint32_t y = 0u; y < 4u; ++y) {
                for (uint32_t x = 0u; x < 8u; ++x) {
                    size_t index = ((size_t)y * 8u + x) * 4u;
                    uint8_t expected[4] = {
                        (uint8_t)(x * 31u + y * 7u),
                        (uint8_t)(y * 61u + x * 9u),
                        (uint8_t)(x * 17u + y * 43u),
                        (uint8_t)(x * 29u + y * 47u)
                    };
                    CHECK(memcmp(image.pixels + index, expected, 4u) == 0,
                          "rgba_lossless pixel (%u,%u) alpha/value changed",
                          x, y);
                }
            }
        }
        qwimage_pixels_release(&image);
        free(bytes);
        bytes = NULL;
    }

    /* VP8 + ALPH still: RGBA32, alpha plane matches the historical fixture. */
    CHECK(read_fixture("rgba_alpha.webp", &bytes, &size),
          "rgba_alpha fixture");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        CHECK(status == QW_STATUS_OK, "rgba_alpha decode status=%d",
              (int)status);
        CHECK(image.width == 8u && image.height == 4u &&
                  image.format == QWIMAGE_PIXEL_RGBA32 &&
                  image.size == 8u * 4u * 4u,
              "rgba_alpha RGBA32 shape (fmt=%d)", (int)image.format);
        if (status == QW_STATUS_OK && image.pixels != NULL) {
            uint8_t alpha_plane[32];
            size_t i;
            CHECK(checksum(image.pixels, image.size) ==
                      UINT64_C(17537331572798803375),
                  "rgba_alpha RGBA golden changed");
            CHECK(white_composite_checksum(image.pixels, 8u * 4u) ==
                      UINT64_C(16152885979878361395),
                  "rgba_alpha white composite != legacy RGB24 golden");
            for (i = 0u; i < 32u; ++i) {
                alpha_plane[i] = image.pixels[i * 4u + 3u];
            }
            CHECK(memcmp(alpha_plane, rgba_alpha_expected, 32u) == 0,
                  "ALPH alpha plane changed");
            CHECK(checksum(alpha_plane, 32u) ==
                      UINT64_C(3807058776228185547),
                  "ALPH alpha plane golden changed");
        }
        qwimage_pixels_release(&image);
        free(bytes);
        bytes = NULL;
    }

    /* Still with ICCP/EXIF/XMP chunks present: decodes as a still RGB24 image;
     * metadata payloads are presence-only in the package and not interpreted. */
    CHECK(read_fixture("still_metadata.webp", &bytes, &size),
          "still_metadata fixture");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        CHECK(status == QW_STATUS_OK &&
                  image.width == 31u && image.height == 32u &&
                  image.format == QWIMAGE_PIXEL_RGB24 &&
                  image.pixels != NULL,
              "still_metadata decode (status=%d fmt=%d)", (int)status,
              (int)image.format);
        qwimage_pixels_release(&image);
        free(bytes);
        bytes = NULL;
    }

    /* Animated containers are never decoded as a still image. */
    {
        static const char *const animated[] = {
            "rgb_frames_u1.webp", "vp8_context_animation.webp",
            "anim_blend_dispose.webp"
        };
        size_t i;
        for (i = 0u; i < sizeof(animated) / sizeof(animated[0]); ++i) {
            CHECK(read_fixture(animated[i], &bytes, &size),
                  "animated fixture %s", animated[i]);
            if (bytes == NULL) continue;
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode(bytes, size, &image);
            CHECK(status == QW_STATUS_ERR_UNSUPPORTED && image.pixels == NULL &&
                      image.size == 0u,
                  "%s static decode must be UNSUPPORTED (status=%d)",
                  animated[i], (int)status);
            qwimage_pixels_release(&image);
            {
                QwImageWebpAnimation *animation = (QwImageWebpAnimation *)0x1;
                size_t frames = 77u;
                int rc = qwimage_webp_animation_create(bytes, size, &animation,
                                                       &frames);
                CHECK(rc == QW_STATUS_OK && animation != NULL && frames > 1u,
                      "%s animation create rc=%d frames=%zu", animated[i],
                      rc, frames);
                qwimage_webp_animation_free(animation);
            }
            free(bytes);
            bytes = NULL;
        }
    }

    /* A still WebP is not an animation: the animation hook rejects it. */
    {
        QwImageWebpAnimation *animation = (QwImageWebpAnimation *)0x1;
        size_t frames = 77u;
        int rc;
        CHECK(read_fixture("rgb_u1.webp", &bytes, &size), "rgb_u1 fixture");
        if (bytes != NULL) {
            rc = qwimage_webp_animation_create(bytes, size, &animation,
                                               &frames);
            CHECK(rc == QW_STATUS_ERR_UNSUPPORTED && animation == NULL &&
                      frames == 0u,
                  "still WebP animation create rc=%d", rc);
            qwimage_webp_animation_free(animation);
            free(bytes);
            bytes = NULL;
        }
    }

    printf("webp still: RGB24/RGBA32 alpha preservation and legacy goldens passed\n");
}

/* --------------------------------------------------------- 11-frame VP8L -- */

static void test_lossless_animation(void)
{
    static const uint64_t expected_rgb[11] = {
        UINT64_C(5470596801655083028), UINT64_C(271011114156094671),
        UINT64_C(2682042060637973892), UINT64_C(5051291675727940161),
        UINT64_C(8892731812114302595), UINT64_C(12391003480602562399),
        UINT64_C(5815960801826482567), UINT64_C(15813960959045415402),
        UINT64_C(11722307100702831672), UINT64_C(2998413612456744324),
        UINT64_C(10866955581310141172)
    };
    uint8_t *bytes = NULL;
    size_t size = 0u;
    size_t frame_count = 0u;
    QwImageWebpAnimation *animation = NULL;
    uint32_t canvas_width = 0u;
    uint32_t canvas_height = 0u;
    size_t count = 0u;
    uint16_t loop_count = 0xFFFFu;
    uint32_t background = 0u;
    int rc;
    size_t i;

    CHECK(read_fixture("rgb_frames_u1.webp", &bytes, &size),
          "rgb_frames_u1 fixture");
    if (bytes == NULL) return;

    rc = qwimage_webp_animation_create(bytes, size, &animation, &frame_count);
    CHECK(rc == QW_STATUS_OK && animation != NULL && frame_count == 11u,
          "11-frame create rc=%d frames=%zu", rc, frame_count);
    CHECK(qwimage_webp_animation_canvas(animation, &canvas_width,
                                        &canvas_height) == QW_STATUS_OK &&
              canvas_width == 31u && canvas_height == 32u,
          "11-frame canvas %ux%u", canvas_width, canvas_height);
    CHECK(qwimage_webp_animation_loop_count(animation, &loop_count) ==
                  QW_STATUS_OK && loop_count == 0u,
          "11-frame loop=%u", (unsigned)loop_count);
    CHECK(qwimage_webp_animation_background(animation, &background) ==
                  QW_STATUS_OK && background == UINT32_C(0xFFFFFFFF),
          "11-frame background=%08X", background);
    CHECK(qwimage_webp_animation_frame_count(animation, &count) ==
                  QW_STATUS_OK && count == 11u,
          "11-frame frame_count accessor");

    for (i = 0u; i < frame_count; ++i) {
        QwPageImage page;
        QwPageImage rgba;
        QwImageWebpFrameInfo info;
        uint32_t duration = 0u;
        memset(&info, 0, sizeof(info));
        rc = qwimage_webp_animation_frame_info(animation, i, &info);
        CHECK(rc == QW_STATUS_OK && info.x == 0u && info.y == 0u &&
                  info.width == 31u && info.height == 32u &&
                  info.duration_ms == 100u && info.codec == 2 &&
                  info.has_alpha == 0 && info.dispose == 0,
              "11-frame %zu metadata rc=%d rect=%u,%u %ux%u dur=%u codec=%d",
              i, rc, info.x, info.y, info.width, info.height,
              info.duration_ms, info.codec);
        if (i == 0u) {
            CHECK(info.blend == 1, "first frame blend flag");
        }
        rc = qwimage_webp_animation_frame_duration(animation, i, &duration);
        CHECK(rc == QW_STATUS_OK && duration == 100u,
              "11-frame %zu duration rc=%d", i, rc);
        memset(&page, 0, sizeof(page));
        rc = qwimage_webp_animation_read(animation, i, &page);
        CHECK(rc == QW_STATUS_OK && page.kind == QW_PAGE_IMAGE_RGB24 &&
                  page.width == 31u && page.height == 32u &&
                  page.size == 31u * 32u * 3u && page.data != NULL,
              "11-frame %zu read rc=%d", i, rc);
        if (rc == QW_STATUS_OK && page.data != NULL) {
            CHECK(checksum(page.data, page.size) == expected_rgb[i],
                  "11-frame %zu RGB golden changed", i);
        }
        qwimage_release_page(&page);
        memset(&rgba, 0, sizeof(rgba));
        rc = qwimage_webp_animation_read_rgba(animation, i, &rgba);
        CHECK(rc == QW_STATUS_OK && rgba.kind == QW_PAGE_IMAGE_RGBA32 &&
                  rgba.size == 31u * 32u * 4u && rgba.data != NULL,
              "11-frame %zu read_rgba rc=%d", i, rc);
        if (rc == QW_STATUS_OK && rgba.data != NULL) {
            CHECK(white_composite_checksum(rgba.data, 31u * 32u) ==
                      expected_rgb[i],
                  "11-frame %zu RGBA over-white differs from RGB24 golden", i);
        }
        qwimage_release_page(&rgba);
    }

    /* Random access: backward seek replays from frame 0. */
    {
        static const size_t order[] = {10u, 0u, 5u, 2u, 9u, 3u};
        size_t k;
        for (k = 0u; k < sizeof(order) / sizeof(order[0]); ++k) {
            QwPageImage page;
            memset(&page, 0, sizeof(page));
            rc = qwimage_webp_animation_read(animation, order[k], &page);
            CHECK(rc == QW_STATUS_OK && page.data != NULL &&
                      checksum(page.data, page.size) == expected_rgb[order[k]],
                  "random access frame %zu golden", order[k]);
            qwimage_release_page(&page);
        }
    }

    /* Out-of-range and invalid arguments. */
    {
        QwPageImage page;
        QwImageWebpFrameInfo info;
        uint32_t duration = 0u;
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_webp_animation_read(animation, 11u, &page) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT && page.data == NULL,
              "out-of-range read rejects");
        CHECK(qwimage_webp_animation_read_rgba(animation, 11u, &page) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT && page.data == NULL,
              "out-of-range read_rgba rejects");
        CHECK(qwimage_webp_animation_frame_duration(animation, 11u,
                                                    &duration) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT,
              "out-of-range duration rejects");
        CHECK(qwimage_webp_animation_frame_info(animation, 11u, &info) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT,
              "out-of-range frame_info rejects");
    }

    qwimage_webp_animation_free(animation);

    /* Borrowed input: no copy, caller keeps bytes alive until free. */
    {
        QwImageWebpAnimation *borrowed = NULL;
        size_t borrowed_frames = 0u;
        QwPageImage page;
        rc = qwimage_webp_animation_create_borrowed(bytes, size, &borrowed,
                                                    &borrowed_frames);
        CHECK(rc == QW_STATUS_OK && borrowed != NULL &&
                  borrowed_frames == 11u,
              "borrowed create rc=%d frames=%zu", rc, borrowed_frames);
        memset(&page, 0, sizeof(page));
        rc = qwimage_webp_animation_read(borrowed, 0u, &page);
        CHECK(rc == QW_STATUS_OK && page.data != NULL &&
                  checksum(page.data, page.size) == expected_rgb[0],
              "borrowed frame 0 golden");
        qwimage_release_page(&page);
        qwimage_webp_animation_free(borrowed);
    }
    free(bytes);
    printf("webp animation: 11 VP8L frames, 100 ms, RGB/RGBA goldens, random access passed\n");
}

/* ---------------------------------------------------------- 3-frame VP8 --- */

static void test_lossy_vp8_animation(void)
{
    static const uint64_t expected_rgb[3] = {
        UINT64_C(12616517728337661522), UINT64_C(12738557293009468166),
        UINT64_C(10601102309909307404)
    };
    static const uint32_t expected_duration[3] = {100u, 120u, 140u};
    uint8_t *bytes = NULL;
    size_t size = 0u;
    size_t frame_count = 0u;
    QwImageWebpAnimation *animation = NULL;
    QwImageWebpFrameInfo info;
    uint16_t loop_count = 0u;
    int rc;
    size_t i;

    CHECK(read_fixture("vp8_context_animation.webp", &bytes, &size),
          "vp8_context_animation fixture");
    if (bytes == NULL) return;
    rc = qwimage_webp_animation_create(bytes, size, &animation, &frame_count);
    CHECK(rc == QW_STATUS_OK && animation != NULL && frame_count == 3u,
          "3-frame create rc=%d frames=%zu", rc, frame_count);
    CHECK(qwimage_webp_animation_loop_count(animation, &loop_count) ==
                  QW_STATUS_OK && loop_count == 2u,
          "3-frame loop=%u", (unsigned)loop_count);
    for (i = 0u; i < 3u; ++i) {
        QwPageImage page;
        uint32_t duration = 0u;
        memset(&info, 0, sizeof(info));
        rc = qwimage_webp_animation_frame_info(animation, i, &info);
        CHECK(rc == QW_STATUS_OK && info.codec == 1 && info.width == 64u &&
                  info.height == 64u && info.x == 0u && info.y == 0u &&
                  info.duration_ms == expected_duration[i],
              "3-frame %zu info rc=%d codec=%d %ux%u dur=%u", i, rc,
              info.codec, info.width, info.height, info.duration_ms);
        CHECK(qwimage_webp_animation_frame_duration(animation, i, &duration) ==
                      QW_STATUS_OK && duration == expected_duration[i],
              "3-frame %zu duration", i);
        memset(&page, 0, sizeof(page));
        rc = qwimage_webp_animation_read(animation, i, &page);
        CHECK(rc == QW_STATUS_OK && page.kind == QW_PAGE_IMAGE_RGB24 &&
                  page.width == 64u && page.height == 64u &&
                  page.size == 64u * 64u * 3u && page.data != NULL &&
                  checksum(page.data, page.size) == expected_rgb[i],
              "3-frame %zu RGB golden rc=%d", i, rc);
        qwimage_release_page(&page);
        memset(&page, 0, sizeof(page));
        rc = qwimage_webp_animation_read_rgba(animation, i, &page);
        CHECK(rc == QW_STATUS_OK && page.kind == QW_PAGE_IMAGE_RGBA32 &&
                  page.size == 64u * 64u * 4u && page.data != NULL &&
                  white_composite_checksum(page.data, 64u * 64u) ==
                      expected_rgb[i],
              "3-frame %zu RGBA golden rc=%d", i, rc);
        qwimage_release_page(&page);
    }
    /* Backward seek to frame 0 reproduces the first golden. */
    {
        QwPageImage page;
        memset(&page, 0, sizeof(page));
        rc = qwimage_webp_animation_read(animation, 0u, &page);
        CHECK(rc == QW_STATUS_OK &&
                  checksum(page.data, page.size) == expected_rgb[0],
              "3-frame reset golden");
        qwimage_release_page(&page);
    }
    qwimage_webp_animation_free(animation);
    free(bytes);
    printf("webp animation: 3 VP8 frames, durations 100/120/140 ms, RGB/RGBA goldens passed\n");
}

/* ------------------------------------------- blend / dispose / background -- */

static void test_animation_composition(void)
{
    static const struct {
        const char *file;
        size_t frames;
        size_t canvas_w;
        size_t canvas_h;
        uint16_t loop;
        uint32_t background;
        int expect_alpha;
        const uint32_t durations[4];
        const uint64_t rgb[4];
        const uint64_t rgba[4];
        const uint32_t rect_x[4];
        const uint32_t rect_y[4];
        const uint32_t rect_w[4];
        const uint32_t rect_h[4];
        const int blend[4];
        const int dispose[4];
    } cases[] = {
        {"anim_blend_dispose.webp", 4u, 6u, 4u, 3u, UINT32_C(0x00000000), 1,
         {100u, 200u, 300u, 400u},
         {UINT64_C(17021588369370809651), UINT64_C(11466450408633500467),
          UINT64_C(151927269059691139), UINT64_C(10627718724260429151)},
         {UINT64_C(1956946257481426875), UINT64_C(9244250556651206587),
          UINT64_C(5581255486557661339), UINT64_C(15465251368675112987)},
         {0u, 0u, 4u, 2u}, {0u, 0u, 2u, 2u}, {2u, 2u, 2u, 2u,},
         {2u, 2u, 2u, 2u}, {0, 0, 1, 1}, {0, 0, 1, 0}},
        {"anim_background.webp", 3u, 4u, 2u, 2u, UINT32_C(0x0A141E28), 1,
         {100u, 200u, 300u, 0u},
         {UINT64_C(18426842436112290067), UINT64_C(9997494152186401299),
          UINT64_C(2113629582108907507), 0u},
         {UINT64_C(12534213460209212507), UINT64_C(15005340682353432411),
          UINT64_C(1307511146693623643), 0u},
         {0u, 0u, 2u, 0u}, {0u, 0u, 0u, 0u}, {2u, 2u, 2u, 0u},
         {2u, 2u, 2u, 0u}, {0, 0, 1, 0}, {0, 1, 0, 0}},
        {"anim_vp8_alpha.webp", 2u, 2u, 2u, 2u, UINT32_C(0x00000000), 1,
         {100u, 200u, 0u, 0u},
         {UINT64_C(3273535673763471187), UINT64_C(9564909969274346684), 0u,
          0u},
         {UINT64_C(8416981828439247794), UINT64_C(5937676008046548131), 0u,
          0u},
         {0u, 0u, 0u, 0u}, {0u, 0u, 0u, 0u}, {2u, 2u, 0u, 0u},
         {2u, 2u, 0u, 0u}, {1, 1, 0, 0}, {0, 0, 0, 0}}
    };
    size_t c;

    for (c = 0u; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        uint8_t *bytes = NULL;
        size_t size = 0u;
        size_t frame_count = 0u;
        QwImageWebpAnimation *animation = NULL;
        uint32_t canvas_w = 0u;
        uint32_t canvas_h = 0u;
        uint32_t background = 0u;
        uint16_t loop = 0xFFFFu;
        int rc;
        size_t i;

        CHECK(read_fixture(cases[c].file, &bytes, &size), "%s fixture",
              cases[c].file);
        if (bytes == NULL) continue;
        rc = qwimage_webp_animation_create(bytes, size, &animation,
                                           &frame_count);
        CHECK(rc == QW_STATUS_OK && animation != NULL &&
                  frame_count == cases[c].frames,
              "%s create rc=%d frames=%zu", cases[c].file, rc, frame_count);
        CHECK(qwimage_webp_animation_canvas(animation, &canvas_w,
                                            &canvas_h) == QW_STATUS_OK &&
                  canvas_w == cases[c].canvas_w &&
                  canvas_h == cases[c].canvas_h,
              "%s canvas %ux%u", cases[c].file, canvas_w, canvas_h);
        CHECK(qwimage_webp_animation_loop_count(animation, &loop) ==
                      QW_STATUS_OK && loop == cases[c].loop,
              "%s loop %u", cases[c].file, (unsigned)loop);
        CHECK(qwimage_webp_animation_background(animation, &background) ==
                      QW_STATUS_OK && background == cases[c].background,
              "%s background %08X", cases[c].file, background);

        for (i = 0u; i < frame_count; ++i) {
            QwImageWebpFrameInfo info;
            QwPageImage rgb;
            QwPageImage rgba;
            const uint8_t *alpha_seen = NULL;
            memset(&info, 0, sizeof(info));
            rc = qwimage_webp_animation_frame_info(animation, i, &info);
            CHECK(rc == QW_STATUS_OK,
                  "%s frame %zu info rc=%d", cases[c].file, i, rc);
            if (rc == QW_STATUS_OK) {
                CHECK(info.x == cases[c].rect_x[i] &&
                          info.y == cases[c].rect_y[i] &&
                          info.width == cases[c].rect_w[i] &&
                          info.height == cases[c].rect_h[i] &&
                          info.duration_ms == cases[c].durations[i] &&
                          info.blend == cases[c].blend[i] &&
                          info.dispose == cases[c].dispose[i],
                      "%s frame %zu rect/duration/blend/dispose mismatch "
                      "(rect=%u,%u %ux%u dur=%u blend=%d dispose=%d)",
                      cases[c].file, i, info.x, info.y, info.width,
                      info.height, info.duration_ms, info.blend,
                      info.dispose);
            }
            memset(&rgb, 0, sizeof(rgb));
            rc = qwimage_webp_animation_read(animation, i, &rgb);
            CHECK(rc == QW_STATUS_OK &&
                      checksum(rgb.data, rgb.size) == cases[c].rgb[i],
                  "%s frame %zu RGB golden rc=%d", cases[c].file, i, rc);
            qwimage_release_page(&rgb);
            memset(&rgba, 0, sizeof(rgba));
            rc = qwimage_webp_animation_read_rgba(animation, i, &rgba);
            CHECK(rc == QW_STATUS_OK &&
                      checksum(rgba.data, rgba.size) == cases[c].rgba[i],
                  "%s frame %zu RGBA golden rc=%d", cases[c].file, i, rc);
            if (rc == QW_STATUS_OK && rgba.data != NULL) {
                CHECK(white_composite_checksum(
                          rgba.data,
                          (size_t)cases[c].canvas_w * cases[c].canvas_h) ==
                          cases[c].rgb[i],
                      "%s frame %zu RGBA over-white != RGB24 golden",
                      cases[c].file, i);
                /* Transparency survives in the RGBA snapshot. */
                if (cases[c].expect_alpha) {
                    size_t pixels = (size_t)cases[c].canvas_w *
                                    cases[c].canvas_h;
                    size_t p;
                    for (p = 0u; p < pixels; ++p) {
                        if (rgba.data[p * 4u + 3u] != 255u) {
                            alpha_seen = rgba.data + p * 4u;
                            break;
                        }
                    }
                    CHECK(alpha_seen != NULL,
                          "%s frame %zu has no translucent/transparent pixel",
                          cases[c].file, i);
                }
            }
            qwimage_release_page(&rgba);
        }
        qwimage_webp_animation_free(animation);
        free(bytes);
        printf("webp composition: %s (%zu frames, canvas %zux%zu, loop %u, bg %08X) passed\n",
               cases[c].file, cases[c].frames, cases[c].canvas_w,
               cases[c].canvas_h, (unsigned)cases[c].loop,
               cases[c].background);
    }
}

/* ------------------------------------------------- malformed and limits --- */

static int expect_static_error(const char *name, const uint8_t *bytes,
                               size_t size, QwStatus expected)
{
    QwImagePixels image;
    QwStatus status;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(bytes, size, &image);
    if (status != expected || image.pixels != NULL || image.size != 0u ||
        image.width != 0u || image.height != 0u) {
        fprintf(stderr, "FAIL: %s: decode status=%d expected=%d\n", name,
                (int)status, (int)expected);
        qwimage_pixels_release(&image);
        return 0;
    }
    return 1;
}

static int expect_animation_error(const char *name, const uint8_t *bytes,
                                  size_t size, QwStatus expected)
{
    QwImageWebpAnimation *animation = (QwImageWebpAnimation *)0x1;
    size_t frames = 99u;
    int rc = qwimage_webp_animation_create(bytes, size, &animation, &frames);
    if (rc != (int)expected || animation != NULL || frames != 0u) {
        fprintf(stderr, "FAIL: %s: animation create rc=%d expected=%d\n",
                name, rc, (int)expected);
        qwimage_webp_animation_free(animation);
        return 0;
    }
    return 1;
}

static void test_malformed_and_limits(void)
{
    static const uint8_t bad_padding_webp[22] = {
        'R', 'I', 'F', 'F', 14u, 0u, 0u, 0u,
        'W', 'E', 'B', 'P', 'J', 'U', 'N', 'K',
        1u, 0u, 0u, 0u, 0x42u, 0x7fu
    };
    uint8_t *valid = NULL;
    uint8_t *mutated = NULL;
    uint8_t *animation = NULL;
    size_t valid_size = 0u;
    size_t animation_size = 0u;
    size_t i;

    CHECK(read_fixture("vp8_quantizer_q5_31x17.webp", &valid, &valid_size),
          "valid still fixture");
    CHECK(read_fixture("rgb_frames_u1.webp", &animation, &animation_size),
          "animation fixture");
    if (valid == NULL || animation == NULL) {
        free(valid);
        free(animation);
        return;
    }
    mutated = (uint8_t *)malloc(valid_size);
    CHECK(mutated != NULL, "mutation buffer");
    if (mutated == NULL) {
        free(valid);
        free(animation);
        return;
    }
    CHECK(expect_static_error("null input", NULL, 0u,
                              QW_STATUS_ERR_INVALID_ARGUMENT),
          "null static decode");
    CHECK(expect_animation_error("null input", NULL, 0u,
                                 QW_STATUS_ERR_INVALID_ARGUMENT),
          "null animation create");
    CHECK(expect_static_error("empty payload", valid, 0u,
                              QW_STATUS_ERR_INVALID_ARGUMENT),
          "empty static decode");
    CHECK(expect_static_error("short payload", valid, 11u,
                              QW_STATUS_ERR_UNSUPPORTED),
          "short static decode");
    CHECK(expect_animation_error("short payload", valid, 11u,
                                 QW_STATUS_ERR_UNSUPPORTED),
          "short animation create");

    memcpy(mutated, valid, valid_size);
    mutated[0] ^= 1u;
    CHECK(expect_static_error("bad RIFF signature", mutated, valid_size,
                              QW_STATUS_ERR_UNSUPPORTED),
          "bad RIFF signature static");
    CHECK(expect_animation_error("bad RIFF signature", mutated, valid_size,
                                 QW_STATUS_ERR_UNSUPPORTED),
          "bad RIFF signature animation");
    memcpy(mutated, valid, valid_size);
    mutated[8] ^= 1u;
    CHECK(expect_static_error("bad WEBP signature", mutated, valid_size,
                              QW_STATUS_ERR_UNSUPPORTED),
          "bad WEBP signature static");
    memcpy(mutated, valid, valid_size);
    mutated[4] |= 1u;
    CHECK(expect_static_error("odd RIFF size", mutated, valid_size,
                              QW_STATUS_ERR_FORMAT),
          "odd RIFF size");
    memcpy(mutated, valid, valid_size);
    write_u32_le(mutated + 4u, UINT32_MAX);
    CHECK(expect_static_error("RIFF size beyond input", mutated, valid_size,
                              QW_STATUS_ERR_FORMAT),
          "RIFF size beyond input");
    memcpy(mutated, valid, valid_size);
    write_u32_le(mutated + 16u, UINT32_MAX);
    CHECK(expect_static_error("chunk size beyond RIFF", mutated, valid_size,
                              QW_STATUS_ERR_FORMAT),
          "chunk size beyond RIFF");
    CHECK(expect_animation_error("chunk size beyond RIFF", mutated,
                                 valid_size, QW_STATUS_ERR_FORMAT),
          "malformed animation container");
    memcpy(mutated, valid, valid_size);
    memcpy(mutated + 12u, "JUNK", 4u);
    CHECK(expect_static_error("unsupported first chunk", mutated, valid_size,
                              QW_STATUS_ERR_FORMAT),
          "unsupported first chunk");
    CHECK(expect_static_error("nonzero odd-chunk padding", bad_padding_webp,
                              sizeof(bad_padding_webp),
                              QW_STATUS_ERR_FORMAT),
          "odd-chunk padding");

    /* Truncated animation inputs never yield a partial animation. */
    for (i = 1u; i < 8u; ++i) {
        size_t cut = animation_size * i / 9u;
        CHECK(expect_animation_error("truncated animation", animation, cut,
                                     QW_STATUS_ERR_FORMAT),
              "truncated animation at %zu bytes", cut);
    }

    /* Oversized animation canvas (VP8X canvas fields at bytes 24..29). */
    {
        uint8_t *resized = (uint8_t *)realloc(mutated, animation_size);
        CHECK(resized != NULL, "resize mutation buffer");
        if (resized != NULL) {
            mutated = resized;
            memcpy(mutated, animation, animation_size);
            mutated[24] = 0xffu;
            mutated[25] = 0xffu;
            mutated[26] = 0xffu;
            CHECK(expect_static_error("oversized animation canvas", mutated,
                                      animation_size,
                                      QW_STATUS_ERR_RESOURCE_LIMIT),
                  "oversized static decode");
            CHECK(expect_animation_error("oversized animation canvas", mutated,
                                         animation_size,
                                         QW_STATUS_ERR_RESOURCE_LIMIT),
                  "oversized canvas animation");
        }
    }

    /* Frame-count limit: build an animation with 4097 ANMF chunks; the
     * package cap is 4096 frames and must report RESOURCE_LIMIT. */
    {
        const size_t frame_limit_plus_one = 4097u;
        size_t riff_end = (size_t)read_u32_le(animation + 4u) + 8u;
        size_t position = 12u;
        size_t prefix_size = 0u;
        size_t frame_offset = 0u;
        size_t frame_chunk_size = 0u;
        uint8_t *many_frames = NULL;
        size_t many_frames_size;

        while (position + 8u <= riff_end && riff_end - position >= 8u) {
            uint32_t payload_size =
                read_u32_le(animation + position + 4u);
            size_t padded_size = (size_t)payload_size +
                                 (size_t)(payload_size & 1u);
            size_t chunk_size = 8u + padded_size;
            if (chunk_size > riff_end - position) break;
            if (memcmp(animation + position, "ANMF", 4u) == 0) {
                prefix_size = position;
                frame_offset = position;
                frame_chunk_size = chunk_size;
                break;
            }
            position += chunk_size;
        }
        CHECK(frame_chunk_size != 0u && frame_chunk_size <=
                  (SIZE_MAX - prefix_size) / frame_limit_plus_one,
              "frame-limit fixture layout");
        if (frame_chunk_size != 0u) {
            many_frames_size = prefix_size +
                               frame_chunk_size * frame_limit_plus_one;
            many_frames = (uint8_t *)malloc(many_frames_size);
            CHECK(many_frames != NULL, "frame-limit allocation");
            if (many_frames != NULL) {
                size_t k;
                memcpy(many_frames, animation, prefix_size);
                for (k = 0u; k < frame_limit_plus_one; ++k) {
                    memcpy(many_frames + prefix_size + k * frame_chunk_size,
                           animation + frame_offset, frame_chunk_size);
                }
                write_u32_le(many_frames + 4u,
                             (uint32_t)(many_frames_size - 8u));
                CHECK(expect_animation_error("animation frame-count limit",
                                             many_frames, many_frames_size,
                                             QW_STATUS_ERR_RESOURCE_LIMIT),
                      "4097-frame cap");
                free(many_frames);
            }
        }
    }

    free(mutated);
    free(animation);
    free(valid);
    printf("webp negatives: malformed/truncated/limits all rejected with expected status\n");
}

static void test_deterministic_mutations(void)
{
    const uint32_t seed = UINT32_C(0x51a9f00d);
    static const char *const fixtures[] = {
        "vp8_quantizer_q5_31x17.webp", "rgba_lossless.webp",
        "rgb_frames_u1.webp", "anim_blend_dispose.webp"
    };
    size_t f;

    for (f = 0u; f < sizeof(fixtures) / sizeof(fixtures[0]); ++f) {
        uint8_t *bytes = NULL;
        size_t size = 0u;
        uint32_t state = seed + (uint32_t)f;
        size_t run;
        size_t accepted = 0u;
        size_t rejected = 0u;
        uint8_t *mutated;

        CHECK(read_fixture(fixtures[f], &bytes, &size), "%s fixture",
              fixtures[f]);
        if (bytes == NULL) continue;
        mutated = (uint8_t *)malloc(size);
        CHECK(mutated != NULL, "mutation buffer");
        if (mutated == NULL) {
            free(bytes);
            continue;
        }
        for (run = 0u; run < 96u; ++run) {
            size_t length = size;
            unsigned flips = 1u + mutation_next(&state) % 4u;
            unsigned k;
            QwImageWebpAnimation *animation = NULL;
            size_t frames = 0u;
            int rc;
            memcpy(mutated, bytes, size);
            if (mutation_next(&state) % 8u == 0u)
                length = 1u + mutation_next(&state) % length;
            for (k = 0u; k < flips && length > 0u; ++k) {
                size_t at = mutation_next(&state) % length;
                mutated[at] ^= (uint8_t)(1u << (mutation_next(&state) % 8u));
            }
            /* Still-path contract: success yields a valid buffer; failure
             * yields zeroed outputs. */
            {
                QwImagePixels image;
                QwStatus status;
                memset(&image, 0, sizeof(image));
                status = qwimage_pixels_decode(mutated, length, &image);
                if (status == QW_STATUS_OK) {
                    CHECK(image.pixels != NULL && image.width > 0u &&
                              image.height > 0u &&
                              image.size == image.stride * image.height,
                          "mutation %s/%zu produced invalid image",
                          fixtures[f], run);
                } else {
                    CHECK(image.pixels == NULL && image.size == 0u,
                          "mutation %s/%zu left partial image",
                          fixtures[f], run);
                }
                qwimage_pixels_release(&image);
            }
            /* Animation-path contract: success exposes a consistent frame
             * count and every frame renders; failure exposes nothing. */
            rc = qwimage_webp_animation_create(mutated, length, &animation,
                                               &frames);
            if (rc == QW_STATUS_OK) {
                size_t index;
                size_t reported = 0u;
                accepted += 1u;
                CHECK(animation != NULL && frames > 0u &&
                          qwimage_webp_animation_frame_count(animation,
                                                             &reported) ==
                              QW_STATUS_OK && reported == frames,
                      "mutation %s/%zu frame count mismatch",
                      fixtures[f], run);
                for (index = 0u; index < frames; ++index) {
                    QwPageImage page;
                    int render_rc;
                    memset(&page, 0, sizeof(page));
                    render_rc = qwimage_webp_animation_read_rgba(
                        animation, index, &page);
                    if (render_rc == QW_STATUS_OK) {
                        uint32_t cw = 0u;
                        uint32_t ch = 0u;
                        CHECK(qwimage_webp_animation_canvas(animation, &cw,
                                                            &ch) ==
                                      QW_STATUS_OK &&
                                  page.data != NULL &&
                                  page.kind == QW_PAGE_IMAGE_RGBA32 &&
                                  page.size == (size_t)cw * ch * 4u,
                              "mutation %s/%zu frame %zu invalid snapshot",
                              fixtures[f], run, index);
                    } else {
                        CHECK(page.data == NULL && page.size == 0u,
                              "mutation %s/%zu frame %zu left partial page",
                              fixtures[f], run, index);
                    }
                    qwimage_release_page(&page);
                }
                qwimage_webp_animation_free(animation);
            } else {
                rejected += 1u;
                CHECK(animation == NULL && frames == 0u,
                      "mutation %s/%zu left partial animation",
                      fixtures[f], run);
            }
        }
        printf("webp mutation: %s 96 runs (accepted=%zu rejected=%zu) consistent\n",
               fixtures[f], accepted, rejected);
        free(mutated);
        free(bytes);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    test_still_images();
    test_lossless_animation();
    test_lossy_vp8_animation();
    test_animation_composition();
    test_malformed_and_limits();
    test_deterministic_mutations();
    if (failures != 0) {
        fprintf(stderr, "webp_animation_test: %d check(s) failed\n", failures);
        return 1;
    }
    puts("webp_animation_test: ok");
    return 0;
}
