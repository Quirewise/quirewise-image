/*
 * Adapter capability declarations (M8-A2).
 *
 * This is the single runtime declaration table for compiled adapters.  It
 * states only capabilities the existing Image adapter layer actually
 * implements; unsupported variants are left unset rather than advertised.
 */

#include "quirewise/image/adapter.h"

#include "quirewise/image/build.h"
#include "quirewise/image/pixels.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct QwImageVariantDecl {
    const char *format;
    const char *variants;
} QwImageVariantDecl;

static const QwImageVariantDecl qw_image_variants[] = {
    {"png", "static,interlaced,alpha,tRNS,16-bit"},
    {"apng", "animation,blend,dispose,canvas-offsets"},
    {"jpg", "baseline,progressive,444,422,420,411,cmyk,orientation"},
    {"gif", "single,animation,interlace,disposal"},
    {"webp", "VP8,VP8L,alpha,animation"},
    {"tiff", "classic,bigtiff,pages,strips,tiles,orientation,alpha"},
    {"bmp", "1/4/8/24/32-bit,RLE4,RLE8,bitfields"},
    {"psd", "composite,layers"},
    {"psb", "composite,layers,large-file"},
    {"exr", "half,float,scanline,dwa,piz,zips"},
    {"miff", "8/16-bit,RLE,ZIP,bzip2,LZMA,float"},
    {"ico", "multi-entry-selection,embedded-png"},
    {"cur", "multi-entry-selection,embedded-png"},
    {"heic", "lossy-420,clean-aperture"},
    {"avif", "lossless,rgb24"}};

static const char *const qw_image_write_formats[] = {
    "png", "bmp", "tiff", "jpg", "webp", "tga", "qoi", "ppm", "gif", "hdr",
    "sgi", "pcx", "pam", "mtv", "avs", "dds", "ff", "aai", "ras", "miff",
    "avif", "heic"};

static const char *const qw_image_region_formats[] = {
    "png", "bmp", "jpg", "tiff"};

static const char *const qw_image_metadata_formats[] = {
    "png", "jpg", "gif", "webp", "tiff", "bmp"};

static const char *const qw_image_sequence_formats[] = {
    "apng", "gif", "webp", "tiff", "psd", "psb", "dcm", "dcx"};

static int qw_adapter_in_list(const char *const *items, size_t count,
                              const char *format)
{
    size_t i;
    for (i = 0u; i < count; ++i) {
        if (strcmp(items[i], format) == 0) {
            return 1;
        }
    }
    return 0;
}

static const char *qw_adapter_variants(const char *format)
{
    size_t i;
    for (i = 0u; i < sizeof(qw_image_variants) / sizeof(qw_image_variants[0]);
         ++i) {
        if (strcmp(qw_image_variants[i].format, format) == 0) {
            return qw_image_variants[i].variants;
        }
    }
    return NULL;
}

static const char *qw_adapter_canonical(const char *format)
{
    if (format == NULL) {
        return NULL;
    }
    if (strcmp(format, "jpeg") == 0 || strcmp(format, "pjpg") == 0) {
        return "jpg";
    }
    if (strcmp(format, "tif") == 0) {
        return "tiff";
    }
    if (strcmp(format, "heif") == 0 || strcmp(format, "hif") == 0) {
        return "heic";
    }
    return format;
}

static void qw_adapter_zero_record(QwImageFormatInfo *out)
{
    uint32_t size = out->struct_size;
    uint32_t version = out->version;
    memset(out, 0, sizeof(*out));
    out->struct_size = size;
    out->version = version;
}

void qwimage_format_info_init(QwImageFormatInfo *info)
{
    if (info != NULL) {
        memset(info, 0, sizeof(*info));
        info->struct_size = (uint32_t)sizeof(*info);
        info->version = QWIMAGE_ADAPTER_API_VERSION;
    }
}

QwStatus qwimage_format_info(const char *format, QwImageFormatInfo *out)
{
    const char *canonical;
    const char *variants;
    const char *limits;
    size_t i;
    int sequence;
    int write_target;

    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (out->struct_size != (uint32_t)sizeof(*out) ||
        out->version != QWIMAGE_ADAPTER_API_VERSION || out->reserved0 != 0u) {
        qw_adapter_zero_record(out);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    for (i = 0u; i < sizeof(out->reserved) / sizeof(out->reserved[0]); ++i) {
        if (out->reserved[i] != 0u) {
            qw_adapter_zero_record(out);
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
    }
    if (format == NULL) {
        qw_adapter_zero_record(out);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    canonical = qw_adapter_canonical(format);
    if (!qwimage_build_format_enabled(canonical)) {
        qw_adapter_zero_record(out);
        return QW_STATUS_ERR_UNSUPPORTED;
    }

    sequence = qw_adapter_in_list(qw_image_sequence_formats,
                                  sizeof(qw_image_sequence_formats) /
                                      sizeof(qw_image_sequence_formats[0]),
                                  canonical);
    write_target = qw_adapter_in_list(
        qw_image_write_formats,
        sizeof(qw_image_write_formats) / sizeof(qw_image_write_formats[0]),
        canonical);
    variants = qw_adapter_variants(canonical);
    limits = sequence
                 ? "single-page sources retain native bytes; multi-page inputs expose PNG Fixed pages; codec limits may be tighter than the Image budget"
                 : "single-page source retains native bytes in the Fixed block; codec limits may be tighter than the Image budget";

    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = QWIMAGE_ADAPTER_API_VERSION;
    if (strlen(canonical) >= sizeof(out->format)) {
        return QW_STATUS_ERR_INTERNAL;
    }
    memcpy(out->format, canonical, strlen(canonical) + 1u);
    out->flags = QWIMAGE_ADAPTER_PROBE | QWIMAGE_ADAPTER_LIMITS |
                 QWIMAGE_ADAPTER_NATIVE_PAYLOAD;
    if (variants != NULL) {
        out->flags |= QWIMAGE_ADAPTER_VARIANTS;
    }
    if (qw_adapter_in_list(qw_image_metadata_formats,
                           sizeof(qw_image_metadata_formats) /
                               sizeof(qw_image_metadata_formats[0]),
                           canonical)) {
        out->flags |= QWIMAGE_ADAPTER_METADATA;
    }
    if (qw_adapter_in_list(qw_image_region_formats,
                           sizeof(qw_image_region_formats) /
                               sizeof(qw_image_region_formats[0]),
                           canonical)) {
        out->flags |= QWIMAGE_ADAPTER_REGION_DECODE;
    }
    if (sequence) {
        out->flags |= QWIMAGE_ADAPTER_SEQUENCE;
    }
    if (write_target) {
        out->flags |= QWIMAGE_ADAPTER_WRITE_TARGET;
    }
    out->max_width = (uint64_t)QWIMAGE_PIXELS_MAX_DIMENSION;
    out->max_height = (uint64_t)QWIMAGE_PIXELS_MAX_DIMENSION;
    out->max_pixels = (uint64_t)QWIMAGE_PIXELS_MAX_DECODED_PIXELS;
    out->max_bytes = out->max_pixels * UINT64_C(4);
    out->variants = variants;
    out->limits = limits;
    return QW_STATUS_OK;
}

QwStatus qwimage_format_info_at(size_t index, QwImageFormatInfo *out)
{
    const char *format;
    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (index >= qwimage_build_format_count()) {
        if (out->struct_size == (uint32_t)sizeof(*out) &&
            out->version == QWIMAGE_ADAPTER_API_VERSION) {
            qw_adapter_zero_record(out);
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    format = qwimage_build_format_at(index);
    return qwimage_format_info(format, out);
}
