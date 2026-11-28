#include <stdio.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"

#include "image_reader.h"

/* --------------------------------------------------------------- formats --- */

static const char *const qw_image_formats[] = {
    "png", "jpg", "bmp", "tiff", "gif", "webp", "jp2",
    "psd", "tga", "qoi", "ppm", "hdr", "sgi", "pcx", "dcm", "ico"};

static const QwExtension qw_image_extensions[] = {
    {".png", "png"},  {".jpg", "jpg"},   {".jpeg", "jpg"},
    {".jpe", "jpg"},  {".bmp", "bmp"},   {".dib", "bmp"},
    {".tif", "tiff"}, {".tiff", "tiff"}, {".gif", "gif"},
    {".webp", "webp"},{".jp2", "jp2"},   {".j2k", "jp2"},
    {".psd", "psd"},  {".tga", "tga"},   {".qoi", "qoi"},
    {".ppm", "ppm"},  {".pnm", "ppm"},   {".hdr", "hdr"},
    {".sgi", "sgi"},  {".pcx", "pcx"},   {".dcm", "dcm"},
    {".ico", "ico"}};

static const char *const qw_image_targets[] = {
    "png", "bmp", "tiff", "jpg", "webp", "tga",
    "qoi", "ppm", "gif", "hdr", "sgi", "pcx"};

/* ----------------------------------------------------------------- magic --- */

static const uint8_t qw_magic_png[] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au,
                                       0x1Au, 0x0Au};
static const uint8_t qw_magic_jpg[] = {0xFFu, 0xD8u, 0xFFu};
static const uint8_t qw_magic_gif[] = {'G', 'I', 'F', '8'};
static const uint8_t qw_magic_bmp[] = {'B', 'M'};
static const uint8_t qw_magic_tiff_le[] = {'I', 'I', 0x2Au, 0x00u};
static const uint8_t qw_magic_tiff_be[] = {'M', 'M', 0x00u, 0x2Au};
static const uint8_t qw_magic_webp[] = {'W', 'E', 'B', 'P'};
static const uint8_t qw_magic_jp2[] = {0x6Au, 0x50u, 0x20u, 0x20u,
                                       0x0Du, 0x0Au, 0x87u, 0x0Au};
static const uint8_t qw_magic_psd[] = {'8', 'B', 'P', 'S'};
static const uint8_t qw_magic_qoi[] = {'q', 'o', 'i', 'f'};
static const uint8_t qw_magic_hdr[] = {'#', '?', 'R', 'A', 'D'};
static const uint8_t qw_magic_dcm[] = {'D', 'I', 'C', 'M'};
static const uint8_t qw_magic_ico[] = {0x00u, 0x00u, 0x01u, 0x00u};

static const QwMagic qw_image_magic[] = {
    {qw_magic_png, sizeof(qw_magic_png), 0, "png", 100},
    {qw_magic_jpg, sizeof(qw_magic_jpg), 0, "jpg", 100},
    {qw_magic_gif, sizeof(qw_magic_gif), 0, "gif", 90},
    {qw_magic_bmp, sizeof(qw_magic_bmp), 0, "bmp", 90},
    {qw_magic_tiff_le, sizeof(qw_magic_tiff_le), 0, "tiff", 95},
    {qw_magic_tiff_be, sizeof(qw_magic_tiff_be), 0, "tiff", 95},
    {qw_magic_webp, sizeof(qw_magic_webp), 8, "webp", 95},
    {qw_magic_jp2, sizeof(qw_magic_jp2), 4, "jp2", 95},
    {qw_magic_psd, sizeof(qw_magic_psd), 0, "psd", 95},
    {qw_magic_qoi, sizeof(qw_magic_qoi), 0, "qoi", 95},
    {qw_magic_hdr, sizeof(qw_magic_hdr), 0, "hdr", 80},
    {qw_magic_dcm, sizeof(qw_magic_dcm), 128, "dcm", 95},
    {qw_magic_ico, sizeof(qw_magic_ico), 0, "ico", 80}};

