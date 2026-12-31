/*
 * Image provider: the Core provider/registry bridge for Quirewise::Image.
 *
 * The provider owns no format tables: readable formats, MIME types, filename
 * extensions, content-signature rules and write targets all come from
 * src/registry/image_registry.c. Read/write verbs are thin Core adapters over
 * the reader and sequence modules (src/reader, src/sequence). Write providers
 * are generated one per target so Core can route qw_write(document, target).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"
#include "quirewise/image/adapter.h"

#include "image_reader.h"
#include "image_registry.h"
#include "image_sequence.h"
#include "image_build_features.h"
#include "image_format_stubs.h"

/* ---------------------------------------------------------------- helpers --- */

static const char *qw_image_basename(const char *path)
{
    const char *slash;
    const char *backslash;
    const char *base;
    if (path == NULL) {
        return "image";
    }
    slash = strrchr(path, '/');
    backslash = strrchr(path, '\\');
    base = path;
    if (slash != NULL && slash + 1 > base) {
        base = slash + 1;
    }
    if (backslash != NULL && backslash + 1 > base) {
        base = backslash + 1;
    }
    return base[0] != '\0' ? base : "image";
}

static char qw_image_ascii_lower(char value)
{
    return value >= 'A' && value <= 'Z' ? (char)(value - 'A' + 'a') : value;
}

static int qw_image_text_equal(const char *left, const char *right)
{
    if (left == NULL || right == NULL) {
        return 0;
    }
    while (*left != '\0' && *right != '\0') {
        if (qw_image_ascii_lower(*left) != qw_image_ascii_lower(*right)) {
            return 0;
        }
        ++left;
        ++right;
    }
    return *left == '\0' && *right == '\0';
}

static const char *qw_image_canonical_format(const char *format)
{
    if (format == NULL) {
        return NULL;
    }
    if (qw_image_text_equal(format, "jpeg") ||
        qw_image_text_equal(format, "pjpg")) {
        return "jpg";
    }
    if (qw_image_text_equal(format, "tif")) {
        return "tiff";
    }
    if (qw_image_text_equal(format, "heif") ||
        qw_image_text_equal(format, "hif")) {
        return "heic";
    }
    return format;
}

static int qw_image_format_same(const char *left, const char *right)
{
    const char *a = qw_image_canonical_format(left);
    const char *b = qw_image_canonical_format(right);
    return a != NULL && b != NULL && qw_image_text_equal(a, b);
}

static int qw_image_extension_format(const char *path, char *out,
                                     size_t out_size)
{
    const char *base;
    const char *dot;
    const QwExtension *extensions;
    size_t count = 0u;
    size_t i;
    if (path == NULL || out == NULL || out_size == 0u) {
        return 0;
    }
    base = qw_image_basename(path);
    dot = strrchr(base, '.');
    if (dot == NULL || dot[1] == '\0') {
        return 0;
    }
    extensions = qwimage_registry_extensions(&count);
    for (i = 0u; i < count; ++i) {
        if (extensions[i].extension != NULL &&
            extensions[i].format != NULL &&
            qw_image_text_equal(extensions[i].extension, dot)) {
            size_t length = strlen(extensions[i].format);
            if (length + 1u > out_size) {
                return 0;
            }
            memcpy(out, extensions[i].format, length + 1u);
            return 1;
        }
    }
    return 0;
}

static int qw_image_status_to_core(int reader_status, QwReport *report,
                                   const char *code)
{
    QwStatus status;
    switch (reader_status) {
    case QW_STATUS_ERR_INVALID_ARGUMENT:
        status = QW_STATUS_ERR_INVALID_ARGUMENT;
        break;
    case QW_STATUS_ERR_OUT_OF_MEMORY:
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        break;
    case QW_STATUS_ERR_IO:
        status = QW_STATUS_ERR_IO;
        break;
    case QW_STATUS_ERR_FORMAT:
        status = QW_STATUS_ERR_FORMAT;
        break;
    case QW_STATUS_ERR_RESOURCE_LIMIT:
        status = QW_STATUS_ERR_RESOURCE_LIMIT;
        break;
    case QW_STATUS_ERR_EXTERNAL_DECODER_REQUIRED:
        status = QW_STATUS_ERR_EXTERNAL_DECODER_REQUIRED;
        break;
    case QW_STATUS_ERR_DECODE:
        status = QW_STATUS_ERR_DECODE;
        break;
    case QW_STATUS_ERR_UNSUPPORTED:
        status = QW_STATUS_ERR_UNSUPPORTED;
        break;
    default:
        status = QW_STATUS_ERR_INTERNAL;
        break;
    }
    if (report != NULL) {
        qw_report_add_error(report, status, code,
                            "the image codec rejected the input");
    }
    return status;
}

