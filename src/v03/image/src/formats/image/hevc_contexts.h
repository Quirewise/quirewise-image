/* HEVC intra context models (ITU-T H.265 clause 9.3.2.2). */
#ifndef QWIMAGE_FORMATS_IMAGE_HEVC_CONTEXTS_H
#define QWIMAGE_FORMATS_IMAGE_HEVC_CONTEXTS_H

#include <stdint.h>

typedef struct QwHevcContexts {
    uint8_t split_cu[3];
    uint8_t sao_merge;
    uint8_t sao_type;
    uint8_t part_mode; /* intra part_mode context */
    uint8_t prev_intra;
    uint8_t intra_chroma;
    uint8_t cu_qp_delta_abs[2];
    uint8_t transquant_bypass;
    uint8_t transform_skip[2];
    uint8_t cbf_luma[2];
    uint8_t cbf_chroma[4];
    uint8_t split_tx[3];
    uint8_t rqt_root_cbf;
    uint8_t last_sig_x[18];
    uint8_t last_sig_y[18];
    uint8_t csbf[4];
    uint8_t sig_coeff[44];
    uint8_t greater1[24];
    uint8_t greater2[6];
} QwHevcContexts;

/* slice_type: 0 = B, 1 = P, 2 = I (H.265 initType equals this value). */
void qwhevc_contexts_init(QwHevcContexts *ctx, int slice_type, int slice_qp);

#endif
