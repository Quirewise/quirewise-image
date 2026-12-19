/*
 * WebP animation frame access and provider pagination tests.
 *
 * Verifies that the WebP package animation frame count and indexed frame access are
 * wired into the Image sequence layer and the provider:
 *
 *   - vp8_context_animation.webp: 3 VP8 frames, 100/120/140 ms, 64x64;
 *   - rgb_frames_u1.webp: 11 VP8L frames, 100 ms, 31x32;
 *   - anim_blend_dispose / anim_background / anim_vp8_alpha: composed RGBA
 *     canvases (blend/dispose/background/alpha) preserved straight;
 *   - frame order, reverse and skip access are consistent;
 *   - the still decode verb keeps returning UNSUPPORTED for animated WebP
 *     (no silent frame drop) while still WebP is unchanged;
 *   - provider read exposes one Fixed page per frame with matching metadata;
 *   - truncated/oversized/over-limit animations fail instead of returning a
 *     partial page set, and caller budgets are enforced.
 *
 * Expected pixel checksums are the independent WebP-package/Image goldens
 * recorded in tests/webp_animation_test.c (FNV-1a over the frame bytes).
 */

#include "image_internal.h"
#include "image_sequence.h"

#include <quirewise/core/core.h>
#include <quirewise/image/image.h>
#include <quirewise/image/pixels.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR
#define QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "tests/data/webp"
#endif

static int failures = 0;
static int checks = 0;

#define CHECK(condition, ...)                                                 \
    do {                                                                      \
        checks += 1;                                                          \
        if (!(condition)) {                                                   \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                       \
            printf(__VA_ARGS__);                                              \
            printf("\n");                                                     \
            failures += 1;                                                    \
        }                                                                     \
    } while (0)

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

static uint8_t *read_fixture(const char *name, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *bytes;
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR,
             name);
    file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    bytes = (uint8_t *)malloc((size_t)length);
    if (bytes != NULL && fread(bytes, 1, (size_t)length, file) !=
                              (size_t)length) {
        free(bytes);
        bytes = NULL;
    }
    fclose(file);
    if (bytes != NULL) {
        *out_size = (size_t)length;
    }
    return bytes;
}

static int zeros(const QwImagePixels *image)
{
    return image->pixels == NULL && image->size == 0u && image->width == 0u &&
           image->height == 0u && image->stride == 0u && image->format == 0;
}

/* --------------------------------------------------------- provider help -- */

typedef struct ProviderView {
    QwDocument *document;
    QwReport *report;
    size_t fixed_pages;
    size_t metadata_pages;
    int has_metadata_pages;
} ProviderView;

static QwStatus provider_read(const uint8_t *data, size_t size,
                              const char *hint, ProviderView *view)
{
    QwSource source;
    QwReadOptions options;
    QwStatus status;
    memset(view, 0, sizeof(*view));
    view->report = qw_report_create();
    if (view->report == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    qw_read_options_init(&options);
    options.format_hint = hint;
    status = qw_source_memory(data, size, &source);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_read(&source, &options, &view->document, view->report);
    qw_source_close(&source);
    if (status == QW_STATUS_OK && view->document != NULL) {
        const QwFixedView *fixed = qw_document_fixed(view->document);
        const QwMetadata *metadata = qw_document_metadata(view->document);
        view->fixed_pages = fixed != NULL ? fixed->page_count : 0u;
        if (metadata != NULL && metadata->has_page_count) {
            view->metadata_pages = metadata->page_count;
            view->has_metadata_pages = 1;
        }
    }
    return status;
}

static void provider_free(ProviderView *view)
{
    if (view->document != NULL) {
        qw_document_free(view->document);
    }
    if (view->report != NULL) {
        qw_report_destroy(view->report);
    }
}

static QwStatus provider_page(const ProviderView *view, size_t page_index,
                              uint32_t *out_width, uint32_t *out_height,
                              QwImagePixels *out)
{
    const QwFixedView *fixed = qw_document_fixed(view->document);
    const QwFixedBlock *block;
    memset(out, 0, sizeof(*out));
    if (fixed == NULL || page_index >= fixed->page_count ||
        fixed->pages[page_index].block_count != 1u) {
        return QW_STATUS_ERR_FORMAT;
    }
    block = &fixed->pages[page_index].blocks[0];
    if (block->kind != QW_FIXED_IMAGE || block->image.data == NULL) {
        return QW_STATUS_ERR_FORMAT;
    }
    *out_width = block->image.pixel_width;
    *out_height = block->image.pixel_height;
    return qwimage_pixels_decode(block->image.data, block->image.size, out);
}

/* Checks frame i through the public frame API and through a provider page,
 * comparing both with the golden checksum and each other. */
static void expect_frame(const uint8_t *bytes, size_t size, size_t index,
                         uint32_t width, uint32_t height,
                         QwImagePixelFormat format, uint64_t golden,
                         int check_white_golden)
{
    QwImagePixels image;
    QwStatus status;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, index, &image);
    CHECK(status == QW_STATUS_OK, "frame %zu status=%d", index, (int)status);
    CHECK(image.width == width && image.height == height &&
              image.format == format && image.pixels != NULL,
          "frame %zu shape %ux%u fmt=%d", index, image.width, image.height,
          (int)image.format);
    if (image.pixels != NULL) {
        uint64_t got = checksum(image.pixels, image.size);
        if (format == QWIMAGE_PIXEL_RGBA32) {
            CHECK(got == golden, "frame %zu RGBA golden changed", index);
            if (check_white_golden) {
                /* The WebP-package RGB24-over-white golden is the legacy contract. */
                uint64_t white = white_composite_checksum(image.pixels,
                                                          (size_t)width *
                                                              height);
                CHECK(white == golden, "frame %zu RGBA golden", index);
            }
        } else {
            CHECK(got == golden, "frame %zu RGB golden changed", index);
        }
    }
    qwimage_pixels_release(&image);
}

