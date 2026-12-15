#ifndef QUIREWISE_IMAGE_AV1_TILE_PRIVATE_H
#define QUIREWISE_IMAGE_AV1_TILE_PRIVATE_H

/* Shared AV1 tile decoder state and contracts between the tile core,
 * residual/palette reader and loop-restoration applier. Not public API. */

#include "av1_internal.h"
#include "av1_scan_tables.h"
#include "av1_mv.h"

#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_AV1_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_AV1_LOCAL
#endif

#define QWAV1_COEFF_CONTEXT_BITS 3
#define QWAV1_COEFF_CONTEXT_MASK ((1 << QWAV1_COEFF_CONTEXT_BITS) - 1)
#define QWAV1_COEFF_BASE_RANGE 12
#define QWAV1_MAX_BASE_BR_RANGE (QWAV1_COEFF_BASE_RANGE + 2 + 1)
#define QWAV1_TX_PAD_HOR 4
#define QWAV1_TX_PAD_2D ((32 + QWAV1_TX_PAD_HOR) * (32 + 4) + 16)

#define QWAV1_MIN(a, b) ((a) < (b) ? (a) : (b))
#define QWAV1_MAX(a, b) ((a) > (b) ? (a) : (b))

#define QWAV1_SGRPROJ_PARAMS_BITS 4
#define QWAV1_SGRPROJ_PARAMS (1 << QWAV1_SGRPROJ_PARAMS_BITS)
#define QWAV1_SGRPRJ_BITS 7
#define QWAV1_SGRPRJ_MIN0 (-(1 << QWAV1_SGRPRJ_BITS) * 3 / 4)
#define QWAV1_SGRPRJ_MAX0 (QWAV1_SGRPRJ_MIN0 + (1 << QWAV1_SGRPRJ_BITS) - 1)
#define QWAV1_SGRPRJ_MIN1 (-(1 << QWAV1_SGRPRJ_BITS) / 4)
#define QWAV1_SGRPRJ_MAX1 (QWAV1_SGRPRJ_MIN1 + (1 << QWAV1_SGRPRJ_BITS) - 1)
#define QWAV1_SGRPRJ_SUBEXP_K 4

extern const int qwav1_txb_bhl_tab[QWAV1_TX_SIZES_ALL];
extern const int qwav1_txb_wide_tab[QWAV1_TX_SIZES_ALL];
extern const int qwav1_txb_high_tab[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_scale_tab[QWAV1_TX_SIZES_ALL];
extern const int qwav1_num_ext_tx_set[EXT_TX_SET_TYPES];
extern const int qwav1_ext_tx_inv[EXT_TX_SET_TYPES][QWAV1_TX_TYPES];
extern const int qwav1_tx_type_class[QWAV1_TX_TYPES];
extern const int qwav1_bsize_max_depth[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_bsize_tx_cat[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_kskip[5][5];
extern const int qwav1_kdc_sign[4 * 16 + 1];
extern const int qwav1_nz1d_offset[32];

QW_AV1_LOCAL QwAv1BlockInfo *av1_block_at(QwAv1DecoderState *state, int row, int col);
QW_AV1_LOCAL int av1_avail_up(const QwAv1DecoderState *state, int row);
QW_AV1_LOCAL int av1_avail_left(const QwAv1DecoderState *state, int col);
QW_AV1_LOCAL int av1_tx_size_entropy_ctx(int tx_size);
QW_AV1_LOCAL int av1_padded_index(int index, int bhl);
QW_AV1_LOCAL int av1_clip3(int value);
QW_AV1_LOCAL int av1_ext_tx_set_type(int tx_size, int is_inter, int reduced);
QW_AV1_LOCAL int av1_get_ext_tx_set(int tx_size, int is_inter, int reduced);
QW_AV1_LOCAL int av1_tx_size_from_mode(int bsize, int tx_mode);
QW_AV1_LOCAL int av1_partition_context(const QwAv1DecoderState *state, int row, int col, int bsize);
QW_AV1_LOCAL int av1_partition_cdf_length(int bsize);
QW_AV1_LOCAL void av1_gather_horz(uint16_t out[3], const uint16_t *in, int bsize);
QW_AV1_LOCAL void av1_gather_vert(uint16_t out[3], const uint16_t *in, int bsize);
QW_AV1_LOCAL void av1_read_lr_units(QwAv1DecoderState *st, int row, int col, int bsize);
QW_AV1_LOCAL int av1_read_partition(QwAv1DecoderState *state, int row, int col, int has_rows, int has_cols, int bsize);
QW_AV1_LOCAL void av1_set_txfm_context(QwAv1DecoderState *state, int row, int col, int bsize, int tx_size, int skip);
QW_AV1_LOCAL int av1_read_tx_size(QwAv1DecoderState *state, int row, int col, int bsize, int skip);
QW_AV1_LOCAL int av1_get_qindex_for_segment(const QwAv1DecoderState *state, int segment);
QW_AV1_LOCAL int av1_read_coeffs_txb(QwAv1DecoderState *state, int plane, int blk_row, int blk_col, int tx_size, int plane_bsize, int above_col, int left_row, int segment, int intra_mode, int *out_cul_level);
QW_AV1_LOCAL void av1_set_entropy_contexts(QwAv1DecoderState *state, int plane, int tx_size, int cul_level, int col, int row);
QW_AV1_LOCAL void av1_reset_entropy_context(QwAv1DecoderState *state, int row, int col, int bsize, int is_chroma_ref);
QW_AV1_LOCAL void av1_read_palette_colors_y(QwAv1DecoderState *state, int row, int col, uint16_t *colors, int n, int bd);
QW_AV1_LOCAL void av1_read_palette_colors_uv(QwAv1DecoderState *state, int row, int col, uint16_t *colors, int n, int bd);
QW_AV1_LOCAL void av1_decode_palette_tokens(QwAv1DecoderState *state, QwAv1BlockInfo *info, int row, int col, int plane, uint8_t *map, int w, int h, int bd);
QW_AV1_LOCAL void av1_palette_predict(QwAv1DecoderState *state, QwAv1BlockInfo *info, int row, int col, int bsize, const uint8_t *map_y, int stride_y, const uint8_t *map_uv, int stride_uv);
QW_AV1_LOCAL void av1_lr_apply(QwAv1DecoderState *state);

#endif /* QUIREWISE_IMAGE_AV1_TILE_PRIVATE_H */
