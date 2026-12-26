/*
 * Frame/page/layer index semantics for the non-animation multi-image
 * formats, plus provider pagination consistency.
 *
 * Index domains asserted here (and documented in include/quirewise/image/
 * pixels.h, src/sequence/image_sequence.h and docs/format-families.md):
 *
 *   - TIFF: page index = IFD chain order; index 0 = default/first page;
 *   - GIF: animation frame index; index 0 = default image; frames are
 *     composed with disposal 2/3 (also covered by image_gif_compose_test);
 *   - DICOM: frame index (frame number order);
 *   - DCX: page index;
 *   - PSD/PSB: index 0 = composite, 1..layer_count = layers;
 *   - APNG: animation frame index (default image = frame 0 in the whole-frame
 *     layout; full composition is covered by image_apng_compose_test);
 *   - single-image inputs: one image, index 0.
 *
 * For every multi-image fixture the provider must expose exactly frame_count
 * Fixed pages (metadata.page_count == fixed.page_count), each page's PNG must
 * decode to the same pixels as decode_frame(i), and the page range must select
 * the requested indices.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"

#ifndef QUIREWISE_IMAGE_FRAME_DATA_DIR
#define QUIREWISE_IMAGE_FRAME_DATA_DIR "tests/data/formats"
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

static uint8_t *read_fixture(const char *name, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *bytes;
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_FRAME_DATA_DIR,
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
    return qwimage_pixels_decode(block->image.data, block->image.size, out);
}

typedef struct IndexCase {
    const char *name;
    size_t count;
    size_t last_index;
    uint32_t last_w;
    uint32_t last_h;
    int is_psd;
} IndexCase;

static void test_index_cases(void)
{
    static const IndexCase cases[] = {
        {"tiff_multipage_24x16.tif", 2u, 1u, 24u, 16u, 0},
        {"gif_frames_16x12.gif", 3u, 2u, 16u, 12u, 0},
        {"gif_dispose_4x4.gif", 4u, 3u, 4u, 4u, 0},
        {"dcm_2frame_native_24x16.dcm", 2u, 1u, 24u, 16u, 0},
        {"dcx_2page_8x4.dcx", 2u, 1u, 8u, 4u, 0},
        {"apng_3frame_16x8.apng", 3u, 2u, 16u, 8u, 0},
        {"psd-layered.psd", 3u, 2u, 4u, 4u, 1},
    };
    size_t c;

    for (c = 0u; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        size_t size = 0u;
        uint8_t *bytes = read_fixture(cases[c].name, &size);
        size_t count = 0u;
        QwImagePixels default_image;
        QwImagePixels frame0;
        QwStatus status;
        size_t i;
        uint8_t *frame_pixels[8] = {NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                                    NULL};
        size_t frame_sizes[8] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
        int frame_formats[8] = {0, 0, 0, 0, 0, 0, 0, 0};

        CHECK(bytes != NULL, "%s fixture", cases[c].name);
        if (bytes == NULL) {
            continue;
        }
        CHECK(qwimage_pixels_frame_count(bytes, size, &count) ==
                      QW_STATUS_OK &&
                  count == cases[c].count,
              "%s frame_count=%zu expected=%zu", cases[c].name, count,
              cases[c].count);

        /* Index 0 is the default image for these formats. */
        memset(&default_image, 0, sizeof(default_image));
        status = qwimage_pixels_decode(bytes, size, &default_image);
        CHECK(status == QW_STATUS_OK, "%s default decode status=%d",
              cases[c].name, (int)status);
        memset(&frame0, 0, sizeof(frame0));
        status = qwimage_pixels_decode_frame(bytes, size, 0u, &frame0);
        CHECK(status == QW_STATUS_OK, "%s decode_frame(0) status=%d",
              cases[c].name, (int)status);
        CHECK(default_image.pixels != NULL && frame0.pixels != NULL &&
                  default_image.size == frame0.size &&
                  default_image.format == frame0.format &&
                  memcmp(default_image.pixels, frame0.pixels,
                         default_image.size) == 0,
              "%s frame 0 equals the default image", cases[c].name);
        if (default_image.pixels != NULL) {
            frame_pixels[0] = (uint8_t *)malloc(default_image.size);
            frame_sizes[0] = default_image.size;
            frame_formats[0] = (int)default_image.format;
            if (frame_pixels[0] != NULL) {
                memcpy(frame_pixels[0], default_image.pixels,
                       default_image.size);
            }
        }
        qwimage_pixels_release(&default_image);
        qwimage_pixels_release(&frame0);

        for (i = 1u; i < cases[c].count; ++i) {
            QwImagePixels image;
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode_frame(bytes, size, i, &image);
            CHECK(status == QW_STATUS_OK, "%s frame %zu status=%d",
                  cases[c].name, i, (int)status);
            if (cases[c].is_psd) {
                if (i == 1u) {
                    CHECK(image.width == 8u && image.height == 4u,
                          "%s PSD layer 1 dims %ux%u", cases[c].name,
                          image.width, image.height);
                } else {
                    CHECK(image.width == cases[c].last_w &&
                              image.height == cases[c].last_h,
                          "%s PSD layer %zu dims %ux%u", cases[c].name, i,
                          image.width, image.height);
                }
            }
            if (image.pixels != NULL) {
                frame_pixels[i] = (uint8_t *)malloc(image.size);
                frame_sizes[i] = image.size;
                frame_formats[i] = (int)image.format;
                if (frame_pixels[i] != NULL) {
                    memcpy(frame_pixels[i], image.pixels, image.size);
                }
            }
            qwimage_pixels_release(&image);
        }
        /* Non-PSD multi-image formats keep the default dimensions for every
         * frame (full-frame GIF/TIFF/DICOM/DCX/APNG); the PSD layer sizes are
         * asserted above. */
        if (!cases[c].is_psd) {
            size_t expected_w = cases[c].last_w;
            size_t expected_h = cases[c].last_h;
            for (i = 0u; i < cases[c].count; ++i) {
                QwImagePixels image;
                memset(&image, 0, sizeof(image));
                status = qwimage_pixels_decode_frame(bytes, size, i, &image);
                CHECK(status == QW_STATUS_OK && image.width == expected_w &&
                          image.height == expected_h,
                      "%s frame %zu dims %ux%u expected %zux%zu",
                      cases[c].name, i, image.width, image.height,
                      expected_w, expected_h);
                qwimage_pixels_release(&image);
            }
        }
        /* Out-of-range index. */
        {
            QwImagePixels image;
            memset(&image, 0x5A, sizeof(image));
            status = qwimage_pixels_decode_frame(bytes, size, cases[c].count,
                                                 &image);
            CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && zeros(&image),
                  "%s out-of-range index rejected (status=%d)", cases[c].name,
                  (int)status);
        }
        /* Reverse order: per-index bytes are stable. */
        for (i = cases[c].count; i > 0u; --i) {
            size_t index = i - 1u;
            QwImagePixels image;
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode_frame(bytes, size, index, &image);
            CHECK(status == QW_STATUS_OK &&
                      frame_pixels[index] != NULL && image.pixels != NULL &&
                      image.size == frame_sizes[index] &&
                      memcmp(image.pixels, frame_pixels[index],
                             image.size) == 0,
                  "%s reverse frame %zu bytes", cases[c].name, index);
            qwimage_pixels_release(&image);
        }
        /* Provider: one Fixed page per frame; each page PNG decodes to the
         * same pixels as decode_frame(i). */
        {
            ProviderView view;
            status = provider_read(bytes, size, NULL, &view);
            CHECK(status == QW_STATUS_OK, "%s provider status=%d",
                  cases[c].name, (int)status);
            if (status == QW_STATUS_OK) {
                CHECK(view.has_metadata_pages &&
                          view.metadata_pages == cases[c].count &&
                          view.fixed_pages == cases[c].count,
                      "%s provider pages metadata=%zu fixed=%zu expected=%zu",
                      cases[c].name, view.metadata_pages, view.fixed_pages,
                      cases[c].count);
                if (view.fixed_pages == cases[c].count) {
                    for (i = 0u; i < cases[c].count; ++i) {
                        QwImagePixels page;
                        CHECK(provider_page(&view, i, &page) == QW_STATUS_OK,
                              "%s provider page %zu PNG", cases[c].name, i);
                        CHECK(page.pixels != NULL &&
                                  page.size == frame_sizes[i] &&
                                  (int)page.format == frame_formats[i] &&
                                  frame_pixels[i] != NULL &&
                                  memcmp(page.pixels, frame_pixels[i],
                                         page.size) == 0,
                              "%s provider page %zu equals decode_frame(%zu)",
                              cases[c].name, i, i);
                        qwimage_pixels_release(&page);
                    }
                }
            }
            provider_free(&view);
        }
        /* Page range selects the requested single index. */
        {
            QwSource source;
            QwReadOptions options;
            QwDocument *document = NULL;
            size_t last = cases[c].last_index;
            QwStatus range_status;
            qw_read_options_init(&options);
            options.page_first = last;
            options.page_last = last;
            options.has_page_range = 1;
            range_status = qw_source_memory(bytes, size, &source);
            if (range_status == QW_STATUS_OK) {
                range_status = qw_read(&source, &options, &document, NULL);
                qw_source_close(&source);
            }
            CHECK(range_status == QW_STATUS_OK && document != NULL,
                  "%s page range status=%d", cases[c].name,
                  (int)range_status);
            if (document != NULL) {
                const QwFixedView *fixed = qw_document_fixed(document);
                const QwMetadata *metadata = qw_document_metadata(document);
                CHECK(fixed != NULL && fixed->page_count == 1u &&
                          metadata != NULL && metadata->has_page_count &&
                          metadata->page_count == 1u,
                      "%s page range pages", cases[c].name);
                if (fixed != NULL && fixed->page_count == 1u) {
                    const QwFixedBlock *block = &fixed->pages[0].blocks[0];
                    QwImagePixels page;
                    memset(&page, 0, sizeof(page));
                    CHECK(qwimage_pixels_decode(block->image.data,
                                                block->image.size, &page) ==
                              QW_STATUS_OK &&
                              page.pixels != NULL &&
                              page.size == frame_sizes[last] &&
                              frame_pixels[last] != NULL &&
                              memcmp(page.pixels, frame_pixels[last],
                                     page.size) == 0,
                          "%s page range page equals frame %zu",
                          cases[c].name, last);
                    qwimage_pixels_release(&page);
                }
                qw_document_free(document);
            }
        }
        for (i = 0u; i < 8u; ++i) {
            free(frame_pixels[i]);
        }
        free(bytes);
    }
    printf("frame indexes: TIFF/GIF/DICOM/DCX/APNG/PSD count, default image, "
           "order, provider pages and page range passed\n");
}