/* --------------------------------------------------- 3-frame VP8 (100/120/140) */

static void test_vp8_context_animation(void)
{
    static const uint64_t expected[3] = {
        UINT64_C(12616517728337661522), UINT64_C(12738557293009468166),
        UINT64_C(10601102309909307404)};
    static const uint32_t durations[3] = {100u, 120u, 140u};
    static const size_t order[] = {2u, 0u, 1u, 2u, 1u, 0u};
    uint8_t *bytes;
    size_t size = 0u;
    size_t count = 0u;
    QwImagePixels image;
    ProviderView view;
    QwStatus status;
    size_t i;

    bytes = read_fixture("vp8_context_animation.webp", &size);
    CHECK(bytes != NULL, "vp8_context_animation fixture");
    if (bytes == NULL) {
        return;
    }
    /* No separate default still image: the still verb stays UNSUPPORTED. */
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(bytes, size, &image);
    CHECK(status == QW_STATUS_ERR_UNSUPPORTED && zeros(&image),
          "animated WebP still decode stays UNSUPPORTED (status=%d)",
          (int)status);
    CHECK(qwimage_pixels_frame_count(bytes, size, &count) == QW_STATUS_OK &&
              count == 3u,
          "vp8 animation frame_count=%zu", count);

    /* Animation metadata hooks: durations 100/120/140 ms, loop 2. */
    {
        QwImageWebpAnimation *animation = NULL;
        size_t frames = 0u;
        uint32_t canvas_w = 0u;
        uint32_t canvas_h = 0u;
        uint16_t loop = 0u;
        CHECK(qwimage_webp_animation_create(bytes, size, &animation, &frames) ==
                      QW_STATUS_OK &&
                  frames == 3u,
              "vp8 animation hooks frames=%zu", frames);
        if (animation != NULL) {
            CHECK(qwimage_webp_animation_canvas(animation, &canvas_w,
                                                &canvas_h) == QW_STATUS_OK &&
                      canvas_w == 64u && canvas_h == 64u,
                  "vp8 canvas %ux%u", canvas_w, canvas_h);
            CHECK(qwimage_webp_animation_loop_count(animation, &loop) ==
                          QW_STATUS_OK &&
                      loop == 2u,
                  "vp8 loop=%u", (unsigned)loop);
            for (i = 0u; i < 3u; ++i) {
                uint32_t duration = 0u;
                CHECK(qwimage_webp_animation_frame_duration(animation, i,
                                                            &duration) ==
                              QW_STATUS_OK &&
                          duration == durations[i],
                      "vp8 frame %zu duration=%u", i, duration);
            }
            qwimage_webp_animation_free(animation);
        }
    }

    for (i = 0u; i < 3u; ++i) {
        expect_frame(bytes, size, i, 64u, 64u, QWIMAGE_PIXEL_RGB24,
                     expected[i], 0);
    }
    /* Order / reverse / skip: same index always yields the same bytes. */
    for (i = 0u; i < sizeof(order) / sizeof(order[0]); ++i) {
        QwImagePixels again;
        memset(&again, 0, sizeof(again));
        CHECK(qwimage_pixels_decode_frame(bytes, size, order[i], &again) ==
                      QW_STATUS_OK &&
                  again.pixels != NULL &&
                  checksum(again.pixels, again.size) == expected[order[i]],
              "vp8 reordered frame %zu golden", order[i]);
        qwimage_pixels_release(&again);
    }
    /* Out-of-range frame. */
    memset(&image, 0x5A, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, 3u, &image);
    CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && zeros(&image),
          "vp8 out-of-range frame rejected (status=%d)", (int)status);

    /* Provider: three pages, magic detection and explicit hint agree. */
    {
        static const char *const hints[2] = {NULL, "webp"};
        size_t h;
        for (h = 0u; h < 2u; ++h) {
            status = provider_read(bytes, size, hints[h], &view);
            CHECK(status == QW_STATUS_OK, "vp8 provider hint=%s status=%d",
                  hints[h] ? hints[h] : "(none)", (int)status);
            if (status == QW_STATUS_OK) {
                CHECK(view.has_metadata_pages && view.metadata_pages == 3u &&
                          view.fixed_pages == 3u,
                      "vp8 provider pages metadata=%zu fixed=%zu",
                      view.metadata_pages, view.fixed_pages);
                if (view.fixed_pages == 3u) {
                    for (i = 0u; i < 3u; ++i) {
                        uint32_t pw = 0u;
                        uint32_t ph = 0u;
                        QwImagePixels page;
                        CHECK(provider_page(&view, i, &pw, &ph, &page) ==
                                  QW_STATUS_OK,
                              "vp8 page %zu PNG decodes", i);
                        CHECK(pw == 64u && ph == 64u &&
                                  page.format == QWIMAGE_PIXEL_RGB24 &&
                                  page.pixels != NULL &&
                                  checksum(page.pixels, page.size) ==
                                      expected[i],
                              "vp8 provider page %zu matches frame golden", i);
                        qwimage_pixels_release(&page);
                    }
                }
            }
            provider_free(&view);
        }
    }
    /* Page range {1,2}: two Fixed pages matching frames 1 and 2. */
    {
        QwSource source;
        QwReadOptions options;
        QwDocument *document = NULL;
        QwStatus range_status;
        qw_read_options_init(&options);
        options.page_first = 1u;
        options.page_last = 2u;
        options.has_page_range = 1;
        range_status = qw_source_memory(bytes, size, &source);
        if (range_status == QW_STATUS_OK) {
            range_status = qw_read(&source, &options, &document, NULL);
            qw_source_close(&source);
        }
        CHECK(range_status == QW_STATUS_OK && document != NULL,
              "vp8 page range status=%d", (int)range_status);
        if (document != NULL) {
            const QwFixedView *fixed = qw_document_fixed(document);
            const QwMetadata *metadata = qw_document_metadata(document);
            CHECK(fixed != NULL && fixed->page_count == 2u &&
                      metadata != NULL && metadata->has_page_count &&
                      metadata->page_count == 2u,
                  "vp8 page range pages");
            if (fixed != NULL && fixed->page_count == 2u) {
                size_t p;
                for (p = 0u; p < 2u; ++p) {
                    const QwFixedBlock *block =
                        &fixed->pages[p].blocks[0];
                    QwImagePixels page;
                    memset(&page, 0, sizeof(page));
                    CHECK(qwimage_pixels_decode(block->image.data,
                                                block->image.size, &page) ==
                              QW_STATUS_OK &&
                              checksum(page.pixels, page.size) ==
                                  expected[p + 1u],
                          "vp8 page range page %zu matches frame %zu", p,
                          p + 1u);
                    qwimage_pixels_release(&page);
                }
            }
            qw_document_free(document);
        }
    }
    free(bytes);
    printf("webp animation: 3 VP8 frames 100/120/140 ms, frame access, "
           "provider pages/range passed\n");
}