/* ---------------------------------------------------------------- helpers --- */

static const char *qw_image_mime(const char *format) {
    if (format == NULL) {
        return "application/octet-stream";
    }
    if (strcmp(format, "png") == 0) {
        return "image/png";
    }
    if (strcmp(format, "jpg") == 0 || strcmp(format, "jpeg") == 0) {
        return "image/jpeg";
    }
    if (strcmp(format, "bmp") == 0) {
        return "image/bmp";
    }
    if (strcmp(format, "tiff") == 0 || strcmp(format, "tif") == 0) {
        return "image/tiff";
    }
    if (strcmp(format, "gif") == 0) {
        return "image/gif";
    }
    if (strcmp(format, "webp") == 0) {
        return "image/webp";
    }
    if (strcmp(format, "jp2") == 0) {
        return "image/jp2";
    }
    if (strcmp(format, "psd") == 0) {
        return "image/vnd.adobe.photoshop";
    }
    if (strcmp(format, "tga") == 0) {
        return "image/x-tga";
    }
    if (strcmp(format, "qoi") == 0) {
        return "image/qoi";
    }
    if (strcmp(format, "ppm") == 0 || strcmp(format, "pnm") == 0) {
        return "image/x-portable-pixmap";
    }
    if (strcmp(format, "hdr") == 0) {
        return "image/vnd.radiance";
    }
    if (strcmp(format, "sgi") == 0) {
        return "image/x-sgi";
    }
    if (strcmp(format, "pcx") == 0) {
        return "image/x-pcx";
    }
    if (strcmp(format, "dcm") == 0) {
        return "application/dicom";
    }
    if (strcmp(format, "ico") == 0) {
        return "image/x-icon";
    }
    return "application/octet-stream";
}