static void test_psd_layer_pixels(void)
{
    size_t size = 0u;
    uint8_t *bytes = read_fixture("psd-layered.psd", &size);
    QwImagePixels layer1;
    QwImagePixels layer2;
    QwStatus status;
    CHECK(bytes != NULL, "psd fixture");
    if (bytes == NULL) {
        return;
    }
    memset(&layer1, 0, sizeof(layer1));
    status = qwimage_pixels_decode_frame(bytes, size, 1u, &layer1);
    CHECK(status == QW_STATUS_OK && layer1.width == 8u &&
              layer1.height == 4u && layer1.format == QWIMAGE_PIXEL_RGB24,
          "PSD layer index 1 is the 8x4 red layer (status=%d)", (int)status);
    if (layer1.pixels != NULL) {
        CHECK(layer1.pixels[0] == 255u && layer1.pixels[1] == 0u &&
                  layer1.pixels[2] == 0u,
              "PSD layer 1 first pixel is red");
        CHECK(layer1.pixels[layer1.size - 3u] == 255u &&
                  layer1.pixels[layer1.size - 2u] == 0u &&
                  layer1.pixels[layer1.size - 1u] == 0u,
              "PSD layer 1 last pixel is red");
    }
    qwimage_pixels_release(&layer1);
    memset(&layer2, 0, sizeof(layer2));
    status = qwimage_pixels_decode_frame(bytes, size, 2u, &layer2);
    CHECK(status == QW_STATUS_OK && layer2.width == 4u &&
              layer2.height == 4u && layer2.format == QWIMAGE_PIXEL_RGB24,
          "PSD layer index 2 is the 4x4 blue layer (status=%d)", (int)status);
    if (layer2.pixels != NULL) {
        CHECK(layer2.pixels[0] == 0u && layer2.pixels[1] == 0u &&
                  layer2.pixels[2] == 255u,
              "PSD layer 2 first pixel is blue");
    }
    qwimage_pixels_release(&layer2);
    free(bytes);
    printf("frame indexes: PSD index 0 composite, 1..2 layers passed\n");
}