/* -------------------------------------------------- 11-frame VP8L (100 ms) -- */

static void test_rgb_frames_u1(void)
{
    static const uint64_t expected[11] = {
        UINT64_C(5470596801655083028), UINT64_C(271011114156094671),
        UINT64_C(2682042060637973892), UINT64_C(5051291675727940161),
        UINT64_C(8892731812114302595), UINT64_C(12391003480602562399),
        UINT64_C(5815960801826482567), UINT64_C(15813960959045415402),
        UINT64_C(11722307100702831672), UINT64_C(2998413612456744324),
        UINT64_C(10866955581310141172)};
    static const size_t order[] = {10u, 0u, 5u, 2u, 9u, 3u, 10u, 1u};
    uint8_t *bytes;
    size_t size = 0u;
    size_t count = 0u;
    QwImagePixels image;
    ProviderView view;
    QwStatus status;
    size_t i;

    bytes = read_fixture("rgb_frames_u1.webp", &size);
    CHECK(bytes != NULL, "rgb_frames_u1 fixture");
    if (bytes == NULL) {
        return;
    }
    CHECK(qwimage_pixels_frame_count(bytes, size, &count) == QW_STATUS_OK &&
              count == 11u,
          "11-frame frame_count=%zu", count);
    for (i = 0u; i < 11u; ++i) {
        expect_frame(bytes, size, i, 31u, 32u, QWIMAGE_PIXEL_RGB24,
                     expected[i], 0);
    }
    for (i = 0u; i < sizeof(order) / sizeof(order[0]); ++i) {
        QwImagePixels again;
        memset(&again, 0, sizeof(again));
        CHECK(qwimage_pixels_decode_frame(bytes, size, order[i], &again) ==
                      QW_STATUS_OK &&
                  again.pixels != NULL &&
                  checksum(again.pixels, again.size) == expected[order[i]],
              "11-frame reordered frame %zu golden", order[i]);
        qwimage_pixels_release(&again);
    }
    memset(&image, 0x5A, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, 11u, &image);
    CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && zeros(&image),
          "11-frame out-of-range frame rejected (status=%d)", (int)status);

    status = provider_read(bytes, size, NULL, &view);
    CHECK(status == QW_STATUS_OK, "11-frame provider status=%d", (int)status);
    if (status == QW_STATUS_OK) {
        CHECK(view.has_metadata_pages && view.metadata_pages == 11u &&
                  view.fixed_pages == 11u,
              "11-frame provider pages metadata=%zu fixed=%zu",
              view.metadata_pages, view.fixed_pages);
        if (view.fixed_pages == 11u) {
            for (i = 0u; i < 11u; ++i) {
                uint32_t pw = 0u;
                uint32_t ph = 0u;
                QwImagePixels page;
                CHECK(provider_page(&view, i, &pw, &ph, &page) ==
                          QW_STATUS_OK,
                      "11-frame page %zu PNG decodes", i);
                CHECK(pw == 31u && ph == 32u &&
                          page.format == QWIMAGE_PIXEL_RGB24 &&
                          page.pixels != NULL &&
                          checksum(page.pixels, page.size) == expected[i],
                      "11-frame provider page %zu matches frame golden", i);
                qwimage_pixels_release(&page);
            }
        }
    }
    provider_free(&view);
    free(bytes);
    printf("webp animation: 11 VP8L frames 100 ms, frame access and provider "
           "pages passed\n");
}