/* ------------------------------------------------------------------ read --- */

static int qw_image_read(const QwProvider *provider, QwSource *source,
                         const QwReadOptions *options,
                         QwDocumentBuilder *builder, QwReport *report)
{
    QwBuffer raw;
    QwLimits limits;
    QwError error;
    QwFixedPage *page;
    QwFixedBlock *block;
    QwArena *arena;
    uint8_t *copy;
    uint32_t width = 0;
    uint32_t height = 0;
    const char *format;
    const char *mime;
    const char *path;
    const char *name;
    QwImagePixelsInfo info;
    char suffix_format[QWIMAGE_FORMAT_ID_SIZE];
    int have_suffix;
    const char *detected = NULL;
    const char *hint;
    size_t zero = 0;
    int status;

    path = options != NULL ? options->source_path : NULL;
    name = qw_image_basename(path);
    hint = options != NULL ? qw_image_canonical_format(options->format_hint)
                           : NULL;

    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
    }
    qw_limits_apply_defaults(&limits);

    qw_buffer_init(&raw);
    qw_error_clear(&error);
    status = qw_source_read_all(source, &raw, &limits, &error);
    if (status != QW_STATUS_OK) {
        if (report != NULL) {
            qw_report_set_error(report, &error);
        }
        qw_buffer_free(&raw);
        return status;
    }

    status = qwimage_reader_info(raw.data, raw.size, &width, &height);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return qw_image_status_to_core(status, report, "image/decode_failed");
    }
    if (width == 0u || height == 0u) {
        qw_buffer_free(&raw);
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_FORMAT,
                                "image/zero_size",
                                "the image reports a zero pixel dimension");
        }
        return QW_STATUS_ERR_FORMAT;
    }
    memset(&info, 0, sizeof(info));
    if (qwimage_pixels_info(raw.data, raw.size, &info) == QW_STATUS_OK &&
        info.detect != QWIMAGE_DETECT_UNKNOWN && info.format[0] != '\0') {
        detected = info.format;
    }
    have_suffix = qw_image_extension_format(path, suffix_format,
                                            sizeof(suffix_format));
    if (detected != NULL) {
        if (hint != NULL && hint[0] != '\0' &&
            !qw_image_format_same(hint, detected) && report != NULL) {
            qw_report_add_warning(
                report, "image/format_hint_conflict",
                "content detection overrides the explicit format hint",
                provider != NULL && provider->id != NULL ? provider->id
                                                         : "image");
        }
        if (have_suffix && !qw_image_format_same(suffix_format, detected) &&
            report != NULL) {
            qw_report_add_warning(
                report, "image/format_suffix_conflict",
                "content detection overrides the filename suffix",
                provider != NULL && provider->id != NULL ? provider->id
                                                         : "image");
        }
        format = detected;
    } else if (hint != NULL && hint[0] != '\0') {
        if (have_suffix && !qw_image_format_same(suffix_format, hint) &&
            report != NULL) {
            qw_report_add_warning(
                report, "image/format_suffix_conflict",
                "explicit format hint overrides the filename suffix",
                provider != NULL && provider->id != NULL ? provider->id
                                                         : "image");
        }
        format = hint;
    } else if (have_suffix) {
        format = suffix_format;
    } else {
        format = "img";
    }
    mime = qwimage_registry_mime(format);

    {
        size_t page_total = 1u;
        QwStatus count_status =
            qwimage_sequence_page_count(raw.data, raw.size, &page_total);
        if (count_status != QW_STATUS_OK) {
            /* A multi-frame container whose page count cannot be established
             * (APNG acTL/fcTL mismatch, malformed animated WebP, resource
             * limit) must fail instead of silently becoming one still page. */
            qw_buffer_free(&raw);
            return qw_image_status_to_core((int)count_status, report,
                                           "image/page_count_failed");
        }
        if (page_total == 0u) {
            page_total = 1u;
        }
        if (page_total > 1u) {
            size_t first = 0u;
            size_t last = page_total - 1u;
            size_t index;
            if (options != NULL && options->has_page_range) {
                if (options->page_first < page_total) {
                    first = options->page_first;
                } else {
                    first = page_total - 1u;
                }
                if (options->page_last != (size_t)-1 &&
                    options->page_last < page_total) {
                    last = options->page_last;
                }
                if (last < first) {
                    last = first;
                }
            }
            status = qw_document_builder_set_source(builder, format,
                                                    raw.size, path);
            if (status != QW_STATUS_OK) {
                qw_buffer_free(&raw);
                return status;
            }
            status = qw_document_builder_enable_view(builder, QW_VIEW_FIXED);
            if (status != QW_STATUS_OK) {
                qw_buffer_free(&raw);
                return status;
            }
            arena = qw_document_builder_arena(builder);
            {
                QwMetadata *metadata = qw_document_builder_metadata(builder);
                if (metadata != NULL) {
                    metadata->title = qw_arena_strdup(arena, name);
                    metadata->page_count = last - first + 1u;
                    metadata->has_page_count = 1;
                }
            }
            for (index = first; index <= last; ++index) {
                uint8_t *png = NULL;
                size_t png_size = 0u;
                uint32_t png_width = 0u;
                uint32_t png_height = 0u;
                uint8_t *png_copy;
                QwFixedPage *multi_page;
                QwFixedBlock *multi_block;
                {
                    QwStatus page_status = qwimage_sequence_page_png(
                        raw.data, raw.size, index, &png, &png_size, &png_width,
                        &png_height);
                    if (page_status != QW_STATUS_OK) {
                        /* No silent frame drop: a failed page fails the read
                         * and metadata.page_count always matches the Fixed
                         * pages actually produced. */
                        qw_buffer_free(&raw);
                        return qw_image_status_to_core((int)page_status,
                                                       report,
                                                       "image/page_render_failed");
                    }
                }
                png_copy = (uint8_t *)qw_arena_alloc(arena, png_size, 1);
                if (png_copy == NULL) {
                    qwimage_reader_free_buffer(png);
                    qw_buffer_free(&raw);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                memcpy(png_copy, png, png_size);
                qwimage_reader_free_buffer(png);
                multi_page = qw_builder_add_fixed_page(
                    builder, (double)png_width, (double)png_height, 0);
                if (multi_page == NULL) {
                    qw_buffer_free(&raw);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                multi_block = qw_fixed_page_add_block(multi_page,
                                                      QW_FIXED_IMAGE);
                if (multi_block == NULL) {
                    qw_buffer_free(&raw);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                multi_block->bbox.x0 = 0.0;
                multi_block->bbox.y0 = 0.0;
                multi_block->bbox.x1 = (double)png_width;
                multi_block->bbox.y1 = (double)png_height;
                multi_block->confidence = 0.99;
                multi_block->has_confidence = 1;
                multi_block->image.media_type = "image/png";
                multi_block->image.name = qw_arena_strdup(arena, name);
                multi_block->image.data = png_copy;
                multi_block->image.size = png_size;
                multi_block->image.pixel_width = png_width;
                multi_block->image.pixel_height = png_height;
                {
                    size_t zero_block = 0u;
                    status = qw_fixed_page_set_reading_order(
                        multi_page, &zero_block, 1u, 0.99, 1);
                    if (status != QW_STATUS_OK) {
                        qw_buffer_free(&raw);
                        return status;
                    }
                }
            }
            if (report != NULL) {
                QwMetrics *metrics = qw_report_metrics(report);
                metrics->bytes_read = raw.size;
                metrics->pages = last - first + 1u;
                metrics->blocks = last - first + 1u;
            }
            qw_buffer_free(&raw);
            return QW_STATUS_OK;
        }
    }
    if (options != NULL && options->has_page_range) {
        if (options->page_first != 0) {
            if (report != NULL) {
                qw_report_add_error(
                    report, QW_STATUS_ERR_UNSUPPORTED,
                    "image/page_range_unsupported",
                    "a still image has exactly one page; a page range does not apply");
            }
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    }
    status = qw_document_builder_set_source(builder, format, raw.size, path);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }
    status = qw_document_builder_enable_view(builder, QW_VIEW_FIXED);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }

    arena = qw_document_builder_arena(builder);
    copy = (uint8_t *)qw_arena_alloc(arena, raw.size, 1);
    if (copy == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(copy, raw.data, raw.size);

    {
        QwMetadata *metadata = qw_document_builder_metadata(builder);
        if (metadata != NULL) {
            metadata->title = qw_arena_strdup(arena, name);
            metadata->page_count = 1u;
            metadata->has_page_count = 1;
        }
    }

    page = qw_builder_add_fixed_page(builder, (double)width, (double)height, 0);
    if (page == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    block = qw_fixed_page_add_block(page, QW_FIXED_IMAGE);
    if (block == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    block->bbox.x0 = 0.0;
    block->bbox.y0 = 0.0;
    block->bbox.x1 = (double)width;
    block->bbox.y1 = (double)height;
    block->confidence = 0.99;
    block->has_confidence = 1;
    block->image.media_type = qw_arena_strdup(arena, mime);
    block->image.name = qw_arena_strdup(arena, name);
    block->image.data = copy;
    block->image.size = raw.size;
    block->image.pixel_width = width;
    block->image.pixel_height = height;
    if (block->image.media_type == NULL || block->image.name == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    status = qw_fixed_page_set_reading_order(page, &zero, 1u, 0.99, 1);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }

    if (report != NULL) {
        QwMetrics *metrics = qw_report_metrics(report);
        metrics->bytes_read = raw.size;
        metrics->pages = 1u;
        metrics->blocks = 1u;
    }
    qw_buffer_free(&raw);
    return QW_STATUS_OK;
}

/* ----------------------------------------------------------------- write --- */

static const QwImage *qw_image_first_figure(const QwDocument *document) {
    const QwFixedView *fixed = qw_document_fixed(document);
    size_t page_index;
    size_t block_index;
    if (fixed == NULL) {
        return NULL;
    }
    for (page_index = 0; page_index < fixed->page_count; page_index++) {
        const QwFixedPage *page = &fixed->pages[page_index];
        for (block_index = 0; block_index < page->block_count; block_index++) {
            const QwFixedBlock *block = &page->blocks[block_index];
            if (block->kind == QW_FIXED_IMAGE && block->image.data != NULL &&
                block->image.size > 0u) {
                return &block->image;
            }
        }
    }
    return NULL;
}

static int qw_image_write_as(const QwDocument *document,
                             const QwWriteOptions *options, QwSink *sink,
                             QwReport *report, const char *target) {
    const QwImage *image;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    int status;

    if (document == NULL || sink == NULL || target == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL && options->profile != NULL) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "image/profile_unsupported",
                                "image targets do not support writer profiles");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qwimage_registry_target_is_supported(target)) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "image/unsupported_target",
                                "the image provider cannot write this target");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    {
        const QwFixedView *fixed = qw_document_fixed(document);
        int single_covering = 0;
        if (fixed != NULL && fixed->page_count > 0u &&
            fixed->pages[0].block_count == 1u) {
            const QwFixedPage *page = &fixed->pages[0];
            const QwFixedBlock *block = &page->blocks[0];
            if (block->kind == QW_FIXED_IMAGE && block->image.data != NULL &&
                block->image.size != 0u &&
                (double)block->image.pixel_width == page->width &&
                (double)block->image.pixel_height == page->height &&
                block->bbox.x0 <= 0.5 && block->bbox.y0 <= 0.5 &&
                block->bbox.x1 >= page->width - 0.5 &&
                block->bbox.y1 >= page->height - 0.5) {
                single_covering = 1;
            }
        }
        if (fixed != NULL && fixed->page_count > 0u && !single_covering) {
            /* The page has scaled or multiple images: composite them onto a
             * white canvas at the page size. */
            const QwFixedPage *page = &fixed->pages[0];
            QwImageRasterBlock *blocks = NULL;
            size_t block_count = 0u;
            size_t index;
            uint32_t width = 0u;
            uint32_t height = 0u;
            int raster_status;
            if (page->width > 0.0 && page->height > 0.0) {
                width = (uint32_t)(page->width + 0.5);
                height = (uint32_t)(page->height + 0.5);
            }
            if (width != 0u && height != 0u &&
                page->block_count > 0u &&
                page->block_count <= SIZE_MAX / sizeof(*blocks)) {
                blocks = (QwImageRasterBlock *)malloc(
                    page->block_count * sizeof(*blocks));
            }
            if (blocks != NULL) {
                for (index = 0; index < page->block_count; ++index) {
                    const QwFixedBlock *block = &page->blocks[index];
                    if (block->kind != QW_FIXED_IMAGE ||
                        block->image.data == NULL ||
                        block->image.size == 0u) {
                        continue;
                    }
                    blocks[block_count].data = block->image.data;
                    blocks[block_count].size = block->image.size;
                    blocks[block_count].x0 = block->bbox.x0;
                    blocks[block_count].y0 = block->bbox.y0;
                    blocks[block_count].x1 = block->bbox.x1;
                    blocks[block_count].y1 = block->bbox.y1;
                    blocks[block_count].rotation = page->rotation;
                    block_count++;
                }
                if (block_count > 0u) {
                    uint8_t *raster = NULL;
                    size_t raster_size = 0u;
                    raster_status = qwimage_reader_raster(
                        target, width, height, blocks, block_count, &raster,
                        &raster_size);
                    free(blocks);
                    if (raster_status == QW_STATUS_OK) {
                        status = qw_sink_write_all(sink, raster, raster_size);
                        qwimage_reader_free_buffer(raster);
                        if (status == QW_STATUS_OK && report != NULL) {
                            qw_report_metrics(report)->bytes_written =
                                raster_size;
                        }
                        return status;
                    }
                    if (report != NULL) {
                        qw_report_add_error(
                            report, QW_STATUS_ERR_DECODE,
                            "image/raster_failed",
                            "the page images could not be composited");
                    }
                    return QW_STATUS_ERR_DECODE;
                }
                free(blocks);
            }
        }
    }
    image = qw_image_first_figure(document);
    if (image == NULL) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "image/no_image_block",
                                "the document has no Fixed image block to encode");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }

    if (image->media_type != NULL &&
        strcmp(image->media_type, qwimage_registry_mime(target)) == 0) {
        status = qw_sink_write_all(sink, image->data, image->size);
        if (status == QW_STATUS_OK && report != NULL) {
            qw_report_metrics(report)->bytes_written = image->size;
        }
        return status;
    }

    status = qwimage_reader_transcode(image->data, image->size, target,
                                      &encoded, &encoded_size);
    if (status != QW_STATUS_OK) {
        return qw_image_status_to_core(status, report,
                                       "image/transcode_failed");
    }
    status = qw_sink_write_all(sink, encoded, encoded_size);
    qwimage_reader_free_buffer(encoded);
    if (status == QW_STATUS_OK && report != NULL) {
        qw_report_metrics(report)->bytes_written = encoded_size;
    }
    return status;
}

