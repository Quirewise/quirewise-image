#include <stdio.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"

/* 1x1 red RGBA PNG, generated deterministically. */
static const unsigned char qw_test_png[] = {
    0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u,
    0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u, 0x00u, 0x00u, 0x00u, 0x01u,
    0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu,
    0x15u, 0xC4u, 0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u,
    0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xCFu, 0xC0u, 0xF0u, 0x1Fu, 0x00u,
    0x05u, 0x00u, 0x01u, 0xFFu, 0x89u, 0x99u, 0x3Du, 0x1Du, 0x00u, 0x00u,
    0x00u, 0x00u, 0x49u, 0x45u, 0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u};

static int fail(const char *message) {
    fprintf(stderr, "image_test: %s\n", message);
    return 1;
}

int main(void) {
    QwError error;
    QwReadOptions read_options;
    QwWriteOptions write_options;
    QwSource source;
    QwSink sink;
    QwBuffer output;
    QwDocument *document = NULL;
    QwReport *report = NULL;
    const QwFixedView *fixed;
    const QwFixedBlock *block = NULL;
    size_t block_index;
    int status;

    qw_error_clear(&error);
    status = quirewise_image_register(&error);
    if (status != QW_STATUS_OK) {
        return fail("registration failed");
    }

    qw_read_options_init(&read_options);
    read_options.format_hint = "png";
    read_options.source_path = "tiny.png";
    status = qw_source_memory(qw_test_png, sizeof(qw_test_png), &source);
    if (status != QW_STATUS_OK) {
        return fail("source_memory failed");
    }
    report = qw_report_create();
    if (report == NULL) {
        qw_source_close(&source);
        return fail("report allocation failed");
    }
    status = qw_read(&source, &read_options, &document, report);
    qw_source_close(&source);
    if (status != QW_STATUS_OK || document == NULL) {
        qw_report_destroy(report);
        return fail("read failed");
    }

    fixed = qw_document_fixed(document);
    if (fixed == NULL || fixed->page_count != 1u) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("fixed view or page count is wrong");
    }
    for (block_index = 0; block_index < fixed->pages[0].block_count;
         block_index++) {
        if (fixed->pages[0].blocks[block_index].kind == QW_FIXED_IMAGE) {
            block = &fixed->pages[0].blocks[block_index];
            break;
        }
    }
    if (block == NULL) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("the IR has no image block");
    }
    if (block->image.data == NULL || block->image.size != sizeof(qw_test_png)) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("the image bytes are not preserved in the IR");
    }
    if (block->image.pixel_width != 1u || block->image.pixel_height != 1u) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("pixel dimensions are wrong");
    }

    qw_write_options_init(&write_options);
    qw_buffer_init(&output);
    status = qw_sink_memory(&output, &sink);
    if (status != QW_STATUS_OK) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("sink_memory failed");
    }
    status = qw_write(document, "png", &write_options, &sink, report);
    qw_sink_close(&sink);
    qw_document_free(document);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&output);
        qw_report_destroy(report);
        return fail("write failed");
    }
    if (output.size < 8u || output.data[0] != 0x89u ||
        memcmp(output.data + 1, "PNG", 3) != 0) {
        qw_buffer_free(&output);
        qw_report_destroy(report);
        return fail("the written image is not a PNG");
    }
    qw_buffer_free(&output);
    qw_report_destroy(report);
    puts("image_test: ok");
    return 0;
}
