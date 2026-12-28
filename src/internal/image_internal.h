#ifndef QUIREWISE_IMAGE_IMAGE_INTERNAL_H
#define QUIREWISE_IMAGE_IMAGE_INTERNAL_H

#include "quirewise/types/page.h"
#include "quirewise/types/status.h"
#include "../core/architecture_metadata.h"
#include "../core/byte_utils.h"
#include "../core/page_document.h"

#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

enum {
    QW_ICON_CONTAINER_ICO = 1,
    QW_ICON_CONTAINER_CUR = 2
};

#define QWIMAGE_MAX_DIMENSION QW_INPUT_RESOURCE_MAX_IMAGE_DIMENSION
#define QWIMAGE_MAX_DECODED_PIXELS QW_INPUT_RESOURCE_MAX_DECODED_PIXELS

int qwimage_raw_probe(const void *data, size_t size);
int qwimage_raw_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_xcf_probe(const void *data, size_t size);
int qwimage_xcf_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_bmp_probe(const void *data, size_t size);
int qwimage_bmp_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_tga_probe(const void *data, size_t size);
int qwimage_tga_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_pic_probe(const void *data, size_t size);
int qwimage_pic_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_gif_probe(const void *data, size_t size);
int qwimage_gif_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_gif_frame_count(const uint8_t *data, size_t size, size_t *out_count);
int qwimage_gif_decode_frame(const void *data, size_t size, size_t frame_index,
                             QwPageImage *out_page);
int qwimage_gif_timing(const uint8_t *data, size_t size, size_t frame_index,
                       uint32_t *out_delay_ms, uint32_t *out_loop_count,
                       int *out_has_loop);
int qwimage_gif_info(const uint8_t *data, size_t size, size_t *out_frame_count,
                     uint32_t *out_loop_count, int *out_has_loop,
                     int *out_has_transparency);
int qwimage_gif_frame_rect(const uint8_t *data, size_t size,
                           size_t frame_index, uint32_t *out_left,
                           uint32_t *out_top, uint32_t *out_width,
                           uint32_t *out_height);
int qwimage_apng_timing(const uint8_t *data, size_t size, size_t frame_index,
                        uint32_t *out_delay_ms, uint32_t *out_loop_count,
                        int *out_has_loop);
int qwimage_psd_probe(const void *data, size_t size);
int qwimage_psd_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_hdr_probe(const void *data, size_t size);
int qwimage_hdr_decode_page(const void *data, size_t size, QwPageImage *out_page);

static inline int qwimage_dimensions_within_limits(uint32_t width,
                                                    uint32_t height)
{
    return width != 0u && height != 0u &&
           width <= QWIMAGE_MAX_DIMENSION &&
           height <= QWIMAGE_MAX_DIMENSION &&
           (size_t)width <= QWIMAGE_MAX_DECODED_PIXELS / (size_t)height;
}

int qwimage_decode_page(const void *data,
                         size_t size,
                         QwPageImage *out_page);
void qwimage_release_page(QwPageImage *page);

/* Shared lifecycle for writers that consume exactly one page image.  The
 * provider-owned page is released after every acquire, including failed
 * acquires; encoded page payloads can optionally be decoded into a temporary
 * RGB/gray image before the format-specific writer runs. */
typedef struct QwImageWriterPage {
    QwPageImage page;
    QwPageImage decoded;
    const QwPageImage *source;
    int acquired;
    int decoded_owned;
} QwImageWriterPage;

static inline int qwimage_writer_acquire(const QwPageDocument *document,
                                          int decode_encoded,
                                          QwImageWriterPage *state)
{
    int rc;
    if (!document || !state) return QW_STATUS_ERR_INVALID_ARGUMENT;
    state->page = (QwPageImage){0};
    state->decoded = (QwPageImage){0};
    state->source = &state->page;
    state->acquired = 0;
    state->decoded_owned = 0;
    if (document->kind != QW_DOCUMENT_PAGE_SOURCE ||
        document->page_count != 1u || !document->acquire_page) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    rc = qwimage_page_document_acquire(document, 0u, &state->page);
    state->acquired = 1;
    if (rc != QW_STATUS_OK || !decode_encoded ||
        state->page.kind == QW_PAGE_IMAGE_GRAY8 ||
        state->page.kind == QW_PAGE_IMAGE_RGB24) {
        return rc;
    }
    rc = qwimage_decode_page(state->page.data, state->page.size,
                              &state->decoded);
    if (rc == QW_STATUS_OK) {
        state->source = &state->decoded;
        state->decoded_owned = 1;
    }
    return rc;
}

