/*
 * Provider-surface regression for the v0.9 codecs: AVIF, HEIC and JXL must be
 * reachable through magic detection, the extension table, the registry and the
 * public read/convert verbs, not only through the internal image reader.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"

#ifndef QUIREWISE_IMAGE_PROVIDER_DATA_DIR
#define QUIREWISE_IMAGE_PROVIDER_DATA_DIR "tests/data/formats"
#endif

static int failures = 0;

#define CHECK(condition, message)                                             \
    do {                                                                     \
        if (!(condition)) {                                                  \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, message);         \
            failures += 1;                                                   \
        }                                                                    \
    } while (0)

typedef struct QwSurfaceCase {
    const char *name;
    const char *format;
    const char *mime;
    uint32_t width;
    uint32_t height;
} QwSurfaceCase;

static const QwSurfaceCase cases[] = {
    {"avif_plain_32x24.avif", "avif", "image/avif", 32u, 24u},
    {"avif_svt_64x64.avif", "avif", "image/avif", 64u, 64u},
    {"heic_intra_32x24.heic", "heic", "image/heic", 32u, 24u},
    {"heic_rows_128x96.heic", "heic", "image/heic", 128u, 96u},
    {"jxl_lossless_32x24.jxl", "jxl", "image/jxl", 32u, 24u},
};

static unsigned char *qw_surface_slurp(const char *path, size_t *out_size) {
    FILE *file = fopen(path, "rb");
    unsigned char *buffer;
    long length;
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
    buffer = (unsigned char *)malloc((size_t)length);
    if (buffer != NULL && fread(buffer, 1, (size_t)length, file) !=
                              (size_t)length) {
        free(buffer);
        buffer = NULL;
    }
    fclose(file);
    if (buffer != NULL) {
        *out_size = (size_t)length;
    }
    return buffer;
}

static void qw_surface_check_one(const QwSurfaceCase *test_case) {
    char path[1024];
    char detected[64];
    char extension[64];
    unsigned char *bytes;
    size_t size = 0;
    const QwProvider *provider;
    QwReadOptions read_options;
    QwConvertOptions convert_options;
    QwDocument *document = NULL;
    QwBuffer converted;
    QwSink sink;
    const QwFixedView *fixed;
    uint32_t png_width = 0;
    uint32_t png_height = 0;
    int status;

    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_PROVIDER_DATA_DIR,
             test_case->name);
    bytes = qw_surface_slurp(path, &size);
    CHECK(bytes != NULL, path);
    if (bytes == NULL) {
        return;
    }

    detected[0] = '\0';
    status = qw_registry_detect_bytes(bytes, size, detected, sizeof(detected));
    CHECK(status == QW_STATUS_OK, "magic detection failed");
    CHECK(strcmp(detected, test_case->format) == 0,
          "magic detection returned the wrong format id");

    extension[0] = '\0';
    status = qw_registry_format_from_extension(path, extension,
                                               sizeof(extension));
    CHECK(status == QW_STATUS_OK, "extension mapping failed");
    CHECK(strcmp(extension, test_case->format) == 0,
          "extension mapping returned the wrong format id");

    provider = qw_registry_find_reader_for_format(test_case->format);
    CHECK(provider != NULL, "no provider registered for the format");
    if (provider != NULL) {
        CHECK(strcmp(provider->id, "image") == 0,
              "the image provider does not own the format");
        CHECK(provider->read.run != NULL, "the provider cannot read");
    }
    CHECK(qw_registry_find_writer_for_target("png") != NULL,
          "no provider can write png");
    CHECK(qw_registry_find_writer_for_target("avif") != NULL,
          "no provider can write avif");
    CHECK(qw_registry_find_writer_for_target("heic") != NULL,
          "no provider can write heic");

    /* The public read verb must see the extension hint and label the block. */
    qw_read_options_init(&read_options);
    read_options.format_hint = test_case->format;
    read_options.source_path = path;
    status = qw_read_path(path, &read_options, &document, NULL);
    CHECK(status == QW_STATUS_OK, "read_path failed");
    if (status == QW_STATUS_OK && document != NULL) {
        fixed = qw_document_fixed(document);
        CHECK(fixed != NULL && fixed->page_count == 1u,
              "the document has no single Fixed page");
        if (fixed != NULL && fixed->page_count == 1u &&
            fixed->pages[0].block_count == 1u) {
            const QwFixedBlock *block = &fixed->pages[0].blocks[0];
            CHECK(block->kind == QW_FIXED_IMAGE, "the page has no image block");
            CHECK(block->image.media_type != NULL &&
                      strcmp(block->image.media_type, test_case->mime) == 0,
                  "the image block has the wrong media type");
            CHECK(block->image.pixel_width == test_case->width &&
                      block->image.pixel_height == test_case->height,
                  "the image block has the wrong pixel size");
        } else {
            CHECK(0, "the Fixed page is not a single image");
        }
        qw_document_free(document);
    }

    /* Without a hint, magic detection alone must convert to PNG. */
    qw_convert_options_init(&convert_options);
    qw_buffer_init(&converted);
    status = qw_sink_memory(&converted, &sink);
    CHECK(status == QW_STATUS_OK, "memory sink creation failed");
    if (status == QW_STATUS_OK) {
        status = qw_convert_path(path, "png", &convert_options, &sink, NULL);
        CHECK(status == QW_STATUS_OK, "convert_path to png failed");
        CHECK(converted.size > 8u, "the PNG output is empty");
        if (converted.size > 8u) {
            CHECK(converted.data[0] == 0x89u && converted.data[1] == 'P' &&
                      converted.data[2] == 'N' && converted.data[3] == 'G',
                  "the converted output is not a PNG");
            if (converted.size >= 24u) {
                png_width = ((uint32_t)converted.data[16] << 24) |
                            ((uint32_t)converted.data[17] << 16) |
                            ((uint32_t)converted.data[18] << 8) |
                            (uint32_t)converted.data[19];
                png_height = ((uint32_t)converted.data[20] << 24) |
                             ((uint32_t)converted.data[21] << 16) |
                             ((uint32_t)converted.data[22] << 8) |
                             (uint32_t)converted.data[23];
                CHECK(png_width == test_case->width &&
                          png_height == test_case->height,
                      "the converted PNG has the wrong dimensions");
            }
        }
        qw_sink_close(&sink);
    }
    qw_buffer_free(&converted);
    free(bytes);
}

int main(void) {
    QwError error;
    size_t index;

    memset(&error, 0, sizeof(error));
    if (quirewise_image_register(&error) != QW_STATUS_OK) {
        printf("FAIL: cannot register the image provider\n");
        return 1;
    }
    for (index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        qw_surface_check_one(&cases[index]);
    }
    qw_registry_clear();

    if (failures != 0) {
        printf("%d provider-surface check(s) failed\n", failures);
        return 1;
    }
    printf("%zu provider-surface cases passed\n",
           sizeof(cases) / sizeof(cases[0]));
    return 0;
}