/* --------------------------------- blend / dispose / background / alpha -- */

struct AlphaCase {
    const char *file;
    size_t frames;
    uint32_t canvas_w;
    uint32_t canvas_h;
    const uint64_t rgb[4];
    const uint64_t rgba[4];
};

static void test_alpha_animations(void)
{
    static const struct AlphaCase cases[3] = {
        {"anim_blend_dispose.webp", 4u, 6u, 4u,
         {UINT64_C(17021588369370809651), UINT64_C(11466450408633500467),
          UINT64_C(151927269059691139), UINT64_C(10627718724260429151)},
         {UINT64_C(1956946257481426875), UINT64_C(9244250556651206587),
          UINT64_C(5581255486557661339), UINT64_C(15465251368675112987)}},
        {"anim_background.webp", 3u, 4u, 2u,
         {UINT64_C(18426842436112290067), UINT64_C(9997494152186401299),
          UINT64_C(2113629582108907507), 0u},
         {UINT64_C(12534213460209212507), UINT64_C(15005340682353432411),
          UINT64_C(1307511146693623643), 0u}},
        {"anim_vp8_alpha.webp", 2u, 2u, 2u,
         {UINT64_C(3273535673763471187), UINT64_C(9564909969274346684), 0u,
          0u},
         {UINT64_C(8416981828439247794), UINT64_C(5937676008046548131), 0u,
          0u}},
    };
    size_t c;

    for (c = 0u; c < 3u; ++c) {
        uint8_t *bytes;
        size_t size = 0u;
        size_t count = 0u;
        QwImagePixels image;
        ProviderView view;
        QwStatus status;
        size_t i;

        bytes = read_fixture(cases[c].file, &size);
        CHECK(bytes != NULL, "%s fixture", cases[c].file);
        if (bytes == NULL) {
            continue;
        }
        CHECK(qwimage_pixels_frame_count(bytes, size, &count) ==
                      QW_STATUS_OK &&
                  count == cases[c].frames,
              "%s frame_count=%zu", cases[c].file, count);
        /* The still verb remains UNSUPPORTED for animated WebP. */
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        CHECK(status == QW_STATUS_ERR_UNSUPPORTED && zeros(&image),
              "%s still decode UNSUPPORTED (status=%d)", cases[c].file,
              (int)status);

        for (i = 0u; i < cases[c].frames; ++i) {
            QwImagePixels frame;
            int alpha_seen = 0;
            size_t p;
            size_t pixels = (size_t)cases[c].canvas_w * cases[c].canvas_h;
            memset(&frame, 0, sizeof(frame));
            status = qwimage_pixels_decode_frame(bytes, size, i, &frame);
            CHECK(status == QW_STATUS_OK, "%s frame %zu status=%d",
                  cases[c].file, i, (int)status);
            CHECK(frame.width == cases[c].canvas_w &&
                      frame.height == cases[c].canvas_h &&
                      frame.format == QWIMAGE_PIXEL_RGBA32 &&
                      frame.pixels != NULL,
                  "%s frame %zu RGBA shape", cases[c].file, i);
            if (frame.pixels != NULL) {
                CHECK(checksum(frame.pixels, frame.size) ==
                          cases[c].rgba[i],
                      "%s frame %zu RGBA golden", cases[c].file, i);
                CHECK(white_composite_checksum(frame.pixels, pixels) ==
                          cases[c].rgb[i],
                      "%s frame %zu RGBA over-white golden", cases[c].file,
                      i);
                for (p = 0u; p < pixels; ++p) {
                    if (frame.pixels[p * 4u + 3u] != 255u) {
                        alpha_seen = 1;
                        break;
                    }
                }
                CHECK(alpha_seen, "%s frame %zu keeps non-opaque pixels",
                      cases[c].file, i);
            }
            qwimage_pixels_release(&frame);
        }

        status = provider_read(bytes, size, "webp", &view);
        CHECK(status == QW_STATUS_OK, "%s provider status=%d",
              cases[c].file, (int)status);
        if (status == QW_STATUS_OK) {
            CHECK(view.has_metadata_pages &&
                      view.metadata_pages == cases[c].frames &&
                      view.fixed_pages == cases[c].frames,
                  "%s provider pages metadata=%zu fixed=%zu", cases[c].file,
                  view.metadata_pages, view.fixed_pages);
            if (view.fixed_pages == cases[c].frames) {
                for (i = 0u; i < cases[c].frames; ++i) {
                    uint32_t pw = 0u;
                    uint32_t ph = 0u;
                    QwImagePixels page;
                    CHECK(provider_page(&view, i, &pw, &ph, &page) ==
                              QW_STATUS_OK,
                          "%s page %zu PNG decodes", cases[c].file, i);
                    CHECK(pw == cases[c].canvas_w &&
                              ph == cases[c].canvas_h &&
                              page.format == QWIMAGE_PIXEL_RGBA32 &&
                              page.pixels != NULL &&
                              checksum(page.pixels, page.size) ==
                                  cases[c].rgba[i],
                          "%s provider page %zu keeps RGBA golden",
                          cases[c].file, i);
                    qwimage_pixels_release(&page);
                }
            }
        }
        provider_free(&view);
        free(bytes);
    }
    printf("webp animation: blend/dispose/background/alpha RGBA frames and "
           "provider pages passed\n");
}