static inline void qwimage_writer_release(const QwPageDocument *document,
                                           QwImageWriterPage *state)
{
    if (!state) return;
    if (state->decoded_owned) qwimage_release_page(&state->decoded);
    if (state->acquired && document && document->release_page) {
        qwimage_page_document_release(document, &state->page);
    }
    state->source = NULL;
    state->acquired = 0;
    state->decoded_owned = 0;
}

static inline int qwimage_stream_write(FILE *stream,
                                        const void *data,
                                        size_t size,
                                        size_t max_output_bytes,
                                        size_t *written)
{
    if (!stream || !written || (size && !data) || size > SIZE_MAX - *written) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (max_output_bytes &&
        (*written > max_output_bytes || size > max_output_bytes - *written)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (size && fwrite(data, 1u, size, stream) != size) return QW_STATUS_ERR_IO;
    *written += size;
    return QW_STATUS_OK;
}

int qwimage_qoi_probe(const void *data, size_t size);
int qwimage_qoi_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_qoi_encode_page(const QwPageImage *page,
                       uint8_t **out_data,
                       size_t *out_size);
int qwimage_wbmp_probe(const void *data, size_t size);
int qwimage_wbmp_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_wbmp_encode_page(const QwPageImage *page,
                        uint8_t **out_data,
                        size_t *out_size);
int qwimage_pnm_probe(const void *data, size_t size);
int qwimage_pam_probe(const void *data, size_t size);
int qwimage_pnm_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_pnm_encode_page(const QwPageImage *page, int pam,
                       uint8_t **out_data, size_t *out_size);
int qwimage_xbm_probe(const void *data, size_t size);
int qwimage_xbm_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_xbm_encode_page(const QwPageImage *page,
                       uint8_t **out_data, size_t *out_size);
int qwimage_pcx_probe(const void *data, size_t size);
int qwimage_pcx_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_pcx_encode_page(const QwPageImage *page,
                       uint8_t **out_data, size_t *out_size);
int qwimage_tga_encode_page(const QwPageImage *page,
                       uint8_t **out_data, size_t *out_size);
int qwimage_pfm_probe(const void *data, size_t size);
int qwimage_pfm_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_icns_probe(const void *data, size_t size);
int qwimage_icns_page_count(const void *data, size_t size, size_t *out_count);
int qwimage_icns_decode_page(const void *data, size_t size, size_t page_index,
                        QwPageImage *out_page);
int qwimage_dds_probe(const void *data, size_t size);
int qwimage_dds_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_xpm_probe(const void *data, size_t size);
int qwimage_xpm_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_sgi_probe(const void *data, size_t size);
int qwimage_sgi_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_ras_probe(const void *data, size_t size);
int qwimage_ras_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_dcm_probe(const void *data, size_t size);
int qwimage_dcm_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_dcm_frame_count(const uint8_t *data, size_t size, size_t *out_count);
int qwimage_dcm_decode_frame(const void *data, size_t size, size_t index,
                             QwPageImage *out_page);

int qwimage_psb_probe(const void *data, size_t size);
int qwimage_psb_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_miff_probe(const void *data, size_t size);
int qwimage_miff_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_mng_probe(const void *data, size_t size);
int qwimage_jng_probe(const void *data, size_t size);
int qwimage_fl32_probe(const void *data, size_t size);
int qwimage_fl32_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);

int qwimage_pict_probe(const void *data, size_t size);
int qwimage_pict_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);

int qwimage_art_probe(const void *data, size_t size);
int qwimage_art_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

int qwimage_sf3_probe(const void *data, size_t size);
int qwimage_sf3_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

int qwimage_vips_probe(const void *data, size_t size);
int qwimage_vips_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);

int qwimage_pdb_probe(const void *data, size_t size);
int qwimage_pdb_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_psd_layer_count(const void *data, size_t size);
int qwimage_psd_decode_layer(const void *data, size_t size, size_t index,
                             QwPageImage *out_page);
int qwimage_psd_decode_channel(const void *data, size_t size, size_t offset,
                               size_t length, uint32_t width, uint32_t height,
                               uint8_t *out);
int qwimage_psd_layer_channel(const void *data, size_t size, size_t layer,
                               size_t channel, int16_t *channel_id,
                               uint32_t *byte_length, size_t *data_offset);
int qwimage_psd_layer_bounds(const void *data, size_t size, size_t index,
                             int32_t *top, int32_t *left, int32_t *bottom,
                             int32_t *right, uint16_t *channels);
int qwimage_cineon_probe(const void *data, size_t size);
int qwimage_cineon_decode_page(const void *data, size_t size,
                               QwPageImage *out_page);
int qwimage_ipl_probe(const void *data, size_t size);
int qwimage_ipl_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_pgx_probe(const void *data, size_t size);
int qwimage_pgx_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

int qwimage_xv_probe(const void *data, size_t size);
int qwimage_xv_decode_page(const void *data, size_t size,
                           QwPageImage *out_page);

