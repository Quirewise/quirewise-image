#ifndef QUIREWISE_IMAGE_METADATA_H
#define QUIREWISE_IMAGE_METADATA_H

/*
 * Quirewise::Image ancillary metadata and colour configuration surface.
 *
 * Image exposes the PNG-owned metadata model (validation, retention, explicit
 * loss authorization, chunk-preserving embed) under Image-owned types so
 * consumers do not depend on PNG types directly.  The PNG library keeps every
 * format rule: parsing/validation of known chunks, resource limits, safe-to-
 * copy rules and byte-for-byte chunk payload preservation.  No pixel data or
 * pixel precision is changed by any function in this header.
 *
 * Malformed known chunks are diagnosed, never silently accepted.  Removing a
 * chunk kind requires explicit authorization (allow_loss_mask); silent
 * stripping is impossible.  Embedding inserts retained chunks into an already
 * encoded PNG without touching pixel bytes; unsafe-to-copy chunks require the
 * QWIMAGE_META_EMBED_COPY_UNSAFE_CHUNKS flag (the caller asserts intent, e.g.
 * unchanged pixels or deliberately preserved colour space).
 *
 * Colour management itself (ICC application/gamma correction/HDR tone
 * mapping) is NOT performed here; this surface reports/preserves/removes the
 * chunks.  That limitation is recorded in the capability matrix.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/image/pixels.h"
#include "quirewise/image/precision.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QWIMAGE_METADATA_ABI_VERSION 1u

typedef enum QwImageMetadataKind {
    QWIMAGE_META_UNKNOWN = 0,
    QWIMAGE_META_CHRM = 1,
    QWIMAGE_META_GAMA = 2,
    QWIMAGE_META_ICCP = 3,
    QWIMAGE_META_SBIT = 4,
    QWIMAGE_META_SRGB = 5,
    QWIMAGE_META_CICP = 6,
    QWIMAGE_META_MDCV = 7,
    QWIMAGE_META_CLLI = 8,
    QWIMAGE_META_BKGD = 9,
    QWIMAGE_META_HIST = 10,
    QWIMAGE_META_PHYS = 11,
    QWIMAGE_META_SPLT = 12,
    QWIMAGE_META_TEXT = 13,
    QWIMAGE_META_ZTXT = 14,
    QWIMAGE_META_ITXT = 15,
    QWIMAGE_META_EXIF = 16,
    QWIMAGE_META_TIME = 17,
    QWIMAGE_META_KIND_COUNT = 18
} QwImageMetadataKind;

#define QWIMAGE_META_BIT(kind) (UINT32_C(1) << (unsigned)(kind))
#define QWIMAGE_META_COLOR_MASK                                               \
    (QWIMAGE_META_BIT(QWIMAGE_META_CHRM) | QWIMAGE_META_BIT(QWIMAGE_META_GAMA) | \
     QWIMAGE_META_BIT(QWIMAGE_META_ICCP) | QWIMAGE_META_BIT(QWIMAGE_META_SBIT) | \
     QWIMAGE_META_BIT(QWIMAGE_META_SRGB) | QWIMAGE_META_BIT(QWIMAGE_META_CICP))
#define QWIMAGE_META_HDR_MASK                                                 \
    (QWIMAGE_META_BIT(QWIMAGE_META_MDCV) | QWIMAGE_META_BIT(QWIMAGE_META_CLLI))

#define QWIMAGE_META_FLAG_COMPRESSED 0x00000001u
#define QWIMAGE_META_EMBED_COPY_UNSAFE_CHUNKS 0x00000001u

typedef struct QwImageMetadataLimits {
    size_t struct_size;
    size_t max_chunks;
    size_t max_total_bytes;
    size_t max_icc_profile;
    size_t max_text_bytes;
} QwImageMetadataLimits;

typedef struct QwImageMetadata QwImageMetadata;

typedef struct QwImageMetadataInfo {
    size_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t present_mask;
    uint8_t bit_depth;
    uint8_t color_type;
    uint8_t interlace;
    uint8_t has_gama;
    uint8_t has_chrm;
    uint8_t has_srgb;
    uint8_t has_cicp;
    uint8_t has_sbit;
    uint8_t has_iccp;
    uint8_t has_mdcv;
    uint8_t has_clli;
    uint8_t srgb_intent;
    uint8_t sbit[4];
    uint8_t sbit_count;
    uint8_t cicp[4];
    uint8_t reserved8[2];
    uint32_t gama;
    uint32_t chrm[8];
    uint16_t mdcv[8];
    uint16_t reserved16;
    uint32_t mdcv_max_luminance;
    uint32_t mdcv_min_luminance;
    uint32_t clli_max_cll;
    uint32_t clli_max_fall;
    size_t iccp_profile_size;
    char iccp_name[80];
} QwImageMetadataInfo;

typedef struct QwImageMetadataChunk {
    size_t struct_size;
    uint32_t kind;
    uint32_t flags;
    char type[4];
    const uint8_t *payload;
    size_t payload_size;
} QwImageMetadataChunk;

typedef struct QwImageMetadataText {
    size_t struct_size;
    uint32_t kind;
    uint32_t compressed;
    char keyword[80];
    const char *language;
    size_t language_size;
    const char *translated_keyword;
    size_t translated_keyword_size;
    const uint8_t *text;
    size_t text_size;
} QwImageMetadataText;

void qwimage_metadata_limits_init(QwImageMetadataLimits *limits);
uint32_t qwimage_metadata_abi_version(void);

QwStatus qwimage_metadata_open(const void *data, size_t size,
                               QwImageMetadata **out_meta);
QwStatus qwimage_metadata_open_ex(const void *data, size_t size,
                                  const QwImageMetadataLimits *limits,
                                  QwImageMetadata **out_meta);
void qwimage_metadata_close(QwImageMetadata *meta);

QwStatus qwimage_metadata_info(const QwImageMetadata *meta,
                               QwImageMetadataInfo *out_info);
QwStatus qwimage_metadata_count(const QwImageMetadata *meta, size_t *out_count);
QwStatus qwimage_metadata_chunk(const QwImageMetadata *meta, size_t index,
                                QwImageMetadataChunk *out_chunk);
QwStatus qwimage_metadata_text(const QwImageMetadata *meta, size_t index,
                               QwImageMetadataText *out_text);
QwStatus qwimage_metadata_icc_profile(const QwImageMetadata *meta,
                                      const uint8_t **out_profile,
                                      size_t *out_size);
QwStatus qwimage_metadata_remove(QwImageMetadata *meta, uint32_t remove_mask,
                                 uint32_t allow_loss_mask,
                                 uint32_t *out_removed);

size_t qwimage_metadata_embed_bound(size_t png_size, const QwImageMetadata *meta,
                                    uint32_t flags);
QwStatus qwimage_metadata_embed(const uint8_t *png, size_t png_size,
                                const QwImageMetadata *meta, uint32_t flags,
                                uint8_t *out, size_t out_capacity,
                                size_t *out_size);

/* Convenience writers: encode a raster through Image's PNG encoder and embed
 * retained metadata.  Matrix/multiple-IDAT/palette options are not exposed
 * by this convenience call (the PNG generic writer covers them directly).
 * On success *out_data is malloc'd (release with
 * qwimage_pixels_buffer_release()). */
QwStatus qwimage_pixels_encode_png_with_metadata(const QwImagePixels *image,
                                                 const QwImageMetadata *meta,
                                                 uint32_t flags,
                                                 uint8_t **out_data,
                                                 size_t *out_size);
QwStatus qwimage_pixels16_encode_png_with_metadata(const QwImagePixels16 *image,
                                                   const QwImageMetadata *meta,
                                                   uint32_t flags,
                                                   uint8_t **out_data,
                                                   size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_METADATA_H */
