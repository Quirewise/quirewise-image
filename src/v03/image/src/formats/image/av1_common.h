#ifndef QUIREWISE_IMAGE_AV1_COMMON_H
#define QUIREWISE_IMAGE_AV1_COMMON_H

/* Shared AV1 enumerations, constants and size lookup tables.  The numeric
 * values match the AV1 specification and the reference decoder so that the
 * generated constant tables and the decoded bitstream indices agree. */

#include <stddef.h>
#include <stdint.h>

#define QWAV1_BLOCK_SIZES_ALL 22
#define QWAV1_BLOCK_SIZES 16
#define QWAV1_SQR_BLOCK_SIZES 6
#define QWAV1_TX_SIZES 5
#define QWAV1_TX_SIZES_ALL 19
#define QWAV1_TX_TYPES 16
#define QWAV1_EXT_PARTITION_TYPES 10
#define QWAV1_PLANE_PAD 8
#define QWAV1_MI_SIZE 4
#define QWAV1_MI_SIZE_LOG2 2
#define QWAV1_MAX_SB_SIZE_LOG2 7
#define QWAV1_MAX_MIB_SIZE 32
#define QWAV1_MAX_MIB_MASK 31
#define QWAV1_MAX_TX_SIZE 64
#define QWAV1_MAX_SEGMENTS 8
#define QWAV1_PARTITION_PLOFFSET 4
#define QWAV1_PARTITION_CONTEXTS 21
#define QWAV1_TXFM_PARTITION_CONTEXTS 21
#define QWAV1_MAX_ANGLE_DELTA 3
#define QWAV1_DIRECTIONAL_MODES 8
#define QWAV1_SKIP_CONTEXTS 3
#define QWAV1_BLOCK_8X8 3

enum {
    BLOCK_4X4,
    BLOCK_4X8,
    BLOCK_8X4,
    BLOCK_8X8,
    BLOCK_8X16,
    BLOCK_16X8,
    BLOCK_16X16,
    BLOCK_16X32,
    BLOCK_32X16,
    BLOCK_32X32,
    BLOCK_32X64,
    BLOCK_64X32,
    BLOCK_64X64,
    BLOCK_64X128,
    BLOCK_128X64,
    BLOCK_128X128,
    BLOCK_4X16,
    BLOCK_16X4,
    BLOCK_8X32,
    BLOCK_32X8,
    BLOCK_16X64,
    BLOCK_64X16,
    BLOCK_SIZES_ALL,
    BLOCK_SIZES = BLOCK_4X16,
    BLOCK_INVALID = 255
};

enum {
    PARTITION_NONE,
    PARTITION_HORZ,
    PARTITION_VERT,
    PARTITION_SPLIT,
    PARTITION_HORZ_A,
    PARTITION_HORZ_B,
    PARTITION_VERT_A,
    PARTITION_VERT_B,
    PARTITION_HORZ_4,
    PARTITION_VERT_4,
    EXT_PARTITION_TYPES,
    PARTITION_TYPES = PARTITION_SPLIT + 1
};

enum {
    TX_4X4,
    TX_8X8,
    TX_16X16,
    TX_32X32,
    TX_64X64,
    TX_4X8,
    TX_8X4,
    TX_8X16,
    TX_16X8,
    TX_16X32,
    TX_32X16,
    TX_32X64,
    TX_64X32,
    TX_4X16,
    TX_16X4,
    TX_8X32,
    TX_32X8,
    TX_16X64,
    TX_64X16,
    TX_SIZES_ALL,
    TX_SIZES = TX_4X8,
    TX_INVALID = 255
};

enum {
    DCT_DCT,
    ADST_DCT,
    DCT_ADST,
    ADST_ADST,
    FLIPADST_DCT,
    DCT_FLIPADST,
    FLIPADST_FLIPADST,
    ADST_FLIPADST,
    FLIPADST_ADST,
    IDTX,
    V_DCT,
    H_DCT,
    V_ADST,
    H_ADST,
    V_FLIPADST,
    H_FLIPADST,
    TX_TYPES,
    TX_TYPE_INVALID = 255
};

enum {
    DCT_1D,
    ADST_1D,
    FLIPADST_1D,
    IDTX_1D,
    TX_TYPES_1D
};

enum {
    DC_PRED,
    V_PRED,
    H_PRED,
    D45_PRED,
    D135_PRED,
    D113_PRED,
    D157_PRED,
    D203_PRED,
    D67_PRED,
    SMOOTH_PRED,
    SMOOTH_V_PRED,
    SMOOTH_H_PRED,
    PAETH_PRED,
    INTRA_MODES = PAETH_PRED + 1
};

enum {
    UV_DC_PRED,
    UV_V_PRED,
    UV_H_PRED,
    UV_D45_PRED,
    UV_D135_PRED,
    UV_D113_PRED,
    UV_D157_PRED,
    UV_D203_PRED,
    UV_D67_PRED,
    UV_SMOOTH_PRED,
    UV_SMOOTH_V_PRED,
    UV_SMOOTH_H_PRED,
    UV_PAETH_PRED,
    UV_CFL_PRED,
    UV_INTRA_MODES
};

enum {
    TX_MODE_ONLY_4X4,
    TX_MODE_LARGEST,
    TX_MODE_SELECT,
    TX_MODES
};

enum {
    FILTER_DC_PRED,
    FILTER_V_PRED,
    FILTER_H_PRED,
    FILTER_D157_PRED,
    FILTER_PAETH_PRED,
    FILTER_INTRA_MODES
};