/* --------------------------------------------- still WebP + malformed/limits */

static void test_corrupt_and_limits(void)
{
    uint8_t *animation = NULL;
    size_t animation_size = 0u;
    uint8_t *still = NULL;
    size_t still_size = 0u;
    size_t count = 0u;
    QwImagePixels image;
    ProviderView view;
    QwStatus status;

    animation = read_fixture("vp8_context_animation.webp", &animation_size);
    still = read_fixture("rgb_u1.webp", &still_size);
    CHECK(animation != NULL, "animation fixture");
    CHECK(still != NULL, "still WebP fixture");
    if (animation == NULL || still == NULL) {
        free(animation);
        free(still);
        return;
    }

    /* Still WebP is unchanged: frame_count 1, decode_frame(0) == decode. */
    {
        QwImagePixels still_image;
        QwImagePixels frame0;
        memset(&still_image, 0, sizeof(still_image));
        CHECK(qwimage_pixels_frame_count(still, still_size, &count) ==
                      QW_STATUS_OK &&
                  count == 1u,
              "still WebP frame_count=%zu", count);
        CHECK(qwimage_pixels_decode(still, still_size, &still_image) ==
                  QW_STATUS_OK,
              "still WebP decode");
        memset(&frame0, 0, sizeof(frame0));
        CHECK(qwimage_pixels_decode_frame(still, still_size, 0u, &frame0) ==
                      QW_STATUS_OK,
              "still WebP decode_frame(0)");
        CHECK(still_image.pixels != NULL && frame0.pixels != NULL &&
                  still_image.size == frame0.size &&
                  memcmp(still_image.pixels, frame0.pixels,
                         still_image.size) == 0,
              "still WebP decode_frame(0) equals decode");
        qwimage_pixels_release(&still_image);
        qwimage_pixels_release(&frame0);
        memset(&image, 0x5A, sizeof(image));
        status = qwimage_pixels_decode_frame(still, still_size, 1u, &image);
        CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && zeros(&image),
              "still WebP frame 1 out of range (status=%d)", (int)status);
    }

    /* Truncated animation: frame count, frame access and provider fail. */
    {
        size_t cut;
        for (cut = 400u; cut < animation_size; cut += 300u) {
            CHECK(qwimage_pixels_frame_count(animation, cut, &count) !=
                      QW_STATUS_OK,
                  "truncated animation frame_count at %zu", cut);
            memset(&image, 0x5A, sizeof(image));
            status = qwimage_pixels_decode_frame(animation, cut, 0u, &image);
            CHECK(status != QW_STATUS_OK && zeros(&image),
                  "truncated animation frame 0 at %zu (status=%d)", cut,
                  (int)status);
            status = provider_read(animation, cut, "webp", &view);
            CHECK(status != QW_STATUS_OK,
                  "truncated animation provider at %zu", cut);
            provider_free(&view);
        }
    }

    /* Oversized animation canvas (VP8X canvas fields at bytes 24..29). */
    {
        uint8_t *oversized = (uint8_t *)malloc(animation_size);
        CHECK(oversized != NULL, "oversized mutation buffer");
        if (oversized != NULL) {
            memcpy(oversized, animation, animation_size);
            oversized[24] = 0xFFu;
            oversized[25] = 0xFFu;
            oversized[26] = 0xFFu;
            CHECK(qwimage_pixels_frame_count(oversized, animation_size,
                                             &count) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT,
                  "oversized WebP animation frame_count");
            memset(&image, 0x5A, sizeof(image));
            status = qwimage_pixels_decode_frame(oversized, animation_size,
                                                 0u, &image);
            CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && zeros(&image),
                  "oversized WebP animation decode (status=%d)", (int)status);
            status = provider_read(oversized, animation_size, "webp", &view);
            CHECK(status != QW_STATUS_OK, "oversized WebP animation provider");
            provider_free(&view);
            free(oversized);
        }
    }

    /* 4097 ANMF frames: package cap is 4096, reported through the sequence
     * layer and the provider instead of a partial page set. */
    {
        const size_t frame_limit_plus_one = 4097u;
        size_t riff_end = (size_t)read_u32_le(animation + 4u) + 8u;
        size_t position = 12u;
        size_t prefix_size = 0u;
        size_t frame_offset = 0u;
        size_t frame_chunk_size = 0u;
        uint8_t *many_frames;
        size_t many_size;
        while (position + 8u <= riff_end && riff_end - position >= 8u) {
            uint32_t payload_size = read_u32_le(animation + position + 4u);
            size_t padded_size =
                (size_t)payload_size + (size_t)(payload_size & 1u);
            size_t chunk_size = 8u + padded_size;
            if (chunk_size > riff_end - position) {
                break;
            }
            if (memcmp(animation + position, "ANMF", 4u) == 0) {
                prefix_size = position;
                frame_offset = position;
                frame_chunk_size = chunk_size;
                break;
            }
            position += chunk_size;
        }
        CHECK(frame_chunk_size != 0u &&
                  frame_chunk_size <=
                      (SIZE_MAX - prefix_size) / frame_limit_plus_one,
              "frame-limit layout");
        if (frame_chunk_size != 0u) {
            size_t k;
            many_size = prefix_size + frame_chunk_size * frame_limit_plus_one;
            many_frames = (uint8_t *)malloc(many_size);
            CHECK(many_frames != NULL, "frame-limit allocation");
            if (many_frames != NULL) {
                memcpy(many_frames, animation, prefix_size);
                for (k = 0u; k < frame_limit_plus_one; ++k) {
                    memcpy(many_frames + prefix_size + k * frame_chunk_size,
                           animation + frame_offset, frame_chunk_size);
                }
                write_u32_le(many_frames + 4u,
                             (uint32_t)(many_size - 8u));
                CHECK(qwimage_pixels_frame_count(many_frames, many_size,
                                                 &count) ==
                          QW_STATUS_ERR_RESOURCE_LIMIT,
                      "WebP animation 4097-frame cap frame_count");
                memset(&image, 0x5A, sizeof(image));
                status = qwimage_pixels_decode_frame(many_frames, many_size,
                                                     0u, &image);
                CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT &&
                          zeros(&image),
                      "WebP animation 4097-frame cap decode (status=%d)",
                      (int)status);
                status = provider_read(many_frames, many_size, "webp", &view);
                CHECK(status != QW_STATUS_OK,
                      "WebP animation 4097-frame cap provider");
                provider_free(&view);
                free(many_frames);
            }
        }
    }

    /* Caller budget on a valid 64x64 RGB24 animation frame. */
    {
        QwImagePixelsDecodeOptions options;
        qwimage_pixels_decode_options_init(&options);
        options.max_decoded_bytes = 100u;
        memset(&image, 0x5A, sizeof(image));
        status = qwimage_pixels_decode_frame_ex(animation, animation_size,
                                                0u, &image, &options);
        CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && zeros(&image),
              "WebP max_decoded_bytes budget (status=%d)", (int)status);
        qwimage_pixels_decode_options_init(&options);
        options.max_pixels = 100u;
        memset(&image, 0x5A, sizeof(image));
        status = qwimage_pixels_decode_frame_ex(animation, animation_size,
                                                1u, &image, &options);
        CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && zeros(&image),
              "WebP max_pixels budget (status=%d)", (int)status);
        qwimage_pixels_decode_options_init(&options);
        options.max_pixels = 64u * 64u;
        options.max_decoded_bytes = 64u * 64u * 3u;
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame_ex(animation, animation_size,
                                                0u, &image, &options);
        CHECK(status == QW_STATUS_OK && image.width == 64u &&
                  image.height == 64u && image.size == 64u * 64u * 3u,
              "WebP exact budget succeeds (status=%d)", (int)status);
        qwimage_pixels_release(&image);
    }

    free(animation);
    free(still);
    printf("webp animation: still WebP unchanged, truncation/oversized/4097-"
           "frame/budget limits passed\n");
}

int main(void)
{
    QwError error;
    memset(&error, 0, sizeof(error));
    if (quirewise_image_register(&error) != QW_STATUS_OK) {
        printf("FAIL: cannot register the image provider\n");
        return 1;
    }
    test_vp8_context_animation();
    test_rgb_frames_u1();
    test_alpha_animations();
    test_corrupt_and_limits();
    qw_registry_clear();
    if (failures != 0) {
        printf("%d WebP animation provider check(s) failed\n", failures);
        return 1;
    }
    printf("webp animation provider: %d checks passed\n", checks);
    return 0;
}