static void test_single_image(void)
{
    size_t size = 0u;
    uint8_t *bytes = read_fixture("png_gray4_24x16.png", &size);
    size_t count = 0u;
    QwImagePixels image;
    QwImagePixels frame0;
    QwStatus status;
    ProviderView view;
    CHECK(bytes != NULL, "single-image fixture");
    if (bytes == NULL) {
        return;
    }
    CHECK(qwimage_pixels_frame_count(bytes, size, &count) == QW_STATUS_OK &&
              count == 1u,
          "single image frame_count=%zu", count);
    memset(&image, 0, sizeof(image));
    CHECK(qwimage_pixels_decode(bytes, size, &image) == QW_STATUS_OK,
          "single image decode");
    memset(&frame0, 0, sizeof(frame0));
    CHECK(qwimage_pixels_decode_frame(bytes, size, 0u, &frame0) ==
              QW_STATUS_OK,
          "single image decode_frame(0)");
    CHECK(image.pixels != NULL && frame0.pixels != NULL &&
              image.size == frame0.size &&
              memcmp(image.pixels, frame0.pixels, image.size) == 0,
          "single image frame 0 equals decode");
    qwimage_pixels_release(&image);
    qwimage_pixels_release(&frame0);
    memset(&image, 0x5A, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, 1u, &image);
    CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && zeros(&image),
          "single image frame 1 rejected (status=%d)", (int)status);
    status = provider_read(bytes, size, NULL, &view);
    CHECK(status == QW_STATUS_OK && view.metadata_pages == 1u &&
              view.fixed_pages == 1u,
          "single image provider one page");
    provider_free(&view);
    free(bytes);
    printf("frame indexes: single-image input exposes one page at index 0\n");
}

int main(void)
{
    QwError error;
    memset(&error, 0, sizeof(error));
    if (quirewise_image_register(&error) != QW_STATUS_OK) {
        printf("FAIL: cannot register the image provider\n");
        return 1;
    }
    test_index_cases();
    test_psd_layer_pixels();
    test_single_image();
    qw_registry_clear();
    if (failures != 0) {
        printf("%d frame index check(s) failed\n", failures);
        return 1;
    }
    printf("frame indexes: %d checks passed\n", checks);
    return 0;
}