int qwimage_wpg_probe(const void *data, size_t size);
int qwimage_wpg_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

int qwimage_aai_probe(const void *data, size_t size);
int qwimage_aai_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

int qwimage_apng_probe(const void *data, size_t size);
int qwimage_apng_frame_count(const uint8_t *data, size_t size,
                             size_t *out_count);
int qwimage_apng_decode_frame(const void *data, size_t size, size_t index,
                              QwPageImage *out_page);

int qwimage_dcx_probe(const void *data, size_t size);
int qwimage_dcx_page_count(const uint8_t *data, size_t size,
                           size_t *out_count);
int qwimage_dcx_decode_page(const void *data, size_t size, size_t page_index,
                            QwPageImage *out_page);

int qwimage_farbfeld_probe(const void *data, size_t size);
int qwimage_farbfeld_decode_page(const void *data, size_t size,
                                 QwPageImage *out_page);

int qwimage_fits_probe(const void *data, size_t size);
int qwimage_cals_probe(const void *data, size_t size);
int qwimage_vicar_probe(const void *data, size_t size);
int qwimage_dpx_probe(const void *data, size_t size);
int qwimage_avs_probe(const void *data, size_t size);
int qwimage_avs_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_mtv_probe(const void *data, size_t size);
int qwimage_dib_probe(const void *data, size_t size);
int qwimage_palm_probe(const void *data, size_t size);
int qwimage_xwd_probe(const void *data, size_t size);
int qwimage_sixel_probe(const void *data, size_t size);
int qwimage_viff_probe(const void *data, size_t size);
int qwimage_otb_probe(const void *data, size_t size);
int qwimage_mat_probe(const void *data, size_t size);
int qwimage_txt_probe(const void *data, size_t size);
int qwimage_txt_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_sixel_decode_page(const void *data, size_t size,
                              QwPageImage *out_page);
int qwimage_viff_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);
int qwimage_otb_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_mat_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_xwd_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_palm_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);
int qwimage_dib_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_mtv_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_dpx_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_vicar_decode_page(const void *data, size_t size,
                              QwPageImage *out_page);
int qwimage_cals_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);
int qwimage_fits_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);
int qwimage_jng_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_mng_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_apng_probe(const void *data, size_t size);
int qwimage_exr_piz_decompress(const uint8_t *source,
                               size_t source_size,
                               uint8_t *destination, size_t width,
                               size_t lines, size_t channel_count,
                               size_t sample_bytes);
typedef struct QwExrDwaChannel {
    const char *name;
    uint32_t type; /* 1 = HALF, 2 = FLOAT */
    uint8_t p_linear;
} QwExrDwaChannel;
int qwimage_exr_dwa_decompress(const uint8_t *source,
                               size_t source_size,
                               uint8_t *destination,
                               size_t destination_size,
                               uint32_t width,
                               uint32_t lines,
                               const QwExrDwaChannel *channels,
                               size_t channel_count);
int qwimage_exr_probe(const void *data, size_t size);
int qwimage_exr_decode_page(const void *data, size_t size, QwPageImage *out_page);
int qwimage_ico_probe(const void *data, size_t size);
int qwimage_cur_probe(const void *data, size_t size);
int qwimage_icon_page_count(const void *data, size_t size, int kind,
                       size_t *out_count);
int qwimage_icon_decode_page(const void *data, size_t size, int kind,
                        size_t page_index, QwPageImage *out_page);
int qwimage_icon_decode_best(const void *data, size_t size, int kind,
                        QwPageImage *out_page);
int qwimage_icon_encode_page(const QwPageImage *page, int kind,
                        uint8_t **out_data, size_t *out_size);

/* M6-3 enabler: cooperative cancellation + composition accounting for the
 * current public decode call.  The context is thread-local and installed by
 * qwimage_pixels_decode_ex / qwimage_pixels_decode_frame_ex around the
 * codec call, so codec/compose loops can poll without changing any public
 * signature.  Outside a decode call (or with no cancel hook) poll returns 0. */
int qwimage_decode_cancel_poll(void);

/* M7: active browse/decode budget for the current thread's codec call.
 * qwimage_pixels_decode_ex() pushes its resolved budget around the codec
 * dispatch so package adapters (PNG first) can apply the caller's decoded
 * pixel/byte allowance instead of a codec-default edit cap.  Returns 1 when
 * a budget is active; any output pointer may be NULL. */
int qwimage_decode_budget_get(size_t *max_width, size_t *max_height,
                              size_t *max_pixels, size_t *max_decoded_bytes);
void qwimage_decode_accounting_reset(void);
void qwimage_decode_accounting_composed(void);
uint64_t qwimage_decode_accounting_composed_count(void);

#endif
