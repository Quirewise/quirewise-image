#ifndef QUIREWISE_IMAGE_AV1_INTERNAL_H
#define QUIREWISE_IMAGE_AV1_INTERNAL_H

#include "av1_decoder.h"
#include "av1_common.h"
#include "av1_mv.h"
#include "av1_tables.h"
#include "codec_bits.h"

#include <stdint.h>

typedef struct QwAv1Plane {
    uint16_t *data;
    int width;
    int height;
    int stride;
} QwAv1Plane;

typedef struct QwAv1Image {
    QwAv1Plane planes[3];
    int width;
    int height;
    int bit_depth;
    int num_planes;
    int subsampling_x;
    int subsampling_y;
    int full_range;
    int matrix_coefficients;
    int color_primaries;
    int transfer_characteristics;
} QwAv1Image;

void qwav1_image_free(QwAv1Image *image);

typedef struct QwAv1RestorationUnit {
    uint8_t type; /* 0 = none, 1 = wiener, 2 = sgrproj */
    int16_t vfilter[7];
    int16_t hfilter[7];
    uint8_t ep;
    int8_t xqd[2];
} QwAv1RestorationUnit;

typedef struct QwAv1DecoderState {
    const QwAv1SequenceHeader *seq;
    const QwAv1FrameHeader *frame;
    QwAv1CdfContext cdf;
    QwAv1NmvContext ndvc;
    QwRangeDecoder range;
    int mi_cols;
    int mi_rows;
    int mi_cols_pad;
    int mi_rows_pad;
    int mi_stride;
    QwAv1BlockInfo *mi;
    uint8_t *above_partition;
    uint8_t left_partition[QWAV1_MAX_MIB_SIZE];
    uint8_t *above_txfm;
    uint8_t *left_txfm;
    uint8_t *above_entropy[3];
    uint8_t *lf_tx[3];
    int8_t *cdef_idx;
    uint8_t *left_entropy[3];
    QwAv1Image image;
    int num_planes;
    int bit_depth;
    int base_qindex;
    int current_qindex;
    int q_ctx;
    int seg_qindex[QWAV1_MAX_SEGMENTS];
    int seg_lossless[QWAV1_MAX_SEGMENTS];
    int seg_dequant[3][QWAV1_MAX_SEGMENTS][2];
    int delta_lf[4];
    int delta_lf_from_base;
    int sb_size4;
    int tile_mi_col_start;
    int tile_mi_col_end;
    int tile_mi_row_start;
    int tile_mi_row_end;
    int cdef_transmitted[4];
    int error;
    unsigned blocks_decoded;
    unsigned tx_blocks;
    unsigned tx_by_plane[3];
    unsigned nonzero_tx;
    unsigned max_eob;
    /* scratch for one transform block */
    int32_t coeffs[QWAV1_MAX_TX_SIZE * QWAV1_MAX_TX_SIZE];
    int eob;
    int tx_type;
    /* Loop restoration (per-plane unit grids). */
    QwAv1RestorationUnit *rest_unit[3];
    int rest_unit_size[3];
    int rest_units_x[3];
    int rest_units_y[3];
    int16_t rest_ref_vfilter[3][7];
    int16_t rest_ref_hfilter[3][7];
    int8_t rest_ref_xqd[3][2];
    uint16_t *pre_cdef[3];
    uint16_t *deblock[3];
    int deblock_stride[3];
} QwAv1DecoderState;

/* Implemented in av1_predict.c and av1_transform.c. */
void qwav1_predict_intra_block(QwAv1DecoderState *state, int plane, int x,
                               int y, int w, int h, int mode, int angle_delta,
                               int use_filter_intra, int filter_intra_mode,
                               int cfl_alpha, int cfl_dc, int have_above_right,
                               int have_below_left, int filter_type);
void qwav1_inverse_transform_add(QwAv1DecoderState *state, int plane, int x,
                                 int y, int tx_size, int tx_type);
void qwav1_inverse_transform_add_2d(QwAv1DecoderState *state, int plane, int x,
                                    int y, int tx_size, int tx_type);

int qwav1_decode_image(const void *data, size_t size, QwAv1Image *out_image);
void qwav1_loop_filter(QwAv1DecoderState *state);
void qwav1_cdef_apply(QwAv1DecoderState *state);
void qwav1_cdef_direction(const uint16_t *data, int stride, int bd, int *y_dir, int *variance);

#endif