#define QW_IMAGE_WRITE_PROVIDER(name, target_id, target_text)                 \
    static const char *const qw_image_##name##_formats[] = {target_text};     \
    static const char *const qw_image_##name##_targets[] = {target_text};     \
    static int qw_image_write_##name(const QwProvider *provider,             \
                                     const QwDocument *document,              \
                                     const QwWriteOptions *options,           \
                                     QwSink *sink, QwReport *report) {        \
        (void)provider;                                                       \
        return qw_image_write_as(document, options, sink, report,             \
                                 target_text);                                \
    }                                                                         \
    static const QwProvider qw_image_##name##_provider = {                    \
        "image-" target_id, "1", qw_image_##name##_formats, 1, NULL, 0,       \
        {0, QW_TIER_T3, QW_QUALITY_C, 0, NULL},                               \
        {qw_image_##name##_targets, 1, QW_VIEW_MASK(QW_VIEW_FIXED),           \
         QW_VIEW_MASK(QW_VIEW_FIXED),                                         \
         QW_FEATURE_IMAGE | QW_FEATURE_METADATA, QW_TIER_T2, QW_QUALITY_B,    \
         qw_image_write_##name},                                              \
        {0, 0, 0, 0, 0, 0, 0},                                                \
        {"corpus/quirewise-image/image@1.0", NULL, 0, "reports/quirewise-image/image.json"}, NULL, 0};

