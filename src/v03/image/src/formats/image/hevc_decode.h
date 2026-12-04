/* HEVC intra CTU syntax decoding (work in progress).
 * Currently: SAO parameters, CU quadtree, intra part modes and luma/chroma
 * intra prediction mode syntax (CABAC). Transform tree and residual
 * decoding are not implemented yet. */
#ifndef QWIMAGE_FORMATS_IMAGE_HEVC_DECODE_H
#define QWIMAGE_FORMATS_IMAGE_HEVC_DECODE_H

#include <stddef.h>
#include <stdint.h>

#include "hevc_cabac.h"
#include "hevc_contexts.h"
#include "hevc_decoder.h"

typedef struct QwHevcSaoInfo {
    uint32_t type_idx[3];
    int offset[3][4];
    int band_position[3];
    int eo_class[3];
    int merge_left;
    int merge_up;
} QwHevcSaoInfo;

typedef struct QwHevcDecoder {
    const QwHevcSps *sps;
    const QwHevcPps *pps;
    QwHevcCabac cab;
    QwHevcContexts ctx;
    int slice_type;
    int slice_qp;
    int cu_qp;
    int last_qpy;
    int qg_x, qg_y;
    int cur_cu_log2;
    int qg_pred;
    uint8_t *qp_grid;
    int qp_stride;
    uint8_t *qpy_cu;
    int qpy_stride;
    int sao_luma;
    int sao_chroma;
    uint8_t *ct_depth;
    int depth_stride;
    uint8_t *intra_mode;
    QwHevcSaoInfo *sao_map;
    int sao_stride;
    uint8_t *chroma_mode;
    int mode_stride;
    int coeffs[32 * 32];
    int num_coeffs;
    int probe_done;
    int cu_qp_delta_coded;
    int end_of_slice;
    void *recon;
    int trace;
} QwHevcDecoder;

void qwhevc_decoder_init(QwHevcDecoder *dec, const QwHevcSps *sps,
                         const QwHevcPps *pps, const uint8_t *cabac_data,
                         size_t cabac_size, int slice_type, int slice_qp,
                         int sao_luma, int sao_chroma, int trace);
void qwhevc_decoder_free(QwHevcDecoder *dec);

/* Decodes the syntax of one coding tree unit (SAO + quadtree + CU modes). */
int qwhevc_decode_ctu(QwHevcDecoder *dec, int ctb_x, int ctb_y);
void qwhevc_decoder_start_substream(QwHevcDecoder *dec, const uint8_t *data,
                                    size_t size, const QwHevcContexts *ctx_in);

struct QwHevcRecon;
void qwhevc_recon_tu_int(struct QwHevcRecon *r, int x0, int y0, int log2_size, int c_idx,
                         int qp, const int16_t *values, const int *positions, int n);

#endif