enum {
    RESTORE_NONE,
    RESTORE_WIENER,
    RESTORE_SGRPROJ,
    RESTORE_SWITCHABLE,
    RESTORE_SWITCHABLE_TYPES = RESTORE_SWITCHABLE
};

enum { PLANE_TYPE_Y, PLANE_TYPE_UV, PLANE_TYPES };

enum { CFL_SIGN_ZERO, CFL_SIGN_NEG, CFL_SIGN_POS, CFL_SIGNS };
enum { CFL_DISALLOWED, CFL_ALLOWED, CFL_ALLOWED_TYPES };

enum {
    SEG_LVL_ALT_Q,
    SEG_LVL_ALT_LF_Y_V,
    SEG_LVL_ALT_LF_Y_H,
    SEG_LVL_ALT_LF_U,
    SEG_LVL_ALT_LF_V,
    SEG_LVL_REF_FRAME,
    SEG_LVL_SKIP,
    SEG_LVL_GLOBALMV,
    SEG_LVL_MAX
};

enum {
    EXT_TX_SET_DCTONLY,
    EXT_TX_SET_DCT_IDTX,
    EXT_TX_SET_DTT4_IDTX,
    EXT_TX_SET_DTT4_IDTX_1DDCT,
    EXT_TX_SET_DTT9_IDTX_1DDCT,
    EXT_TX_SET_ALL16,
    EXT_TX_SET_TYPES
};

typedef struct QwAv1BlockInfo {
    uint8_t coded;
    uint8_t bsize;
    uint8_t mode;
    uint8_t uv_mode;
    uint8_t skip;
    uint8_t segment_id;
    uint8_t tx_size;
    uint8_t use_filter_intra;
    uint8_t filter_intra_mode;
    uint8_t palette_size[2];
    uint16_t palette_colors[24];
    int8_t cdef_strength;
    int16_t qindex;
    int8_t angle_delta[PLANE_TYPES];
    int8_t cfl_alpha_signs;
    uint8_t cfl_alpha_idx;
    uint8_t use_intrabc;
    int16_t dv_row;
    int16_t dv_col;
} QwAv1BlockInfo;

extern const int qwav1_mi_size_wide_log2[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_mi_size_high_log2[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_mi_size_wide[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_mi_size_high[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_block_size_wide[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_block_size_high[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_size_group_lookup[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_num_pels_log2_lookup[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_subsize_lookup[QWAV1_EXT_PARTITION_TYPES]
                                     [QWAV1_SQR_BLOCK_SIZES];
extern const int qwav1_max_txsize_lookup[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_max_txsize_rect_lookup[QWAV1_BLOCK_SIZES_ALL];
extern const int qwav1_vtx_tab[QWAV1_TX_TYPES];
extern const int qwav1_htx_tab[QWAV1_TX_TYPES];
extern const int qwav1_sub_tx_size_map[QWAV1_TX_SIZES_ALL];
extern const int qwav1_txsize_horz_map[QWAV1_TX_SIZES_ALL];
extern const int qwav1_txsize_vert_map[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_wide[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_high[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_wide_unit[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_high_unit[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_wide_log2[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_wide_unit_log2[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_high_log2[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_high_unit_log2[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_size_2d[QWAV1_TX_SIZES_ALL + 1];
extern const int qwav1_txsize_to_bsize[QWAV1_TX_SIZES_ALL];
extern const int qwav1_txsize_sqr_map[QWAV1_TX_SIZES_ALL];
extern const int qwav1_txsize_sqr_up_map[QWAV1_TX_SIZES_ALL];
extern const int qwav1_txsize_log2_minus4[QWAV1_TX_SIZES_ALL];
extern const int qwav1_tx_mode_to_biggest_tx_size[TX_MODES];
extern const int qwav1_ss_size_lookup[QWAV1_BLOCK_SIZES_ALL][2][2];
extern const int qwav1_intra_mode_context[INTRA_MODES];

static inline int qwav1_mi_wide(int bsize)
{
    return qwav1_mi_size_wide[bsize];
}

static inline int qwav1_mi_high(int bsize)
{
    return qwav1_mi_size_high[bsize];
}

static inline int qwav1_block_wide(int bsize)
{
    return qwav1_block_size_wide[bsize];
}

static inline int qwav1_block_high(int bsize)
{
    return qwav1_block_size_high[bsize];
}

static inline int qwav1_get_plane_block_size(int bsize, int subsampling_x,
                                             int subsampling_y)
{
    return qwav1_ss_size_lookup[bsize][subsampling_x ? 1 : 0]
                               [subsampling_y ? 1 : 0];
}

static inline int qwav1_is_chroma_reference(int mi_row, int mi_col, int bsize,
                                            int subsampling_x,
                                            int subsampling_y)
{
    int bw = qwav1_mi_size_wide[bsize];
    int bh = qwav1_mi_size_high[bsize];
    return ((mi_row & 1) || !(bh & 1) || !subsampling_y) &&
           ((mi_col & 1) || !(bw & 1) || !subsampling_x);
}

static inline int qwav1_is_directional_mode(int mode)
{
    return mode >= V_PRED && mode <= D67_PRED;
}

static inline int qwav1_is_uv_directional_mode(int mode)
{
    return mode >= UV_V_PRED && mode <= UV_D67_PRED;
}

static inline int qwav1_use_angle_delta(int bsize)
{
    return bsize >= BLOCK_8X8;
}

static inline int qwav1_allow_palette(int allow_screen_content_tools,
                                      int bsize)
{
    return allow_screen_content_tools && bsize >= BLOCK_8X8 &&
           qwav1_block_size_wide[bsize] <= 64 &&
           qwav1_block_size_high[bsize] <= 64;
}

#endif