static const char *qw_image_basename(const char *path) {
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

static int qw_image_status_to_core(int reader_status, QwReport *report,
                                   const char *code) {
    QwStatus status;
    switch (reader_status) {
    case QWIMAGE_READER_ERR_INVALID_ARGUMENT:
        status = QW_STATUS_ERR_INVALID_ARGUMENT;
        break;
    case QWIMAGE_READER_ERR_OUT_OF_MEMORY:
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        break;
    case QWIMAGE_READER_ERR_IO:
        status = QW_STATUS_ERR_IO;
        break;
    case QWIMAGE_READER_ERR_FORMAT:
        status = QW_STATUS_ERR_FORMAT;
        break;
    case QWIMAGE_READER_ERR_RESOURCE_LIMIT:
        status = QW_STATUS_ERR_RESOURCE_LIMIT;
        break;
    case QWIMAGE_READER_ERR_EXTERNAL_DECODER_REQUIRED:
        status = QW_STATUS_ERR_EXTERNAL_DECODER_REQUIRED;
        break;
    case QWIMAGE_READER_ERR_DECODE:
        status = QW_STATUS_ERR_DECODE;
        break;
    case QWIMAGE_READER_ERR_UNSUPPORTED:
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
                         QwDocumentBuilder *builder, QwReport *report) {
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
    size_t zero = 0;
    int status;

    (void)provider;
    if (options != NULL && options->has_page_range) {
        if (options->page_first != 0 || options->page_last != 0) {
            if (report != NULL) {
                qw_report_add_error(
                    report, QW_STATUS_ERR_UNSUPPORTED,
                    "image/page_range_unsupported",
                    "a still image has exactly one page; a page range does not apply");
            }
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    }

    format = options != NULL && options->format_hint != NULL
                 ? options->format_hint
                 : "img";
    path = options != NULL ? options->source_path : NULL;
    mime = qw_image_mime(format);
    name = qw_image_basename(path);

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
    if (status != QWIMAGE_READER_OK) {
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

static int qw_image_target_supported(const char *target) {
    size_t i;
    if (target == NULL) {
        return 0;
    }
    for (i = 0; i < sizeof(qw_image_targets) / sizeof(qw_image_targets[0]);
         i++) {
        if (strcmp(qw_image_targets[i], target) == 0) {
            return 1;
        }
    }
    return 0;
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
    if (!qw_image_target_supported(target)) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "image/unsupported_target",
                                "the image provider cannot write this target");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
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
        strcmp(image->media_type, qw_image_mime(target)) == 0) {
        status = qw_sink_write_all(sink, image->data, image->size);
        if (status == QW_STATUS_OK && report != NULL) {
            qw_report_metrics(report)->bytes_written = image->size;
        }
        return status;
    }

    status = qwimage_reader_transcode(image->data, image->size, target,
                                      &encoded, &encoded_size);
    if (status != QWIMAGE_READER_OK) {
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
        {"conformance/image", NULL, 0, "reports/image.json"}, NULL, 0};

QW_IMAGE_WRITE_PROVIDER(png, "png", "png")
QW_IMAGE_WRITE_PROVIDER(bmp, "bmp", "bmp")
QW_IMAGE_WRITE_PROVIDER(tiff, "tiff", "tiff")
QW_IMAGE_WRITE_PROVIDER(jpg, "jpg", "jpg")
QW_IMAGE_WRITE_PROVIDER(webp, "webp", "webp")
QW_IMAGE_WRITE_PROVIDER(tga, "tga", "tga")
QW_IMAGE_WRITE_PROVIDER(qoi, "qoi", "qoi")
QW_IMAGE_WRITE_PROVIDER(ppm, "ppm", "ppm")
QW_IMAGE_WRITE_PROVIDER(gif, "gif", "gif")
QW_IMAGE_WRITE_PROVIDER(hdr, "hdr", "hdr")
QW_IMAGE_WRITE_PROVIDER(sgi, "sgi", "sgi")
QW_IMAGE_WRITE_PROVIDER(pcx, "pcx", "pcx")

/* -------------------------------------------------------------- provider --- */

static const QwProvider qw_image_provider_descriptor = {
    "image",
    "1",
    qw_image_formats,
    sizeof(qw_image_formats) / sizeof(qw_image_formats[0]),
    qw_image_extensions,
    sizeof(qw_image_extensions) / sizeof(qw_image_extensions[0]),
    {QW_VIEW_MASK(QW_VIEW_FIXED), QW_TIER_T2, QW_QUALITY_B, 0, qw_image_read},
    {NULL, 0, QW_VIEW_MASK(QW_VIEW_FIXED), QW_VIEW_MASK(QW_VIEW_FIXED), 0,
     QW_TIER_T3, QW_QUALITY_C, NULL},
    {0, 0, 0, 0, 0, 0, 0},
    {"conformance/image", NULL, 0, "reports/image.json"},
    qw_image_magic,
    sizeof(qw_image_magic) / sizeof(qw_image_magic[0])};

static const QwProvider *const qw_image_write_providers[] = {
    &qw_image_png_provider,
    &qw_image_bmp_provider,
    &qw_image_tiff_provider,
    &qw_image_jpg_provider,
    &qw_image_webp_provider,
    &qw_image_tga_provider,
    &qw_image_qoi_provider,
    &qw_image_ppm_provider,
    &qw_image_gif_provider,
    &qw_image_hdr_provider,
    &qw_image_sgi_provider,
    &qw_image_pcx_provider};

const QwProvider *quirewise_image_provider(void) {
    return &qw_image_provider_descriptor;
}

int quirewise_image_register(QwError *error) {
    size_t i;
    int status = qw_registry_register(&qw_image_provider_descriptor, error);
    if (status != QW_STATUS_OK) {
        return status;
    }
    for (i = 0; i < sizeof(qw_image_write_providers) /
                        sizeof(qw_image_write_providers[0]);
         i++) {
        status = qw_registry_register(qw_image_write_providers[i], error);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}