#if QWIMAGE_ENABLE_FORMAT_PNG
QW_IMAGE_WRITE_PROVIDER(png, "png", "png")
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
QW_IMAGE_WRITE_PROVIDER(bmp, "bmp", "bmp")
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
QW_IMAGE_WRITE_PROVIDER(tiff, "tiff", "tiff")
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
QW_IMAGE_WRITE_PROVIDER(jpg, "jpg", "jpg")
#endif
#if QWIMAGE_ENABLE_FORMAT_WEBP
QW_IMAGE_WRITE_PROVIDER(webp, "webp", "webp")
#endif
#if QWIMAGE_ENABLE_FORMAT_TGA
QW_IMAGE_WRITE_PROVIDER(tga, "tga", "tga")
#endif
#if QWIMAGE_ENABLE_FORMAT_QOI
QW_IMAGE_WRITE_PROVIDER(qoi, "qoi", "qoi")
#endif
#if QWIMAGE_ENABLE_FORMAT_PPM
QW_IMAGE_WRITE_PROVIDER(ppm, "ppm", "ppm")
#endif
#if QWIMAGE_ENABLE_FORMAT_GIF
QW_IMAGE_WRITE_PROVIDER(gif, "gif", "gif")
#endif
#if QWIMAGE_ENABLE_FORMAT_HDR
QW_IMAGE_WRITE_PROVIDER(hdr, "hdr", "hdr")
#endif
#if QWIMAGE_ENABLE_FORMAT_SGI
QW_IMAGE_WRITE_PROVIDER(sgi, "sgi", "sgi")
#endif
#if QWIMAGE_ENABLE_FORMAT_PCX
QW_IMAGE_WRITE_PROVIDER(pcx, "pcx", "pcx")
#endif
#if QWIMAGE_ENABLE_FORMAT_PAM
QW_IMAGE_WRITE_PROVIDER(pam, "pam", "pam")
#endif
#if QWIMAGE_ENABLE_FORMAT_MTV
QW_IMAGE_WRITE_PROVIDER(mtv, "mtv", "mtv")
#endif
#if QWIMAGE_ENABLE_FORMAT_AVS
QW_IMAGE_WRITE_PROVIDER(avs, "avs", "avs")
#endif
#if QWIMAGE_ENABLE_FORMAT_DDS
QW_IMAGE_WRITE_PROVIDER(dds, "dds", "dds")
#endif
#if QWIMAGE_ENABLE_FORMAT_FF
QW_IMAGE_WRITE_PROVIDER(ff, "ff", "ff")
#endif
#if QWIMAGE_ENABLE_FORMAT_AAI
QW_IMAGE_WRITE_PROVIDER(aai, "aai", "aai")
#endif
#if QWIMAGE_ENABLE_FORMAT_RAS
QW_IMAGE_WRITE_PROVIDER(ras, "ras", "ras")
#endif
#if QWIMAGE_ENABLE_FORMAT_MIFF
QW_IMAGE_WRITE_PROVIDER(miff, "miff", "miff")
#endif
#if QWIMAGE_ENABLE_FORMAT_AVIF
QW_IMAGE_WRITE_PROVIDER(avif, "avif", "avif")
#endif
#if QWIMAGE_ENABLE_FORMAT_HEIC
QW_IMAGE_WRITE_PROVIDER(heic, "heic", "heic")
#endif

