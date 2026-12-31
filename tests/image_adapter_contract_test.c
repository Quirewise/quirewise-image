/*
 * M8-A2 adapter contract test: declared capabilities, content/suffix/explicit
 * hint priority and diagnostics, and retained native payload identity.
 */
#include "quirewise/core/core.h"
#include "quirewise/image/adapter.h"
#include "quirewise/image/image.h"

#include <stdio.h>
#include <string.h>

/* 1x1 red RGBA PNG (same deterministic bytes used by image_test.c). */
static const unsigned char png_payload[] = {
    0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u,
    0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u, 0x00u, 0x00u, 0x00u, 0x01u,
    0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu,
    0x15u, 0xC4u, 0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u,
    0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xCFu, 0xC0u, 0xF0u, 0x1Fu, 0x00u,
    0x05u, 0x00u, 0x01u, 0xFFu, 0x89u, 0x99u, 0x3Du, 0x1Du, 0x00u, 0x00u,
    0x00u, 0x00u, 0x49u, 0x45u, 0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u};

static int failures = 0;

#define CHECK(condition)                                                      \
    do {                                                                      \
        if (!(condition)) {                                                   \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,           \
                    #condition);                                              \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

static int report_has_warning(const QwReport *report, const char *code)
{
    size_t i;
    size_t count = qw_report_warning_count(report);
    for (i = 0u; i < count; ++i) {
        const QwWarning *warning = qw_report_warning(report, i);
        if (warning != NULL && warning->code != NULL &&
            strcmp(warning->code, code) == 0) {
            return 1;
        }
    }
    return 0;
}

static QwStatus read_with(const char *hint, const char *path,
                          QwDocument **out_document, QwReport **out_report)
{
    QwReadOptions options;
    QwSource source;
    QwStatus status;
    qw_read_options_init(&options);
    options.format_hint = hint;
    options.source_path = path;
    status = qw_source_memory(png_payload, sizeof(png_payload), &source);
    if (status != QW_STATUS_OK) {
        return status;
    }
    *out_report = qw_report_create();
    status = qw_read(&source, &options, out_document,
                     *out_report != NULL ? *out_report : NULL);
    qw_source_close(&source);
    return status;
}

static void check_native_block(const QwDocument *document)
{
    const QwFixedView *fixed = qw_document_fixed(document);
    const QwFixedBlock *image = NULL;
    size_t page_index;
    size_t block_index;
    CHECK(fixed != NULL);
    if (fixed == NULL) {
        return;
    }
    CHECK(fixed->page_count == 1u);
    for (page_index = 0u; page_index < fixed->page_count; ++page_index) {
        for (block_index = 0u;
             block_index < fixed->pages[page_index].block_count;
             ++block_index) {
            const QwFixedBlock *block =
                &fixed->pages[page_index].blocks[block_index];
            if (block->kind == QW_FIXED_IMAGE) {
                image = block;
                break;
            }
        }
    }
    CHECK(image != NULL);
    if (image != NULL) {
        CHECK(image->image.data != NULL);
        CHECK(image->image.size == sizeof(png_payload));
        if (image->image.data != NULL) {
            CHECK(memcmp(image->image.data, png_payload, sizeof(png_payload)) ==
                  0);
        }
        CHECK(image->image.media_type != NULL &&
              strcmp(image->image.media_type, "image/png") == 0);
    }
}

int main(void)
{
    QwError error;
    QwDocument *document = NULL;
    QwReport *report = NULL;
    QwImageFormatInfo info;
    QwStatus status;

    qw_error_clear(&error);
    status = quirewise_image_register(&error);
    CHECK(status == QW_STATUS_OK);
    if (status != QW_STATUS_OK) {
        return 1;
    }

    /* Adapter declarations: only implemented capabilities are set. */
    qwimage_format_info_init(&info);
    CHECK(qwimage_format_info("png", &info) == QW_STATUS_OK);
    CHECK((info.flags & QWIMAGE_ADAPTER_PROBE) != 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_METADATA) != 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_REGION_DECODE) != 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_WRITE_TARGET) != 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_NATIVE_PAYLOAD) != 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_SEQUENCE) == 0u);
    qwimage_format_info_init(&info);
    CHECK(qwimage_format_info("apng", &info) == QW_STATUS_OK);
    CHECK((info.flags & QWIMAGE_ADAPTER_SEQUENCE) != 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_WRITE_TARGET) == 0u);
    qwimage_format_info_init(&info);
    CHECK(qwimage_format_info("tga", &info) == QW_STATUS_OK);
    CHECK((info.flags & QWIMAGE_ADAPTER_METADATA) == 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_WRITE_TARGET) != 0u);
    qwimage_format_info_init(&info);
    CHECK(qwimage_format_info("exr", &info) == QW_STATUS_OK);
    CHECK((info.flags & QWIMAGE_ADAPTER_WRITE_TARGET) == 0u);
    CHECK((info.flags & QWIMAGE_ADAPTER_METADATA) == 0u);
    qwimage_format_info_init(&info);
    CHECK(qwimage_format_info("no-such-format", &info) ==
          QW_STATUS_ERR_UNSUPPORTED);
    qwimage_format_info_init(&info);
    CHECK(qwimage_format_info("jpeg", &info) == QW_STATUS_OK);
    CHECK(strcmp(info.format, "jpg") == 0);

    /* Content PNG + explicit hint JPEG + suffix .jpg: content wins and both
     * conflicts are reported. The native payload stays byte-identical. */
    document = NULL;
    report = NULL;
    status = read_with("jpg", "photo.jpg", &document, &report);
    CHECK(status == QW_STATUS_OK && document != NULL && report != NULL);
    if (status == QW_STATUS_OK && document != NULL && report != NULL) {
        CHECK(report_has_warning(report, "image/format_hint_conflict"));
        CHECK(report_has_warning(report, "image/format_suffix_conflict"));
        check_native_block(document);
    }
    if (document != NULL) qw_document_free(document);
    if (report != NULL) qw_report_destroy(report);

    /* Content PNG + suffix .jpg only: suffix conflict is reported. */
    document = NULL;
    report = NULL;
    status = read_with("png", "photo.jpg", &document, &report);
    CHECK(status == QW_STATUS_OK && document != NULL && report != NULL);
    if (status == QW_STATUS_OK && report != NULL) {
        CHECK(report_has_warning(report, "image/format_suffix_conflict"));
        CHECK(!report_has_warning(report, "image/format_hint_conflict"));
    }
    if (document != NULL) qw_document_free(document);
    if (report != NULL) qw_report_destroy(report);

    /* Content PNG + matching canonical/alias hint and suffix: no conflict. */
    document = NULL;
    report = NULL;
    status = read_with("png", "sheet.png", &document, &report);
    CHECK(status == QW_STATUS_OK && document != NULL && report != NULL);
    if (report != NULL) {
        CHECK(qw_report_warning_count(report) == 0u);
    }
    if (document != NULL) qw_document_free(document);
    if (report != NULL) qw_report_destroy(report);

    if (failures != 0) {
        fprintf(stderr, "adapter contract test: %d failure(s)\n", failures);
        return 1;
    }
    printf("image adapter contract ok\n");
    return 0;
}
