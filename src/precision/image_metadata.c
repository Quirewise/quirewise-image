/* Quirewise::Image metadata/colour surface: thin Image-owned view over the
 * PNG metadata model.  All validation, limits, safe-to-copy rules and payload
 * preservation stay in quirewise-png. */
#include "quirewise/image/metadata.h"

#include "quirewise/png/png.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

uint32_t qwimage_metadata_abi_version(void)
{
    return QWIMAGE_METADATA_ABI_VERSION;
}

void qwimage_metadata_limits_init(QwImageMetadataLimits *limits)
{
    if (limits == NULL) return;
    memset(limits, 0, sizeof(*limits));
    limits->struct_size = sizeof(*limits);
}

QwStatus qwimage_metadata_open_ex(const void *data, size_t size,
                                  const QwImageMetadataLimits *limits,
                                  QwImageMetadata **out_meta)
{
    QwPngMetadata *png_meta = NULL;
    QwPngMetaLimits png_limits;
    QwStatus status;
    if (out_meta == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_meta = NULL;
    qwpng_meta_limits_init(&png_limits);
    if (limits != NULL) {
        if (limits->struct_size != 0u &&
            limits->struct_size != sizeof(*limits))
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        png_limits.max_chunks = limits->max_chunks;
        png_limits.max_total_bytes = limits->max_total_bytes;
        png_limits.max_icc_profile = limits->max_icc_profile;
        png_limits.max_text_bytes = limits->max_text_bytes;
    }
    status = qwpng_meta_open_ex((const uint8_t *)data, size, &png_limits, &png_meta);
    if (status != QW_STATUS_OK) return status;
    *out_meta = (QwImageMetadata *)png_meta;
    return QW_STATUS_OK;
}

QwStatus qwimage_metadata_open(const void *data, size_t size,
                               QwImageMetadata **out_meta)
{
    return qwimage_metadata_open_ex(data, size, NULL, out_meta);
}

void qwimage_metadata_close(QwImageMetadata *meta)
{
    if (meta == NULL) return;
    qwpng_meta_close((QwPngMetadata *)meta);
}

QwStatus qwimage_metadata_info(const QwImageMetadata *meta,
                               QwImageMetadataInfo *out_info)
{
    QwPngMetaInfo info;
    QwStatus status;
    if (meta == NULL || out_info == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out_info->struct_size != 0u &&
        out_info->struct_size != sizeof(*out_info))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qwpng_meta_info((const QwPngMetadata *)meta, &info);
    if (status != QW_STATUS_OK) return status;
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    out_info->width = info.width;
    out_info->height = info.height;
    out_info->present_mask = info.present_mask;
    out_info->bit_depth = info.bit_depth;
    out_info->color_type = info.color_type;
    out_info->interlace = info.interlace;
    out_info->has_gama = info.has_gama;
    out_info->has_chrm = info.has_chrm;
    out_info->has_srgb = info.has_srgb;
    out_info->has_cicp = info.has_cicp;
    out_info->has_sbit = info.has_sbit;
    out_info->has_iccp = info.has_iccp;
    out_info->has_mdcv = info.has_mdcv;
    out_info->has_clli = info.has_clli;
    out_info->srgb_intent = info.srgb_intent;
    memcpy(out_info->sbit, info.sbit, sizeof(out_info->sbit));
    out_info->sbit_count = info.sbit_count;
    memcpy(out_info->cicp, info.cicp, sizeof(out_info->cicp));
    out_info->gama = info.gama;
    memcpy(out_info->chrm, info.chrm, sizeof(out_info->chrm));
    memcpy(out_info->mdcv, info.mdcv, sizeof(out_info->mdcv));
    out_info->mdcv_max_luminance = info.mdcv_max_luminance;
    out_info->mdcv_min_luminance = info.mdcv_min_luminance;
    out_info->clli_max_cll = info.clli_max_cll;
    out_info->clli_max_fall = info.clli_max_fall;
    out_info->iccp_profile_size = info.iccp_profile_size;
    memcpy(out_info->iccp_name, info.iccp_name, sizeof(out_info->iccp_name));
    return QW_STATUS_OK;
}

QwStatus qwimage_metadata_count(const QwImageMetadata *meta, size_t *out_count)
{
    if (meta == NULL || out_count == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwpng_meta_count((const QwPngMetadata *)meta, out_count);
}

QwStatus qwimage_metadata_chunk(const QwImageMetadata *meta, size_t index,
                                QwImageMetadataChunk *out_chunk)
{
    QwPngMetaChunk chunk;
    QwStatus status;
    if (meta == NULL || out_chunk == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out_chunk->struct_size != 0u &&
        out_chunk->struct_size != sizeof(*out_chunk))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(&chunk, 0, sizeof(chunk));
    chunk.struct_size = sizeof(chunk);
    status = qwpng_meta_chunk((const QwPngMetadata *)meta, index, &chunk);
    if (status != QW_STATUS_OK) return status;
    memset(out_chunk, 0, sizeof(*out_chunk));
    out_chunk->struct_size = sizeof(*out_chunk);
    out_chunk->kind = chunk.kind;
    out_chunk->flags = chunk.flags;
    memcpy(out_chunk->type, chunk.type, sizeof(out_chunk->type));
    out_chunk->payload = chunk.payload;
    out_chunk->payload_size = chunk.payload_size;
    return QW_STATUS_OK;
}

QwStatus qwimage_metadata_text(const QwImageMetadata *meta, size_t index,
                               QwImageMetadataText *out_text)
{
    QwPngText text;
    QwStatus status;
    if (meta == NULL || out_text == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out_text->struct_size != 0u &&
        out_text->struct_size != sizeof(*out_text))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(&text, 0, sizeof(text));
    text.struct_size = sizeof(text);
    status = qwpng_meta_text((const QwPngMetadata *)meta, index, &text);
    if (status != QW_STATUS_OK) return status;
    memset(out_text, 0, sizeof(*out_text));
    out_text->struct_size = sizeof(*out_text);
    out_text->kind = text.kind;
    out_text->compressed = text.compressed;
    memcpy(out_text->keyword, text.keyword, sizeof(out_text->keyword));
    out_text->language = text.language;
    out_text->language_size = text.language_size;
    out_text->translated_keyword = text.translated_keyword;
    out_text->translated_keyword_size = text.translated_keyword_size;
    out_text->text = text.text;
    out_text->text_size = text.text_size;
    return QW_STATUS_OK;
}

QwStatus qwimage_metadata_icc_profile(const QwImageMetadata *meta,
                                      const uint8_t **out_profile,
                                      size_t *out_size)
{
    if (meta == NULL || out_profile == NULL || out_size == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwpng_meta_icc_profile((const QwPngMetadata *)meta, out_profile,
                                  out_size);
}

QwStatus qwimage_metadata_remove(QwImageMetadata *meta, uint32_t remove_mask,
                                 uint32_t allow_loss_mask,
                                 uint32_t *out_removed)
{
    if (meta == NULL || out_removed == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwpng_meta_remove((QwPngMetadata *)meta, remove_mask, allow_loss_mask,
                             out_removed);
}

size_t qwimage_metadata_embed_bound(size_t png_size, const QwImageMetadata *meta,
                                    uint32_t flags)
{
    if (meta == NULL) return 0u;
    return qwpng_meta_embed_bound(png_size, (const QwPngMetadata *)meta, flags);
}

QwStatus qwimage_metadata_embed(const uint8_t *png, size_t png_size,
                                const QwImageMetadata *meta, uint32_t flags,
                                uint8_t *out, size_t out_capacity,
                                size_t *out_size)
{
    if (meta == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwpng_meta_embed(png, png_size, (const QwPngMetadata *)meta, flags,
                            out, out_capacity, out_size);
}

static QwStatus embed_encoded(uint8_t *png, size_t png_size,
                              const QwImageMetadata *meta, uint32_t flags,
                              uint8_t **out_data, size_t *out_size)
{
    size_t bound;
    uint8_t *out;
    QwStatus status;
    if (meta == NULL) {
        *out_data = png;
        *out_size = png_size;
        return QW_STATUS_OK;
    }
    bound = qwimage_metadata_embed_bound(png_size, meta, flags);
    if (bound == 0u) {
        free(png);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    out = (uint8_t *)malloc(bound);
    if (out == NULL) {
        free(png);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    status = qwimage_metadata_embed(png, png_size, meta, flags, out, bound,
                                    out_size);
    free(png);
    if (status != QW_STATUS_OK) {
        free(out);
        *out_data = NULL;
        *out_size = 0u;
        return status;
    }
    *out_data = out;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels_encode_png_with_metadata(const QwImagePixels *image,
                                                 const QwImageMetadata *meta,
                                                 uint32_t flags,
                                                 uint8_t **out_data,
                                                 size_t *out_size)
{
    uint8_t *png = NULL;
    size_t png_size = 0u;
    QwStatus status;
    if (out_data == NULL || out_size == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    if (image == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    status = qwimage_pixels_encode(image, QWIMAGE_ENCODE_PNG, &png, &png_size);
    if (status != QW_STATUS_OK) return status;
    return embed_encoded(png, png_size, meta, flags, out_data, out_size);
}

QwStatus qwimage_pixels16_encode_png_with_metadata(const QwImagePixels16 *image,
                                                   const QwImageMetadata *meta,
                                                   uint32_t flags,
                                                   uint8_t **out_data,
                                                   size_t *out_size)
{
    uint8_t *png = NULL;
    size_t png_size = 0u;
    QwStatus status;
    if (out_data == NULL || out_size == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    if (image == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    status = qwimage_pixels16_encode(image, "png", &png, &png_size);
    if (status != QW_STATUS_OK) return status;
    return embed_encoded(png, png_size, meta, flags, out_data, out_size);
}