/* -------------------------------------------------------------- provider --- */

static QwProvider qw_image_provider_descriptor;
static atomic_int qw_image_provider_ready = 0;
static atomic_int qw_image_provider_lock = 0;

static void qw_image_provider_init(void)
{
    size_t format_count = 0u;
    size_t extension_count = 0u;
    size_t magic_count = 0u;
    const char *const *formats;
    const QwExtension *extensions;
    const QwMagic *magic;
    if (atomic_load(&qw_image_provider_ready) != 0) {
        return;
    }
    while (atomic_exchange(&qw_image_provider_lock, 1) != 0) {
    }
    if (atomic_load(&qw_image_provider_ready) == 0) {
        formats = qwimage_registry_formats(&format_count);
        extensions = qwimage_registry_extensions(&extension_count);
        magic = qwimage_registry_magic(&magic_count);
        qw_image_provider_descriptor.id = "image";
        qw_image_provider_descriptor.version = "1";
        qw_image_provider_descriptor.formats = formats;
        qw_image_provider_descriptor.format_count = format_count;
        qw_image_provider_descriptor.extensions = extensions;
        qw_image_provider_descriptor.extension_count = extension_count;
        qw_image_provider_descriptor.read.views =
            QW_VIEW_MASK(QW_VIEW_FIXED);
        qw_image_provider_descriptor.read.tier = QW_TIER_T2;
        qw_image_provider_descriptor.read.quality = QW_QUALITY_B;
        qw_image_provider_descriptor.read.repair_levels = 0u;
        qw_image_provider_descriptor.read.run = qw_image_read;
        qw_image_provider_descriptor.write.targets = NULL;
        qw_image_provider_descriptor.write.target_count = 0u;
        qw_image_provider_descriptor.write.accepts =
            QW_VIEW_MASK(QW_VIEW_FIXED);
        qw_image_provider_descriptor.write.native_views =
            QW_VIEW_MASK(QW_VIEW_FIXED);
        qw_image_provider_descriptor.write.preserves = 0u;
        qw_image_provider_descriptor.write.tier = QW_TIER_T3;
        qw_image_provider_descriptor.write.quality = QW_QUALITY_C;
        qw_image_provider_descriptor.write.run = NULL;
        memset(&qw_image_provider_descriptor.limits, 0,
               sizeof(qw_image_provider_descriptor.limits));
        qw_image_provider_descriptor.conformance.corpus =
            "corpus/quirewise-image/image@1.0";
        qw_image_provider_descriptor.conformance.oracle = NULL;
        qw_image_provider_descriptor.conformance.oracle_count = 0u;
        qw_image_provider_descriptor.conformance.report =
            "reports/quirewise-image/image.json";
        qw_image_provider_descriptor.magic = magic;
        qw_image_provider_descriptor.magic_count = magic_count;
        atomic_store(&qw_image_provider_ready, 1);
    }
    atomic_store(&qw_image_provider_lock, 0);
}

static const QwProvider *const qw_image_write_providers[] = {
#if QWIMAGE_ENABLE_FORMAT_PNG
    &qw_image_png_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    &qw_image_bmp_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    &qw_image_tiff_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    &qw_image_jpg_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_WEBP
    &qw_image_webp_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_TGA
    &qw_image_tga_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_QOI
    &qw_image_qoi_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_PPM
    &qw_image_ppm_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_GIF
    &qw_image_gif_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_HDR
    &qw_image_hdr_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_SGI
    &qw_image_sgi_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_PCX
    &qw_image_pcx_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_PAM
    &qw_image_pam_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_MTV
    &qw_image_mtv_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_AVS
    &qw_image_avs_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_DDS
    &qw_image_dds_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_FF
    &qw_image_ff_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_AAI
    &qw_image_aai_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_RAS
    &qw_image_ras_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_MIFF
    &qw_image_miff_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_AVIF
    &qw_image_avif_provider,
#endif
#if QWIMAGE_ENABLE_FORMAT_HEIC
    &qw_image_heic_provider,
#endif
    NULL};

const QwProvider *quirewise_image_provider(void) {
    qw_image_provider_init();
    return &qw_image_provider_descriptor;
}

QwStatus quirewise_image_register(QwError *error) {
    size_t i;
    qw_image_provider_init();
    int status = qw_registry_register(&qw_image_provider_descriptor, error);
    if (status != QW_STATUS_OK) {
        return status;
    }
    for (i = 0; i < sizeof(qw_image_write_providers) /
                        sizeof(qw_image_write_providers[0]);
         i++) {
        if (qw_image_write_providers[i] == NULL) {
            break;
        }
        status = qw_registry_register(qw_image_write_providers[i], error);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}
