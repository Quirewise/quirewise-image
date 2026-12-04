#include "av1_internal.h"
#include "av1_scan_tables.h"
#include "av1_txb_tables.h"
#include "av1_qm_tables.h"
#include "av1_mv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QWAV1_COEFF_CONTEXT_BITS 3
#define QWAV1_COEFF_CONTEXT_MASK ((1 << QWAV1_COEFF_CONTEXT_BITS) - 1)
#define QWAV1_COEFF_BASE_RANGE 12
#define QWAV1_MAX_BASE_BR_RANGE (QWAV1_COEFF_BASE_RANGE + 2 + 1)
#define QWAV1_TX_PAD_HOR 4
#define QWAV1_TX_PAD_2D ((32 + QWAV1_TX_PAD_HOR) * (32 + 4) + 16)

#define QWAV1_MIN(a, b) ((a) < (b) ? (a) : (b))
#define QWAV1_MAX(a, b) ((a) > (b) ? (a) : (b))

typedef struct QwAv1PartitionContext {
    int above;
    int left;
} QwAv1PartitionContext;

static const QwAv1PartitionContext qwav1_partition_lookup[QWAV1_BLOCK_SIZES_ALL] = {
    {31, 31}, {31, 30}, {30, 31}, {30, 30}, {30, 28}, {28, 30}, {28, 28},
    {28, 24}, {24, 28}, {24, 24}, {24, 16}, {16, 24}, {16, 16}, {16, 0},
    {0, 16}, {0, 0}, {31, 28}, {28, 31}, {30, 24}, {24, 30}, {28, 16},
    {16, 28}
};

static const int qwav1_txb_bhl_tab[QWAV1_TX_SIZES_ALL] = {
    2, 3, 4, 5, 5, 3, 2, 4, 3, 5, 4, 5, 5, 4, 2, 5, 3, 5, 4
};

static const int qwav1_txb_wide_tab[QWAV1_TX_SIZES_ALL] = {
    4, 8, 16, 32, 32, 4, 8, 8, 16, 16, 32, 32, 32, 4, 16, 8, 32, 16, 32
};

static const int qwav1_txb_high_tab[QWAV1_TX_SIZES_ALL] = {
    4, 8, 16, 32, 32, 8, 4, 16, 8, 32, 16, 32, 32, 16, 4, 32, 8, 32, 16
};

static const int qwav1_tx_scale_tab[QWAV1_TX_SIZES_ALL] = {
    0, 0, 0, 1, 2, 0, 0, 0, 0, 1, 1, 2, 2, 0, 0, 0, 0, 1, 1
};

static const int qwav1_adjusted_tx_tab[QWAV1_TX_SIZES_ALL] = {
    TX_4X4, TX_8X8, TX_16X16, TX_32X32, TX_32X32, TX_4X8, TX_8X4,
    TX_8X16, TX_16X8, TX_16X32, TX_32X16, TX_32X32, TX_32X32, TX_4X16,
    TX_16X4, TX_8X32, TX_32X8, TX_16X32, TX_32X16
};

static const int qwav1_ext_tx_set_lookup[2][2][QWAV1_TX_SIZES_ALL] = {
    {{3, 3, 2, 0, 0, 3, 3, 3, 3, 0, 0, 0, 0, 3, 3, 0, 0, 0, 0},
     {5, 5, 4, 1, 0, 5, 5, 5, 5, 1, 1, 0, 0, 5, 5, 1, 1, 0, 0}},
    {{2, 2, 2, 0, 0, 2, 2, 2, 2, 0, 0, 0, 0, 2, 2, 0, 0, 0, 0},
     {1, 1, 1, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0}}
};

static const int qwav1_ext_tx_set_index[2][EXT_TX_SET_TYPES] = {
    {0, -1, 2, 1, -1, -1},
    {0, 3, -1, -1, 2, 1}
};

static const int qwav1_num_ext_tx_set[EXT_TX_SET_TYPES] = {1, 2, 5, 7, 12, 16};

static const int qwav1_ext_tx_inv[EXT_TX_SET_TYPES][QWAV1_TX_TYPES] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 0, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 0, 10, 11, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 10, 11, 0, 1, 2, 4, 5, 3, 6, 7, 8, 0, 0, 0, 0},
    {9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 4, 5, 3, 6, 7, 8}
};

static const int qwav1_tx_type_class[QWAV1_TX_TYPES] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 1, 2, 1, 2, 1
};

static const int qwav1_bsize_max_depth[QWAV1_BLOCK_SIZES_ALL] = {
    0, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2
};

static const int qwav1_bsize_tx_cat[QWAV1_BLOCK_SIZES_ALL] = {
    0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 4, 4, 4, 2, 2, 3, 3, 4, 4
};

static const int qwav1_fimode_to_intradir[FILTER_INTRA_MODES] = {
    DC_PRED, V_PRED, H_PRED, D157_PRED, DC_PRED
};

static const int qwav1_kskip[5][5] = {
    {1, 2, 2, 2, 3}, {2, 4, 4, 4, 5}, {2, 4, 4, 4, 5},
    {2, 4, 4, 4, 5}, {3, 5, 5, 5, 6}
};

static const int qwav1_kdc_sign[4 * 16 + 1] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2
};

static const int qwav1_nz1d_offset[32] = {
    26, 31, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36,
    36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36
};

static QwAv1BlockInfo *av1_block_at(QwAv1DecoderState *state, int row, int col)
{
    return &state->mi[(size_t)row * (size_t)state->mi_stride + (size_t)col];
}

static int av1_avail_up(const QwAv1DecoderState *state, int row)
{
    return row > state->tile_mi_row_start;
}

static int av1_avail_left(const QwAv1DecoderState *state, int col)
{
    return col > state->tile_mi_col_start;
}

static int av1_tx_size_entropy_ctx(int tx_size)
{
    return (qwav1_txsize_sqr_map[tx_size] +
            qwav1_txsize_sqr_up_map[tx_size] + 1) >> 1;
}

static int av1_padded_index(int index, int bhl)
{
    return index + ((index >> bhl) << 2);
}

static int av1_clip3(int value)
{
    return value > 3 ? 3 : value;
}

static int av1_get_plane_tx_size(const QwAv1DecoderState *state,
                                 const QwAv1BlockInfo *info, int plane)
{
    if (state->seg_lossless[info->segment_id]) return TX_4X4;
    if (plane == 0) return info->tx_size;
    {
        int plane_bsize = qwav1_get_plane_block_size(
            info->bsize, state->seq->subsampling_x,
            state->seq->subsampling_y);
        if (plane_bsize == BLOCK_INVALID) return TX_4X4;
        return qwav1_adjusted_tx_tab[qwav1_max_txsize_rect_lookup[plane_bsize]];
    }
}

static int av1_ext_tx_set_type(int tx_size, int is_inter, int reduced)
{
    return qwav1_ext_tx_set_lookup[reduced != 0][is_inter != 0][tx_size];
}

static int av1_get_ext_tx_set(int tx_size, int is_inter, int reduced)
{
    return qwav1_ext_tx_set_index[is_inter != 0]
                                 [av1_ext_tx_set_type(tx_size, is_inter, reduced)];
}

static int av1_tx_size_from_mode(int bsize, int tx_mode)
{
    int largest = qwav1_tx_mode_to_biggest_tx_size[tx_mode];
    int max_rect = qwav1_max_txsize_rect_lookup[bsize];
    if (bsize == BLOCK_4X4)
        return QWAV1_MIN(qwav1_max_txsize_lookup[bsize], largest);
    if (qwav1_txsize_sqr_map[max_rect] <= largest) return max_rect;
    return largest;
}

static int av1_partition_context(const QwAv1DecoderState *state, int row,
                                 int col, int bsize)
{
    int bsl = qwav1_mi_size_wide_log2[bsize] - 1;
    int above = (state->above_partition[col] >> bsl) & 1;
    int left = (state->left_partition[row & QWAV1_MAX_MIB_MASK] >> bsl) & 1;
    return left * 2 + above + bsl * QWAV1_PARTITION_PLOFFSET;
}

static int av1_partition_subsize(int bsize, int partition);

static void av1_set_partition_context(QwAv1DecoderState *state, int row,
                                      int col, int bsize, int subsize)
{
    int bw = qwav1_mi_size_wide[bsize];
    int bh = qwav1_mi_size_high[bsize];
    memset(state->above_partition + col,
           qwav1_partition_lookup[subsize].above, (size_t)bw);
    memset(state->left_partition + (row & QWAV1_MAX_MIB_MASK),
           qwav1_partition_lookup[subsize].left, (size_t)bh);
}

static void av1_update_partition_context(QwAv1DecoderState *state, int row,
                                         int col, int subsize, int bsize,
                                         int partition)
{
    int hbs;
    int bsize2;
    if (bsize < BLOCK_8X8) return;
    hbs = qwav1_mi_size_wide[bsize] / 2;
    bsize2 = av1_partition_subsize(bsize, PARTITION_SPLIT);
    switch (partition) {
    case PARTITION_SPLIT:
        if (bsize != BLOCK_8X8) break;
        /* fall through */
    case PARTITION_NONE:
    case PARTITION_HORZ:
    case PARTITION_VERT:
    case PARTITION_HORZ_4:
    case PARTITION_VERT_4:
        av1_set_partition_context(state, row, col, bsize, subsize);
        break;
    case PARTITION_HORZ_A:
        av1_set_partition_context(state, row, col, subsize, bsize2);
        av1_set_partition_context(state, row + hbs, col, subsize, subsize);
        break;
    case PARTITION_HORZ_B:
        av1_set_partition_context(state, row, col, subsize, subsize);
        av1_set_partition_context(state, row + hbs, col, subsize, bsize2);
        break;
    case PARTITION_VERT_A:
        av1_set_partition_context(state, row, col, subsize, bsize2);
        av1_set_partition_context(state, row, col + hbs, subsize, subsize);
        break;
    case PARTITION_VERT_B:
        av1_set_partition_context(state, row, col, subsize, subsize);
        av1_set_partition_context(state, row, col + hbs, subsize, bsize2);
        break;
    default:
        break;
    }
}

static int av1_partition_cdf_length(int bsize)
{
    if (bsize <= BLOCK_8X8) return PARTITION_TYPES;
    if (bsize == BLOCK_128X128) return EXT_PARTITION_TYPES - 2;
    return EXT_PARTITION_TYPES;
}

static int av1_partition_subsize(int bsize, int partition)
{
    int index;
    switch (bsize) {
    case BLOCK_4X4: index = 0; break;
    case BLOCK_8X8: index = 1; break;
    case BLOCK_16X16: index = 2; break;
    case BLOCK_32X32: index = 3; break;
    case BLOCK_64X64: index = 4; break;
    case BLOCK_128X128: index = 5; break;
    default: return BLOCK_INVALID;
    }
    return qwav1_subsize_lookup[partition][index];
}

static uint16_t av1_cdf_element_prob(const uint16_t *cdf, size_t element)
{
    return (uint16_t)((element > 0 ? cdf[element - 1] : 32768u) - cdf[element]);
}

static void av1_gather_horz(uint16_t out[3], const uint16_t *in, int bsize)
{
    uint32_t value = 32768u;
    value -= av1_cdf_element_prob(in, PARTITION_HORZ);
    value -= av1_cdf_element_prob(in, PARTITION_SPLIT);
    value -= av1_cdf_element_prob(in, PARTITION_HORZ_A);
    value -= av1_cdf_element_prob(in, PARTITION_HORZ_B);
    value -= av1_cdf_element_prob(in, PARTITION_VERT_A);
    if (bsize != BLOCK_128X128)
        value -= av1_cdf_element_prob(in, PARTITION_HORZ_4);
    out[0] = (uint16_t)(32768u - value);
    out[1] = 0;
    out[2] = 0;
}

static void av1_gather_vert(uint16_t out[3], const uint16_t *in, int bsize)
{
    uint32_t value = 32768u;
    value -= av1_cdf_element_prob(in, PARTITION_VERT);
    value -= av1_cdf_element_prob(in, PARTITION_SPLIT);
    value -= av1_cdf_element_prob(in, PARTITION_HORZ_A);
    value -= av1_cdf_element_prob(in, PARTITION_VERT_A);
    value -= av1_cdf_element_prob(in, PARTITION_VERT_B);
    if (bsize != BLOCK_128X128)
        value -= av1_cdf_element_prob(in, PARTITION_VERT_4);
    out[0] = (uint16_t)(32768u - value);
    out[1] = 0;
    out[2] = 0;
}




/* ------------------------------------------------------------------ */
/* Loop restoration: coefficient signalling (SGRPROJ / Wiener).        */
/* ------------------------------------------------------------------ */

#define QWAV1_SGRPROJ_PARAMS_BITS 4
#define QWAV1_SGRPROJ_PARAMS (1 << QWAV1_SGRPROJ_PARAMS_BITS)
#define QWAV1_SGRPRJ_BITS 7
#define QWAV1_SGRPRJ_MIN0 (-(1 << QWAV1_SGRPRJ_BITS) * 3 / 4)
#define QWAV1_SGRPRJ_MAX0 (QWAV1_SGRPRJ_MIN0 + (1 << QWAV1_SGRPRJ_BITS) - 1)
#define QWAV1_SGRPRJ_MIN1 (-(1 << QWAV1_SGRPRJ_BITS) / 4)
#define QWAV1_SGRPRJ_MAX1 (QWAV1_SGRPRJ_MIN1 + (1 << QWAV1_SGRPRJ_BITS) - 1)
#define QWAV1_SGRPRJ_SUBEXP_K 4

static const struct {
    int r0, r1;
    int s0, s1;
} qwav1_sgr_params[QWAV1_SGRPROJ_PARAMS] = {
    {2, 1, 140, 3236}, {2, 1, 112, 2158}, {2, 1, 93, 1618},
    {2, 1, 80, 1438},  {2, 1, 70, 1295},  {2, 1, 58, 1177},
    {2, 1, 47, 1079},  {2, 1, 37, 996},   {2, 1, 30, 925},
    {2, 1, 25, 863},   {0, 1, -1, 2589},  {0, 1, -1, 1618},
    {0, 1, -1, 1177},  {0, 1, -1, 925},   {2, 0, 56, -1},
    {2, 0, 22, -1},
};

static int av1_read_primitive_quniform(QwAv1DecoderState *st, int n)
{
    int l = 0, m, v;
    if (n <= 1) return 0;
    while ((1u << l) <= (unsigned)n) ++l;
    m = (1 << l) - n;
    v = (int)qwimage_range_read_literal(&st->range, (unsigned)(l - 1));
    if (v < m) return v;
    return (v << 1) - m + qwimage_range_read_bit(&st->range);
}

static int av1_read_primitive_subexpfin(QwAv1DecoderState *st, int n, int k)
{
    int i = 0, mk = 0;
    for (;;) {
        int b = i ? k + i - 1 : k;
        int a = 1 << b;
        if (n <= mk + 3 * a)
            return av1_read_primitive_quniform(st, n - mk) + mk;
        if (!qwimage_range_read_bit(&st->range))
            return (int)qwimage_range_read_literal(&st->range, (unsigned)b) +
                   mk;
        ++i;
        mk += a;
    }
}

static int av1_inv_recenter_nonneg(int r, int v)
{
    if (v > (r << 1)) return v;
    if ((v & 1) == 0) return (v >> 1) + r;
    return r - ((v + 1) >> 1);
}

static int av1_inv_recenter_finite_nonneg(int n, int r, int v)
{
    if ((r << 1) <= n) return av1_inv_recenter_nonneg(r, v);
    return n - 1 - av1_inv_recenter_nonneg(n - 1 - r, v);
}

static int av1_read_primitive_refsubexpfin(QwAv1DecoderState *st, int n, int k,
                                           int ref)
{
    return av1_inv_recenter_finite_nonneg(
        n, ref, av1_read_primitive_subexpfin(st, n, k));
}

static void av1_read_sgrproj_filter(QwAv1DecoderState *st, int plane,
                                    QwAv1RestorationUnit *unit)
{
    int ep = (int)qwimage_range_read_literal(&st->range,
                                             QWAV1_SGRPROJ_PARAMS_BITS);
    int r0, r1;
    if (ep < 0 || ep >= QWAV1_SGRPROJ_PARAMS) ep = 0;
    r0 = qwav1_sgr_params[ep].r0;
    r1 = qwav1_sgr_params[ep].r1;
    unit->ep = (uint8_t)ep;
    if (r0 == 0) {
        unit->xqd[0] = 0;
        unit->xqd[1] = (int8_t)(av1_read_primitive_refsubexpfin(
                                    st,
                                    QWAV1_SGRPRJ_MAX1 - QWAV1_SGRPRJ_MIN1 + 1,
                                    QWAV1_SGRPRJ_SUBEXP_K,
                                    st->rest_ref_xqd[plane][1] -
                                        QWAV1_SGRPRJ_MIN1) +
                                QWAV1_SGRPRJ_MIN1);
    } else if (r1 == 0) {
        int8_t x0;
        x0 = (int8_t)(av1_read_primitive_refsubexpfin(
                          st, QWAV1_SGRPRJ_MAX0 - QWAV1_SGRPRJ_MIN0 + 1,
                          QWAV1_SGRPRJ_SUBEXP_K,
                          st->rest_ref_xqd[plane][0] - QWAV1_SGRPRJ_MIN0) +
                      QWAV1_SGRPRJ_MIN0);
        unit->xqd[0] = x0;
        {
            int v = (1 << QWAV1_SGRPRJ_BITS) - x0;
            if (v < QWAV1_SGRPRJ_MIN1) v = QWAV1_SGRPRJ_MIN1;
            if (v > QWAV1_SGRPRJ_MAX1) v = QWAV1_SGRPRJ_MAX1;
            unit->xqd[1] = (int8_t)v;
        }
    } else {
        unit->xqd[0] = (int8_t)(av1_read_primitive_refsubexpfin(
                                    st,
                                    QWAV1_SGRPRJ_MAX0 - QWAV1_SGRPRJ_MIN0 + 1,
                                    QWAV1_SGRPRJ_SUBEXP_K,
                                    st->rest_ref_xqd[plane][0] -
                                        QWAV1_SGRPRJ_MIN0) +
                                QWAV1_SGRPRJ_MIN0);
        unit->xqd[1] = (int8_t)(av1_read_primitive_refsubexpfin(
                                    st,
                                    QWAV1_SGRPRJ_MAX1 - QWAV1_SGRPRJ_MIN1 + 1,
                                    QWAV1_SGRPRJ_SUBEXP_K,
                                    st->rest_ref_xqd[plane][1] -
                                        QWAV1_SGRPRJ_MIN1) +
                                QWAV1_SGRPRJ_MIN1);
    }
    st->rest_ref_xqd[plane][0] = unit->xqd[0];
    st->rest_ref_xqd[plane][1] = unit->xqd[1];
    if (getenv("OURSGRP"))
        fprintf(stderr, "OURSGRP p%d ep=%d xqd=%d,%d\n", plane,
                (int)unit->ep, (int)unit->xqd[0], (int)unit->xqd[1]);
}

#define QWAV1_WIENER_TAP0_MINV (-5)
#define QWAV1_WIENER_TAP0_MAXV 10
#define QWAV1_WIENER_TAP0_K 1
#define QWAV1_WIENER_TAP1_MINV (-23)
#define QWAV1_WIENER_TAP1_MAXV 8
#define QWAV1_WIENER_TAP1_K 2
#define QWAV1_WIENER_TAP2_MINV (-17)
#define QWAV1_WIENER_TAP2_MAXV 46
#define QWAV1_WIENER_TAP2_K 3

static int av1_read_wiener_tap(QwAv1DecoderState *st, int n, int k, int ref)
{
    int v = av1_read_primitive_refsubexpfin(st, n, k, ref);
    return v;
}

static void av1_read_wiener_filter(QwAv1DecoderState *st, int plane,
                                   QwAv1RestorationUnit *unit, int win)
{
    int taps[3];
    memset(unit->vfilter, 0, sizeof(unit->vfilter));
    memset(unit->hfilter, 0, sizeof(unit->hfilter));
    for (int pass = 0; pass < 2; ++pass) {
        int16_t *f = pass ? unit->hfilter : unit->vfilter;
        int16_t *ref = pass ? st->rest_ref_hfilter[plane]
                            : st->rest_ref_vfilter[plane];
        if (pass && win != 7) {
            /* Chroma Wiener with 5 taps: only tap positions 1,2 are coded. */
        }
        if (win == 7) {
            taps[0] = av1_read_wiener_tap(
                st, QWAV1_WIENER_TAP0_MAXV - QWAV1_WIENER_TAP0_MINV + 1,
                QWAV1_WIENER_TAP0_K,
                ref[0] - QWAV1_WIENER_TAP0_MINV) +
                QWAV1_WIENER_TAP0_MINV;
            taps[1] = av1_read_wiener_tap(
                st, QWAV1_WIENER_TAP1_MAXV - QWAV1_WIENER_TAP1_MINV + 1,
                QWAV1_WIENER_TAP1_K,
                ref[1] - QWAV1_WIENER_TAP1_MINV) +
                QWAV1_WIENER_TAP1_MINV;
            taps[2] = av1_read_wiener_tap(
                st, QWAV1_WIENER_TAP2_MAXV - QWAV1_WIENER_TAP2_MINV + 1,
                QWAV1_WIENER_TAP2_K,
                ref[2] - QWAV1_WIENER_TAP2_MINV) +
                QWAV1_WIENER_TAP2_MINV;
            f[0] = f[6] = (int16_t)taps[0];
            f[1] = f[5] = (int16_t)taps[1];
            f[2] = f[4] = (int16_t)taps[2];
            f[3] = (int16_t)(128 - 2 * (taps[0] + taps[1] + taps[2]));
        } else {
            taps[1] = av1_read_wiener_tap(
                st, QWAV1_WIENER_TAP1_MAXV - QWAV1_WIENER_TAP1_MINV + 1,
                QWAV1_WIENER_TAP1_K,
                ref[1] - QWAV1_WIENER_TAP1_MINV) +
                QWAV1_WIENER_TAP1_MINV;
            taps[2] = av1_read_wiener_tap(
                st, QWAV1_WIENER_TAP2_MAXV - QWAV1_WIENER_TAP2_MINV + 1,
                QWAV1_WIENER_TAP2_K,
                ref[2] - QWAV1_WIENER_TAP2_MINV) +
                QWAV1_WIENER_TAP2_MINV;
            f[0] = f[6] = 0;
            f[1] = f[5] = (int16_t)taps[1];
            f[2] = f[4] = (int16_t)taps[2];
            f[3] = (int16_t)(128 - 2 * (taps[1] + taps[2]));
        }
    }
    for (int i = 0; i < 7; ++i) {
        st->rest_ref_vfilter[plane][i] = unit->vfilter[i];
        st->rest_ref_hfilter[plane][i] = unit->hfilter[i];
    }
}

static void av1_read_lr_units(QwAv1DecoderState *st, int row, int col,
                              int bsize)
{
    int sb = st->seq->use_128x128_superblock ? BLOCK_128X128 : BLOCK_64X64;
    int sb_w, sb_h;
    if (getenv("QWAV1_NOLRREAD")) return;
    if (bsize != sb) return;
    sb_w = qwav1_mi_size_wide[bsize] * 4;
    sb_h = qwav1_mi_size_high[bsize] * 4;
    for (int plane = 0; plane < st->num_planes; ++plane) {
        int type = st->frame->restoration_type[plane];
        int ssx = plane ? st->seq->subsampling_x : 0;
        int ssy = plane ? st->seq->subsampling_y : 0;
        int px0 = (col * 4) >> ssx;
        int py0 = (row * 4) >> ssy;
        int pw = sb_w >> ssx;
        int ph = sb_h >> ssy;
        int size = st->rest_unit_size[plane];
        int ux0, uy0, ux1, uy1;
        if (!type || !st->rest_unit[plane]) continue;
        ux0 = px0 / (size ? size : 1);
        uy0 = py0 / (size ? size : 1);
        ux1 = (px0 + pw - 1) / (size ? size : 1);
        uy1 = (py0 + ph - 1) / (size ? size : 1);
        for (int uy = uy0; uy <= uy1; ++uy) {
            if (uy < 0 || uy >= st->rest_units_y[plane]) continue;
            for (int ux = ux0; ux <= ux1; ++ux) {
                QwAv1RestorationUnit *unit;
                int origin_x, origin_y;
                if (ux < 0 || ux >= st->rest_units_x[plane]) continue;
                origin_x = ux * size;
                origin_y = uy * size;
                if (origin_x < px0 || origin_x >= px0 + pw) continue;
                if (origin_y < py0 || origin_y >= py0 + ph) continue;
                unit = &st->rest_unit[plane]
                       [(size_t)uy * st->rest_units_x[plane] + ux];
                if (type == 3) {
                    int sym = (int)qwimage_range_read_symbol(
                        &st->range, st->cdf.switchable_restore_cdf, 3);
                    if (getenv("LRVAL"))
                        fprintf(stderr, "LRVAL p%d ux=%d uy=%d sym=%d tell=%zu\n",
                                plane, ux, uy, sym,
                                qwimage_range_tell(&st->range));
                    if (sym == 1) {
                        unit->type = 1;
                        av1_read_wiener_filter(
                            st, plane, unit,
                            plane ? 5 : 7);
                    } else if (sym == 2) {
                        unit->type = 2;
                        av1_read_sgrproj_filter(st, plane, unit);
                    } else {
                        unit->type = 0;
                    }
                } else if (type == 1) {
                    if (qwimage_range_read_symbol(&st->range,
                                                  st->cdf.wiener_restore_cdf,
                                                  2)) {
                        unit->type = 1;
                        av1_read_wiener_filter(
                            st, plane, unit,
                            plane ? 5 : 7);
                    } else {
                        unit->type = 0;
                    }
                } else {
                    if (qwimage_range_read_symbol(
                            &st->range, st->cdf.sgrproj_restore_cdf, 2)) {
                        unit->type = 2;
                        av1_read_sgrproj_filter(st, plane, unit);
                    } else {
                        unit->type = 0;
                    }
                }
            }
        }
    }
}


static int av1_read_partition(QwAv1DecoderState *state, int row, int col,
                              int has_rows, int has_cols, int bsize)
{
    int ctx = av1_partition_context(state, row, col, bsize);
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: partition at %d,%d bsize=%d ctx=%d\n", row, col,
            bsize, ctx);
    fflush(stderr);
#endif
    if (getenv("PARTALL"))
        fprintf(stderr, "OPART %d %d bs=%d ctx=%d c0=%d tell=%zu\n", row, col,
                bsize, ctx, state->cdf.partition_cdf[ctx][0],
                qwimage_range_tell(&state->range));
    if (!has_rows && !has_cols) return PARTITION_SPLIT;
    if (has_rows && has_cols) {
        return qwimage_range_read_symbol(&state->range,
                                         state->cdf.partition_cdf[ctx],
                                         av1_partition_cdf_length(bsize));
    }
    if (!has_rows && has_cols) {
        uint16_t cdf[3];
        int saved = state->range.allow_update_cdf;
        int value;
        av1_gather_vert(cdf, state->cdf.partition_cdf[ctx], bsize);
        state->range.allow_update_cdf = 0;
        value = qwimage_range_read_symbol(&state->range, cdf, 2);
        state->range.allow_update_cdf = saved;
        return value ? PARTITION_SPLIT : PARTITION_HORZ;
    }
    {
        uint16_t cdf[3];
        int saved = state->range.allow_update_cdf;
        int value;
        av1_gather_horz(cdf, state->cdf.partition_cdf[ctx], bsize);
        state->range.allow_update_cdf = 0;
        value = qwimage_range_read_symbol(&state->range, cdf, 2);
        state->range.allow_update_cdf = saved;
        return value ? PARTITION_SPLIT : PARTITION_VERT;
    }
}

static int av1_read_tx_size_context(const QwAv1DecoderState *state, int row,
                                    int col, int bsize)
{
    int max_tx = qwav1_max_txsize_rect_lookup[bsize];
    int max_w = qwav1_tx_size_wide[max_tx];
    int max_h = qwav1_tx_size_high[max_tx];
    int has_above = av1_avail_up(state, row);
    int has_left = av1_avail_left(state, col);
    int above = has_above ? state->above_txfm[col] >= max_w : 0;
    int left = has_left ? state->left_txfm[row] >= max_h : 0;
    if (has_above && has_left) return above + left;
    if (has_above) return above;
    if (has_left) return left;
    return 0;
}

static int av1_read_selected_tx_size(QwAv1DecoderState *state, int row, int col,
                                     int bsize)
{
    int cat = qwav1_bsize_tx_cat[bsize];
    int max_depths = qwav1_bsize_max_depth[bsize];
    int ctx = av1_read_tx_size_context(state, row, col, bsize);
    int depth;
    int tx_size = qwav1_max_txsize_rect_lookup[bsize];
    if (cat <= 0) return tx_size;
    --cat;
    depth = qwimage_range_read_symbol(&state->range,
                                      state->cdf.tx_size_cdf[cat][ctx],
                                      max_depths + 1);
    while (depth-- > 0) tx_size = qwav1_sub_tx_size_map[tx_size];
    return tx_size;
}

static void av1_set_txfm_context(QwAv1DecoderState *state, int row, int col,
                                 int bsize, int tx_size, int skip)
{
    int bw = qwav1_tx_size_wide[tx_size];
    int bh = qwav1_tx_size_high[tx_size];
    int n4w = qwav1_mi_size_wide[bsize];
    int n4h = qwav1_mi_size_high[bsize];
    if (skip) {
        bw = n4w * QWAV1_MI_SIZE;
        bh = n4h * QWAV1_MI_SIZE;
    }
    for (int index = 0; index < n4w && col + index < state->mi_cols; ++index)
        state->above_txfm[col + index] = (uint8_t)bw;
    for (int index = 0; index < n4h && row + index < state->mi_rows; ++index)
        state->left_txfm[row + index] = (uint8_t)bh;
}

static int av1_read_tx_size(QwAv1DecoderState *state, int row, int col,
                            int bsize, int skip)
{
    int segment = av1_block_at(state, row, col)->segment_id;
    (void)skip;
    if (state->seg_lossless[segment]) return TX_4X4;
    if (bsize > BLOCK_4X4) {
        if (state->frame->tx_mode == TX_MODE_SELECT)
            return av1_read_selected_tx_size(state, row, col, bsize);
        return av1_tx_size_from_mode(bsize, state->frame->tx_mode);
    }
    return qwav1_max_txsize_rect_lookup[bsize];
}

/* ---- coefficient contexts and decoding ---- */



typedef struct QwAv1TxbContext {
    int txb_skip_ctx;
    int dc_sign_ctx;
} QwAv1TxbContext;

static int av1_nz_mag(const uint8_t *levels, int stride, int tx_class)
{
    int mag;
    const uint8_t *lvs = levels + stride;
    mag = av1_clip3(lvs[0]);
    mag += av1_clip3(levels[1]);
    if (tx_class == 0) {
        mag += av1_clip3(lvs[1]);
        mag += av1_clip3(lvs[stride]);
        mag += av1_clip3(levels[2]);
    } else if (tx_class == 2) {
        mag += av1_clip3(levels[2]);
        mag += av1_clip3(levels[3]);
        mag += av1_clip3(levels[4]);
    } else {
        const uint8_t *lvs2 = lvs + stride;
        mag += av1_clip3(lvs2[0]);
        mag += av1_clip3(lvs2[stride]);
        mag += av1_clip3(lvs2[stride * 2]);
    }
    return mag;
}

static int av1_nz_map_ctx_from_stats(int stats, int coeff_idx, int bhl,
                                     int tx_size, int tx_class)
{
    int ctx;
    if ((tx_class | coeff_idx) == 0) return 0;
    ctx = (stats + 1) >> 1;
    ctx = QWAV1_MIN(ctx, 4);
    if (tx_class == 0) {
        return ctx + qwav1_nz_map_ctx_offset[tx_size][coeff_idx];
    }
    if (tx_class == 1) {
        int col = coeff_idx >> bhl;
        return ctx + qwav1_nz1d_offset[col];
    }
    {
        int col = coeff_idx >> bhl;
        int row = coeff_idx - (col << bhl);
        return ctx + qwav1_nz1d_offset[row];
    }
}

static int av1_lower_levels_ctx(const uint8_t *levels, int coeff_idx, int bhl,
                                int tx_size, int tx_class)
{
    const uint8_t *nb = levels + av1_padded_index(coeff_idx, bhl);
    int stride = (1 << bhl) + QWAV1_TX_PAD_HOR;
    int stats;
    if (tx_class == 0) {
        if (coeff_idx == 0) return 0;
        if ((nb[1] | nb[2] | nb[stride] | nb[stride + 1] |
             nb[2 * stride]) == 0)
            return qwav1_nz_map_ctx_offset[tx_size][coeff_idx];
    } else if (tx_class == 2) {
        if ((nb[stride] | nb[1] | nb[2] | nb[3] | nb[4]) == 0)
            return qwav1_nz1d_offset[coeff_idx & ((1 << bhl) - 1)];
    } else {
        if ((nb[stride] | nb[1] | nb[2 * stride] | nb[3 * stride] |
             nb[4 * stride]) == 0)
            return qwav1_nz1d_offset[coeff_idx >> bhl];
    }
    stats = av1_nz_mag(nb, stride, tx_class);
    return av1_nz_map_ctx_from_stats(stats, coeff_idx, bhl, tx_size, tx_class);
}

static int av1_lower_levels_ctx_2d(const uint8_t *levels, int coeff_idx,
                                   int bhl, int tx_size)
{
    int mag;
    int ctx;
    levels = levels + av1_padded_index(coeff_idx, bhl);
    mag = QWAV1_MIN(levels[(1 << bhl) + QWAV1_TX_PAD_HOR], 3);
    mag += QWAV1_MIN(levels[1], 3);
    mag += QWAV1_MIN(levels[(1 << bhl) + QWAV1_TX_PAD_HOR + 1], 3);
    mag += QWAV1_MIN(levels[(2 << bhl) + 8], 3);
    mag += QWAV1_MIN(levels[2], 3);
    ctx = QWAV1_MIN((mag + 1) >> 1, 4);
    return ctx + qwav1_nz_map_ctx_offset[tx_size][coeff_idx];
}

static int av1_br_ctx(const uint8_t *levels, int c, int bhl, int tx_class)
{
    int stride = (1 << bhl) + QWAV1_TX_PAD_HOR;
    int col = c >> bhl;
    const uint8_t *lv = levels + c + (col << 2);
    const uint8_t *lvs = lv + stride;
    int mag = lv[1] + lvs[0];
    if (tx_class == 0) {
        int row = c & (stride - (QWAV1_TX_PAD_HOR + 1));
        mag += lvs[1];
        mag = QWAV1_MIN((mag + 1) >> 1, 6);
        if (c == 0) return mag;
        if ((row | col) < 2) return mag + 7;
    } else if (tx_class == 1) {
        mag += lvs[stride];
        mag = QWAV1_MIN((mag + 1) >> 1, 6);
        if (c == 0) return mag;
        if (col == 0) return mag + 7;
    } else {
        int row = c & (stride - (QWAV1_TX_PAD_HOR + 1));
        mag += lv[2];
        mag = QWAV1_MIN((mag + 1) >> 1, 6);
        if (c == 0) return mag;
        if (row == 0) return mag + 7;
    }
    return mag + 14;
}

static int av1_br_ctx_2d(const uint8_t *levels, int c, int bhl)
{
    int col = c >> bhl;
    int row = c - (col << bhl);
    int stride = (1 << bhl) + QWAV1_TX_PAD_HOR;
    const uint8_t *lv = levels + c + (col << 2);
    const uint8_t *lvs = lv + stride;
    int mag = lv[1] + lvs[0] + lvs[1];
    mag = QWAV1_MIN((mag + 1) >> 1, 6);
    if ((row | col) < 2) return mag + 7;
    return mag + 14;
}

static int av1_br_ctx_eob(int c, int bhl, int tx_class)
{
    int col;
    int row;
    if (c == 0) return 0;
    col = c >> bhl;
    row = c & ((1 << bhl) - 1);
    if ((tx_class == 0 && ((row | col) < 2)) ||
        (tx_class == 1 && col == 0) ||
        (tx_class == 2 && row == 0))
        return 7;
    return 14;
}

static int av1_entropy_context(int tx_size, const uint8_t *above,
                               const uint8_t *left)
{
    int above_ec = 0;
    int left_ec = 0;
    int w = qwav1_tx_size_wide_unit[tx_size];
    int h = qwav1_tx_size_high_unit[tx_size];
    for (int index = 0; index < w; ++index)
        above_ec |= above[index] != 0;
    for (int index = 0; index < h; ++index)
        left_ec |= left[index] != 0;
    return above_ec + left_ec;
}

static void av1_get_txb_context(int plane_bsize, int tx_size, int plane,
                                const uint8_t *above, const uint8_t *left,
                                QwAv1TxbContext *ctx)
{
    int w = qwav1_tx_size_wide_unit[tx_size];
    int h = qwav1_tx_size_high_unit[tx_size];
    int dc_sign = 0;
    for (int index = 0; index < w; ++index) {
        int sign = above[index] >> QWAV1_COEFF_CONTEXT_BITS;
        dc_sign += sign == 1 ? -1 : (sign == 2 ? 1 : 0);
    }
    for (int index = 0; index < h; ++index) {
        int sign = left[index] >> QWAV1_COEFF_CONTEXT_BITS;
        dc_sign += sign == 1 ? -1 : (sign == 2 ? 1 : 0);
    }
    ctx->dc_sign_ctx = qwav1_kdc_sign[dc_sign + 2 * 16];
    if (plane == 0) {
        if (plane_bsize == qwav1_txsize_to_bsize[tx_size]) {
            ctx->txb_skip_ctx = 0;
        } else {
            int top = 0;
            int lft = 0;
            for (int index = 0; index < w; ++index) top |= above[index];
            for (int index = 0; index < h; ++index) lft |= left[index];
            top = QWAV1_MIN(top & QWAV1_COEFF_CONTEXT_MASK, 4);
            lft = QWAV1_MIN(lft & QWAV1_COEFF_CONTEXT_MASK, 4);
            ctx->txb_skip_ctx = qwav1_kskip[top][lft];
        }
    } else {
        int base = av1_entropy_context(tx_size, above, left);
        int offset = qwav1_num_pels_log2_lookup[plane_bsize] >
                     qwav1_num_pels_log2_lookup[qwav1_txsize_to_bsize[tx_size]]
                         ? 10 : 7;
        ctx->txb_skip_ctx = base + offset;
    }
}

static int av1_read_golomb(QwRangeDecoder *range)
{
    int x = 1;
    int length = 0;
    int bit = 0;
    while (!bit) {
        bit = qwimage_range_read_bit(range);
        if (++length > 20) return 0;
    }
    for (int index = 0; index < length - 1; ++index) {
        x <<= 1;
        x += qwimage_range_read_bit(range);
    }
    return x - 1;
}

static int av1_get_qindex_for_segment(const QwAv1DecoderState *state,
                                      int segment)
{
    int qindex = state->base_qindex;
    if (state->frame->segmentation.enabled &&
        state->frame->segmentation.feature_enabled[segment][SEG_LVL_ALT_Q]) {
        qindex += state->frame->segmentation.feature_data[segment][SEG_LVL_ALT_Q];
        qindex = QWAV1_MAX(0, QWAV1_MIN(255, qindex));
    }
    return qindex;
}


/* AV1 quantizer matrices (inverse): libaom av1_get_iqmatrix layout. */
static const int16_t *av1_get_iqmatrix(const QwAv1FrameHeader *fh, int plane,
                                       int tx_size)
{
    static int offsets[2][QWAV1_TX_SIZES_ALL];
    static int ready;
    static const int8_t adjusted[QWAV1_TX_SIZES_ALL] = {
        0, 1, 2, 3, 3, 5, 6, 7, 8, 9, 10, 3, 3, 13, 14, 15, 16, 9, 10
    };
    int qm_level;
    if (!ready) {
        for (int c = 0; c < 2; ++c) {
            int cur = 0;
            for (int t = 0; t < QWAV1_TX_SIZES_ALL; ++t) {
                if (t == adjusted[t]) {
                    offsets[c][t] = cur;
                    cur += qwav1_tx_size_wide[t] * qwav1_tx_size_high[t];
                } else {
                    offsets[c][t] = offsets[c][adjusted[t]];
                }
            }
        }
        ready = 1;
    }
    if (!fh->quant.using_qmatrix) return NULL;
    qm_level = plane == 0 ? fh->quant.qmatrix_y
                          : (plane == 1 ? fh->quant.qmatrix_u
                                        : fh->quant.qmatrix_v);
    if (qm_level >= 15 || qm_level < 0) return NULL;
    return &qwav1_iwt_matrix_ref[qm_level][plane != 0]
                                 [offsets[plane != 0][tx_size]];
}

static int av1_read_coeffs_txb(QwAv1DecoderState *state, int plane,
                               int blk_row, int blk_col, int tx_size,
                               int plane_bsize, int above_col, int left_row,
                               int segment, int intra_mode, int *out_cul_level)
{
    int txs_ctx = av1_tx_size_entropy_ctx(tx_size);
    int plane_type = plane == 0 ? PLANE_TYPE_Y : PLANE_TYPE_UV;
    int bhl = qwav1_txb_bhl_tab[tx_size];
    int width = qwav1_txb_wide_tab[tx_size];
    int height = qwav1_txb_high_tab[tx_size];
    (void)height;
    (void)blk_row;
    (void)blk_col;
    uint8_t levels_buf[QWAV1_TX_PAD_2D];
    uint8_t *levels = levels_buf;
    int stride = (1 << bhl) + QWAV1_TX_PAD_HOR;
    int all_zero;
    int eob_pt;
    int eob_extra = 0;
    int eob_multi_size;
    int eob_multi_ctx;
    int tx_type = DCT_DCT;
    int tx_class;
    int shift = qwav1_tx_scale_tab[tx_size];
    int dequant_dc;
    int dequant_ac;
    int cul_level = 0;
    int dc_val = 0;
    const int16_t *scan;
    QwAv1TxbContext txb_ctx;

    (void)stride;
    memset(levels_buf, 0, sizeof(levels_buf));
    av1_get_txb_context(plane_bsize, tx_size, plane,
                        state->above_entropy[plane] + above_col,
                        state->left_entropy[plane] + left_row, &txb_ctx);
    all_zero = qwimage_range_read_symbol(
        &state->range,
        &state->cdf.txb_skip_cdf[state->q_ctx][txs_ctx][txb_ctx.txb_skip_ctx][0],
        2);
    if (getenv("TXBDBG") && state->blocks_decoded == 2 && plane == 0)
        fprintf(stderr, "OURTXB az=%d ctx=%d tell=%d\n", all_zero,
                txb_ctx.txb_skip_ctx, (int)qwimage_range_tell(&state->range));
    if (all_zero) {
        *out_cul_level = 0;
        state->eob = 0;
        state->tx_type = DCT_DCT;
        ++state->tx_blocks;
        ++state->tx_by_plane[plane];
        return !state->range.error;
    }
    ++state->tx_blocks;
    ++state->tx_by_plane[plane];
    ++state->nonzero_tx;

    if (plane == 0) {
        int set_type;
        int qindex = state->frame->delta_q_present
            ? state->current_qindex
            : av1_get_qindex_for_segment(state, segment);
        tx_type = DCT_DCT;
        set_type = av1_ext_tx_set_type(
            tx_size, 0, state->frame->reduced_tx_set_used);
        if (qindex != 0 && qwav1_num_ext_tx_set[set_type] > 1) {
            int eset = av1_get_ext_tx_set(
                tx_size, 0, state->frame->reduced_tx_set_used);
            int square = qwav1_txsize_sqr_map[tx_size];
            if (eset != 0) {
                int symbol = qwimage_range_read_symbol(
                    &state->range,
                    state->cdf.intra_ext_tx_cdf[eset][square][intra_mode],
                    qwav1_num_ext_tx_set[set_type]);
                tx_type = qwav1_ext_tx_inv[set_type][symbol];
            }
        }
    } else {
        static const int uv_tx_type_lookup[13] = {
            DCT_DCT, ADST_DCT, DCT_ADST, DCT_DCT, ADST_ADST, ADST_DCT,
            DCT_ADST, DCT_ADST, ADST_DCT, ADST_ADST, ADST_DCT, DCT_ADST,
            ADST_ADST
        };
        static const int ext_tx_used[4][QWAV1_TX_TYPES] = {
            { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
            { 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0 },
            { 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0 },
            { 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0 }
        };
        int m = intra_mode < 13 ? intra_mode : DC_PRED;
        int set_type = av1_ext_tx_set_type(
            tx_size, 0, state->frame->reduced_tx_set_used);
        tx_type = uv_tx_type_lookup[m];
        if (set_type > 3 || !ext_tx_used[set_type][tx_type])
            tx_type = DCT_DCT;
    }
    state->tx_type = tx_type;
    tx_class = qwav1_tx_type_class[tx_type];
    scan = qwav1_scan_orders[tx_size][tx_type].scan;

    eob_multi_size = qwav1_txsize_log2_minus4[tx_size];
    eob_multi_ctx = tx_class == 0 ? 0 : 1;
#ifdef QWAV1_TRACE
    fprintf(stderr,
            "av1: eobpre p=%d tx=%d q_ctx=%d pt=%d ms=%d mc=%d txc=%d "
            "txbctx=%d tell=%zu\n",
            plane, tx_size, state->q_ctx, plane_type, eob_multi_size,
            eob_multi_ctx, tx_class, txb_ctx.txb_skip_ctx,
            qwimage_range_tell(&state->range));
#endif
    {
        uint16_t *cdf;
        int nsyms;
        if (eob_multi_size == 0) {
            cdf = &state->cdf.eob_multi16_cdf[state->q_ctx][plane_type]
                                            [eob_multi_ctx][0];
            nsyms = 5;
        } else if (eob_multi_size == 1) {
            cdf = &state->cdf.eob_multi32_cdf[state->q_ctx][plane_type]
                                            [eob_multi_ctx][0];
            nsyms = 6;
        } else if (eob_multi_size == 2) {
            cdf = &state->cdf.eob_multi64_cdf[state->q_ctx][plane_type]
                                            [eob_multi_ctx][0];
            nsyms = 7;
        } else if (eob_multi_size == 3) {
            cdf = &state->cdf.eob_multi128_cdf[state->q_ctx][plane_type]
                                             [eob_multi_ctx][0];
            nsyms = 8;
        } else if (eob_multi_size == 4) {
            cdf = &state->cdf.eob_multi256_cdf[state->q_ctx][plane_type]
                                             [eob_multi_ctx][0];
            nsyms = 9;
        } else if (eob_multi_size == 5) {
            cdf = &state->cdf.eob_multi512_cdf[state->q_ctx][plane_type]
                                             [eob_multi_ctx][0];
            nsyms = 10;
        } else {
            cdf = &state->cdf.eob_multi1024_cdf[state->q_ctx][plane_type]
                                              [eob_multi_ctx][0];
            nsyms = 11;
        }
        eob_pt = qwimage_range_read_symbol(&state->range, cdf,
                                           nsyms) + 1;
    }
    {
        int offset_bits = qwav1_eob_offset_bits[eob_pt];
        if (offset_bits > 0) {
            int eob_ctx = eob_pt - 3;
            int bit = qwimage_range_read_symbol(
                &state->range,
                &state->cdf.eob_extra_cdf[state->q_ctx][txs_ctx][plane_type]
                                         [eob_ctx][0], 2);
            if (bit) eob_extra += 1 << (offset_bits - 1);
            for (int index = 1; index < offset_bits; ++index) {
                bit = qwimage_range_read_bit(&state->range);
                if (bit) eob_extra += 1 << (offset_bits - 1 - index);
            }
        }
    }
    {
        int eob = qwav1_eob_group_start[eob_pt];
        if (eob > 2) eob += eob_extra;
        if (eob <= 0 || eob > width * height) {
            return 0;
        }
        state->eob = eob;
        if ((unsigned)eob > state->max_eob) state->max_eob = (unsigned)eob;
#ifdef QWAV1_TRACE
        if (state->tx_blocks < 12)
            fprintf(stderr,
                    "av1: tx p=%d tx=%d eob_pt=%d eob=%d tell=%zu\n", plane,
                    tx_size, eob_pt, eob, qwimage_range_tell(&state->range));
#endif
    }
    {
        int qindex = state->frame->delta_q_present
            ? state->current_qindex
            : av1_get_qindex_for_segment(state, segment);
        int bd_index = state->bit_depth == 8 ? 0 :
                       (state->bit_depth == 10 ? 1 : 2);
        int dc_delta = plane == 0 ? state->frame->quant.delta_q_y_dc :
            (plane == 1 ? state->frame->quant.delta_q_u_dc :
             state->frame->quant.delta_q_v_dc);
        int ac_delta = plane == 0 ? 0 :
            (plane == 1 ? state->frame->quant.delta_q_u_ac :
             state->frame->quant.delta_q_v_ac);
        int qdc = QWAV1_MAX(0, QWAV1_MIN(255, qindex + dc_delta));
        int qac = QWAV1_MAX(0, QWAV1_MIN(255, qindex + ac_delta));
        dequant_dc = qwav1_dc_qlookup[bd_index][qdc];
        dequant_ac = qwav1_ac_qlookup[bd_index][qac];
        if (getenv("DQ2"))
            fprintf(stderr,
                    "DQ2 plane=%d q=%d qdc=%d qac=%d dc=%d ac=%d\n", plane,
                    qindex, qdc, qac, (int)dequant_dc, (int)dequant_ac);
    }

    /* EOB coefficient. */
    {
        int c = state->eob - 1;
        int pos = scan[c];
        int coeff_ctx;
        int level;
        if (c == 0) coeff_ctx = 0;
        else if (c <= ((width << bhl) >> 3)) coeff_ctx = 1;
        else if (c <= ((width << bhl) >> 2)) coeff_ctx = 2;
        else coeff_ctx = 3;
        level = qwimage_range_read_symbol(
            &state->range,
            &state->cdf.coeff_base_eob_cdf[state->q_ctx][txs_ctx][plane_type]
                                           [coeff_ctx][0], 3) + 1;
        if (level > 2) {
            int br_ctx = av1_br_ctx_eob(pos, bhl, tx_class);
            uint16_t *cdf = &state->cdf.coeff_br_cdf
                [state->q_ctx][QWAV1_MIN(txs_ctx, TX_32X32)][plane_type]
                [br_ctx][0];
            for (int idx = 0; idx < QWAV1_COEFF_BASE_RANGE; idx += 3) {
                int k = qwimage_range_read_symbol(&state->range, cdf, 4);
                level += k;
                if (k < 3) break;
            }
        }
        levels[av1_padded_index(pos, bhl)] = (uint8_t)level;
    }

    if (state->eob > 1) {
        for (int c = state->eob - 2; c >= 1; --c) {
            int pos = scan[c];
            int coeff_ctx = tx_class == 0
                ? av1_lower_levels_ctx_2d(levels, pos, bhl, tx_size)
                : av1_lower_levels_ctx(levels, pos, bhl, tx_size, tx_class);
            int level = qwimage_range_read_symbol(
                &state->range,
                &state->cdf.coeff_base_cdf[state->q_ctx][txs_ctx][plane_type]
                                           [coeff_ctx][0], 4);
            if (level > 2) {
                int br_ctx = tx_class == 0
                    ? av1_br_ctx_2d(levels, pos, bhl)
                    : av1_br_ctx(levels, pos, bhl, tx_class);
                uint16_t *cdf = &state->cdf.coeff_br_cdf
                    [state->q_ctx][QWAV1_MIN(txs_ctx, TX_32X32)][plane_type]
                    [br_ctx][0];
                for (int idx = 0; idx < QWAV1_COEFF_BASE_RANGE; idx += 3) {
                    int k = qwimage_range_read_symbol(&state->range,
                                                      cdf, 4);
                    level += k;
                    if (k < 3) break;
                }
            }
            levels[av1_padded_index(pos, bhl)] = (uint8_t)level;
        }
        {
            int pos = scan[0];
            int coeff_ctx = av1_lower_levels_ctx(levels, pos, bhl, tx_size,
                                                 tx_class);
            int level = qwimage_range_read_symbol(
                &state->range,
                &state->cdf.coeff_base_cdf[state->q_ctx][txs_ctx][plane_type]
                                           [coeff_ctx][0], 4);
            if (level > 2) {
                int br_ctx = av1_br_ctx(levels, pos, bhl, tx_class);
                uint16_t *cdf = &state->cdf.coeff_br_cdf
                    [state->q_ctx][QWAV1_MIN(txs_ctx, TX_32X32)][plane_type]
                    [br_ctx][0];
                for (int idx = 0; idx < QWAV1_COEFF_BASE_RANGE; idx += 3) {
                    int k = qwimage_range_read_symbol(&state->range,
                                                      cdf, 4);
                    level += k;
                    if (k < 3) break;
                }
            }
            levels[av1_padded_index(pos, bhl)] = (uint8_t)level;
        }
    }

    memset(state->coeffs, 0, sizeof(state->coeffs));
    {
        const int16_t *iqm = tx_type >= IDTX
                                 ? NULL
                                 : av1_get_iqmatrix(state->frame, plane,
                                                    tx_size);
    for (int c = 0; c < state->eob; ++c) {
        int pos = scan[c];
        int level = levels[av1_padded_index(pos, bhl)];
        int sign;
        int64_t dq;
        int dqv;
        if (!level) continue;
        if (c == 0) {
            sign = qwimage_range_read_symbol(
                &state->range,
                &state->cdf.dc_sign_cdf[state->q_ctx][plane_type]
                                       [txb_ctx.dc_sign_ctx][0], 2);
        } else {
            sign = qwimage_range_read_bit(&state->range);
        }
        if (level >= QWAV1_MAX_BASE_BR_RANGE) level += av1_read_golomb(&state->range);
        if (c == 0) dc_val = sign ? -level : level;
        level &= 0xfffff;
        cul_level += level;
        dqv = c == 0 ? dequant_dc : dequant_ac;
        if (iqm)
            dqv = (iqm[pos] * dqv + (1 << 4)) >> 5;
        if (getenv("QMDBG") && plane == 0 && c < 3 && above_col == 2 &&
            left_row == 2)
            fprintf(stderr,
                    "QMDBG c=%d pos=%d tx=%d dc=%d ac=%d i0=%d iqm=%d level=%d "
                    "dqv=%d\n",
                    c, pos, tx_size, dequant_dc, dequant_ac,
                    iqm ? (int)iqm[0] : -1, iqm ? 1 : 0, level, dqv);
        dq = (int64_t)level * dqv;
        dq = (dq & 0xffffff) >> shift;
        if (sign) dq = -dq;
        state->coeffs[pos] = (int32_t)dq;
    }
    }
    cul_level = QWAV1_MIN(QWAV1_COEFF_CONTEXT_MASK, cul_level);
    cul_level += ((dc_val < 0) + ((dc_val > 0) << 1)) << QWAV1_COEFF_CONTEXT_BITS;
    *out_cul_level = cul_level;
    return 1;
}

static void av1_set_entropy_contexts(QwAv1DecoderState *state, int plane,
                                     int tx_size, int cul_level, int col,
                                     int row)
{
    int w = qwav1_tx_size_wide_unit[tx_size];
    int h = qwav1_tx_size_high_unit[tx_size];
    for (int index = 0; index < w; ++index)
        state->above_entropy[plane][col + index] = (uint8_t)cul_level;
    for (int index = 0; index < h; ++index)
        state->left_entropy[plane][row + index] = (uint8_t)cul_level;
}

static void av1_reset_entropy_context(QwAv1DecoderState *state, int row,
                                      int col, int bsize, int is_chroma_ref)
{
    for (int plane = 0; plane < state->num_planes; ++plane) {
        int ssx = plane ? state->seq->subsampling_x : 0;
        int ssy = plane ? state->seq->subsampling_y : 0;
        int plane_bsize;
        int w;
        int h;
        int plane_col;
        int plane_row;
        if (plane && !is_chroma_ref) break;
        plane_bsize = qwav1_get_plane_block_size(bsize, ssx, ssy);
        if (plane_bsize == BLOCK_INVALID) continue;
        w = qwav1_mi_size_wide[plane_bsize];
        h = qwav1_mi_size_high[plane_bsize];
        plane_col = col >> ssx;
        plane_row = row >> ssy;
        for (int index = 0; index < w; ++index)
            state->above_entropy[plane][plane_col + index] = 0;
        for (int index = 0; index < h; ++index)
            state->left_entropy[plane][plane_row + index] = 0;
    }
}

static int av1_decode_partition(QwAv1DecoderState *state, int row, int col,
                                int bsize);

static int av1_ceil_log2(int v)
{
    int l = 0;
    while ((1 << l) < v) ++l;
    return l;
}

static int av1_read_uniform(QwAv1DecoderState *state, int n)
{
    int l = 0, m, v;
    if (n <= 1) return 0;
    l = av1_ceil_log2(n);
    m = (1 << l) - n;
    v = qwimage_range_read_literal(&state->range, (unsigned)(l - 1));
    return v < m ? v : ((v << 1) - m + qwimage_range_read_bit(&state->range));
}

static void av1_palette_add(uint16_t *cache, int *n, uint16_t v)
{
    if (*n > 0 && cache[*n - 1] == v) return;
    cache[(*n)++] = v;
}

static int av1_palette_cache(QwAv1DecoderState *state, int row, int col,
                             int plane, uint16_t *cache)
{
    QwAv1BlockInfo *above = NULL;
    QwAv1BlockInfo *left = NULL;
    const uint16_t *ac = NULL;
    const uint16_t *lc = NULL;
    int an = 0, ln = 0, ai, li, n = 0;
    if (av1_avail_up(state, row) && ((row * 4) % 64) != 0)
        above = av1_block_at(state, row - 1, col);
    if (av1_avail_left(state, col)) left = av1_block_at(state, row, col - 1);
    if (above && above->bsize) an = above->palette_size[plane != 0];
    if (left && left->bsize) ln = left->palette_size[plane != 0];
    if (an == 0 && ln == 0) return 0;
    ai = plane * 8;
    li = plane * 8;
    ac = above ? above->palette_colors : NULL;
    lc = left ? left->palette_colors : NULL;
    while (an > 0 && ln > 0) {
        uint16_t va = ac[ai], vl = lc[li];
        if (vl < va) {
            av1_palette_add(cache, &n, vl);
            ++li;
            --ln;
        } else {
            av1_palette_add(cache, &n, va);
            ++ai;
            --an;
            if (vl == va) {
                ++li;
                --ln;
            }
        }
    }
    while (an-- > 0) av1_palette_add(cache, &n, ac[ai++]);
    while (ln-- > 0) av1_palette_add(cache, &n, lc[li++]);
    if (getenv("PALDBG") && row == 0)
        fprintf(stderr, "OURCACHE col=%d nc=%d c=%d,%d,%d,%d tell=%d\n", col,
                n, cache[0], cache[1], cache[2], cache[3],
                (int)qwimage_range_tell(&state->range));
    return n;
}

static void av1_merge_colors(uint16_t *colors, const uint16_t *cached, int n,
                             int nc)
{
    int ci = 0, ti = nc;
    if (nc == 0) return;
    for (int i = 0; i < n; ++i) {
        if (ci < nc && (ti >= n || cached[ci] <= colors[ti]))
            colors[i] = cached[ci++];
        else
            colors[i] = colors[ti++];
    }
}

static void av1_read_palette_colors_y(QwAv1DecoderState *state, int row,
                                      int col, uint16_t *colors, int n,
                                      int bd)
{
    uint16_t cache[16], cached[8];
    int nc = av1_palette_cache(state, row, col, 0, cache);
    int idx = 0;
    for (int i = 0; i < nc && idx < n; ++i)
        if (qwimage_range_read_bit(&state->range)) cached[idx++] = cache[i];
    if (idx < n) {
        int n_cached = idx;
        colors[idx++] = (uint16_t)qwimage_range_read_literal(&state->range,
                                                             (unsigned)bd);
        if (idx < n) {
            int bits = (bd - 3) + qwimage_range_read_literal(&state->range, 2);
            int range = (1 << bd) - colors[idx - 1] - 1;
            for (; idx < n; ++idx) {
                int delta =
                    qwimage_range_read_literal(&state->range, (unsigned)bits) +
                    1;
                int val = colors[idx - 1] + delta;
                if (val > (1 << bd) - 1) val = (1 << bd) - 1;
                colors[idx] = (uint16_t)val;
                range -= val - colors[idx - 1];
                if (range < 0) range = 0;
                {
                    int min_bits = av1_ceil_log2(range);
                    if (min_bits < bits) bits = min_bits;
                }
            }
        }
        av1_merge_colors(colors, cached, n, n_cached);
    } else {
        for (int i = 0; i < n; ++i) colors[i] = cached[i];
    }
}

static void av1_read_palette_colors_uv(QwAv1DecoderState *state, int row,
                                       int col, uint16_t *colors, int n,
                                       int bd)
{
    uint16_t cache[16], cached[8];
    uint16_t *u = colors + 8;
    uint16_t *v = colors + 16;
    int nc = av1_palette_cache(state, row, col, 1, cache);
    int idx = 0;
    for (int i = 0; i < nc && idx < n; ++i)
        if (qwimage_range_read_bit(&state->range)) cached[idx++] = cache[i];
    if (idx < n) {
        int n_cached = idx;
        u[idx++] = (uint16_t)qwimage_range_read_literal(&state->range,
                                                        (unsigned)bd);
        if (idx < n) {
            int bits = (bd - 3) + qwimage_range_read_literal(&state->range, 2);
            int range = (1 << bd) - u[idx - 1];
            for (; idx < n; ++idx) {
                int delta =
                    qwimage_range_read_literal(&state->range, (unsigned)bits);
                int val = u[idx - 1] + delta;
                if (val > (1 << bd) - 1) val = (1 << bd) - 1;
                u[idx] = (uint16_t)val;
                range -= val - u[idx - 1];
                if (range < 0) range = 0;
                {
                    int min_bits = av1_ceil_log2(range);
                    if (min_bits < bits) bits = min_bits;
                }
            }
        }
        av1_merge_colors(u, cached, n, n_cached);
    } else {
        for (int i = 0; i < n; ++i) u[i] = cached[i];
    }
    if (qwimage_range_read_bit(&state->range)) {
        int bits = (bd - 4) + qwimage_range_read_literal(&state->range, 2);
        int maxv = 1 << bd;
        v[0] = (uint16_t)qwimage_range_read_literal(&state->range,
                                                    (unsigned)bd);
        for (int i = 1; i < n; ++i) {
            int delta =
                qwimage_range_read_literal(&state->range, (unsigned)bits);
            if (delta && qwimage_range_read_bit(&state->range)) delta = -delta;
            {
                int val = v[i - 1] + delta;
                if (val < 0) val += maxv;
                if (val >= maxv) val -= maxv;
                v[i] = (uint16_t)val;
            }
        }
    } else {
        for (int i = 0; i < n; ++i)
            v[i] = (uint16_t)qwimage_range_read_literal(&state->range,
                                                        (unsigned)bd);
    }
}

static int av1_palette_color_ctx(const uint8_t *map, int stride, int r, int c,
                                 int n, uint8_t *order)
{
    static const int lookup[9] = { -1, -1, 0, -1, -1, 4, 3, 2, 1 };
    static const int weights[3] = { 2, 1, 2 };
    static const int mult[3] = { 1, 2, 2 };
    int neighbors[3];
    int scores[18] = { 0 };
    int inv[8];
    int hash = 0;
    neighbors[0] = (c - 1 >= 0) ? map[r * stride + c - 1] : -1;
    neighbors[1] = (c - 1 >= 0 && r - 1 >= 0) ? map[(r - 1) * stride + c - 1]
                                              : -1;
    neighbors[2] = (r - 1 >= 0) ? map[(r - 1) * stride + c] : -1;
    for (int i = 0; i < 3; ++i)
        if (neighbors[i] >= 0) scores[neighbors[i]] += weights[i];
    for (int i = 0; i < 8; ++i) {
        order[i] = (uint8_t)i;
        inv[i] = i;
    }
    for (int i = 0; i < 3; ++i) {
        int max = scores[i], max_idx = i;
        for (int j = i + 1; j < n; ++j)
            if (scores[j] > max) {
                max = scores[j];
                max_idx = j;
            }
        if (max_idx != i) {
            int ms = scores[max_idx];
            uint8_t mo = order[max_idx];
            for (int k = max_idx; k > i; --k) {
                scores[k] = scores[k - 1];
                order[k] = order[k - 1];
                inv[order[k]] = k;
            }
            scores[i] = ms;
            order[i] = mo;
            inv[order[i]] = i;
        }
    }
    for (int i = 0; i < 3; ++i) hash += scores[i] * mult[i];
    (void)inv;
    if (hash < 0 || hash > 8 || lookup[hash] < 0) {
        fprintf(stderr,
                "BADCTX r=%d c=%d n=%d hash=%d neigh=%d,%d,%d scores=%d,%d,%d\n",
                r, c, n, hash, neighbors[0], neighbors[1], neighbors[2],
                scores[0], scores[1], scores[2]);
        abort();
    }
    return lookup[hash];
}

static void av1_palette_canary(const uint8_t *map, int w, int h, int plane,
                              int row, int col)
{
    size_t n = (size_t)w * h;
    for (int i = 0; i < 32; ++i)
        if (map[n + i] != 0xA5) {
            fprintf(stderr, "BADCAN plane=%d row=%d col=%d w=%d h=%d off=%d\n",
                    plane, row, col, w, h, i);
            abort();
        }
}

static void av1_decode_palette_tokens(QwAv1DecoderState *state,
                                      QwAv1BlockInfo *info, int row, int col,
                                      int plane, uint8_t *map, int w, int h,
                                      int bd)
{
    int n = info->palette_size[plane != 0];
    int stride = w;
    int rows = h;
    int cols = w;
    {
        int ssx = plane ? state->seq->subsampling_x : 0;
        int ssy = plane ? state->seq->subsampling_y : 0;
        QwAv1Plane *p = &state->image.planes[plane];
        int x0 = (col * 4) >> ssx;
        int y0 = (row * 4) >> ssy;
        if (x0 + cols > p->width) cols = p->width - x0;
        if (y0 + rows > p->height) rows = p->height - y0;
        if (cols < 0) cols = 0;
        if (rows < 0) rows = 0;
    }
    (void)bd;
    if (cols <= 0 || rows <= 0) return;
    map[0] = (uint8_t)av1_read_uniform(state, n);
    for (int i = 1; i < rows + cols - 1; ++i) {
        int j0 = i < cols ? i : cols - 1;
        int j1 = i - rows + 1;
        if (j1 < 0) j1 = 0;
        for (int j = j0; j >= j1; --j) {
            uint8_t order[8];
            int r = i - j;
            int ctx = av1_palette_color_ctx(map, stride, r, j, n, order);
            uint16_t *pal_cdf =
                plane ? state->cdf.palette_uv_color_index_cdf[n - 2][ctx]
                      : state->cdf.palette_y_color_index_cdf[n - 2][ctx];
            int idx = qwimage_range_read_symbol(
                &state->range,
                pal_cdf, n);
            if (r < 0 || r >= h || j < 0 || j >= w) {
                fprintf(stderr, "BADMAP r=%d c=%d h=%d w=%d n=%d idx=%d\n", r,
                        j, h, w, n, idx);
                abort();
            }
            map[r * stride + j] = order[idx];
        }
    }
    /* Replicate the visible region into the full block grid, matching the
     * reference decoder's behaviour for partially visible blocks. */
    for (int i = 0; i < rows; ++i)
        for (int j = cols; j < stride; ++j)
            map[i * stride + j] = map[i * stride + cols - 1];
    for (int i = rows; i < h; ++i)
        memcpy(map + (size_t)i * stride, map + (size_t)(rows - 1) * stride,
               (size_t)stride);
}

static void av1_palette_predict(QwAv1DecoderState *state, QwAv1BlockInfo *info,
                                int row, int col, int bsize,
                                const uint8_t *map_y, int stride_y,
                                const uint8_t *map_uv, int stride_uv)
{
    if (getenv("NOPAINT")) return;
    int plane_w[3], plane_h[3];
    for (int plane = 0; plane < state->num_planes; ++plane) {
        int ssx = plane ? state->seq->subsampling_x : 0;
        int ssy = plane ? state->seq->subsampling_y : 0;
        QwAv1Plane *p = &state->image.planes[plane];
        int x0 = (col * 4) >> ssx;
        int y0 = (row * 4) >> ssy;
        int w = qwav1_block_size_wide[bsize] >> ssx;
        int h = qwav1_block_size_high[bsize] >> ssy;
        const uint8_t *map = plane ? map_uv : map_y;
        int stride = plane ? stride_uv : stride_y;
        if (info->palette_size[plane ? 1 : 0] == 0) continue;
        if (x0 + w > p->width) w = p->width - x0;
        if (y0 + h > p->height) h = p->height - y0;
        if (w <= 0 || h <= 0) continue;
        if (getenv("PALDBG") && row == 0 && col == 0 && plane == 0) {
            fprintf(stderr, "PALDBG bsize=%d n=%d w=%d h=%d colors=", bsize,
                    info->palette_size[0], w, h);
            for (int k = 0; k < info->palette_size[0]; ++k)
                fprintf(stderr, "%d,", info->palette_colors[k]);
            fprintf(stderr, " map0=%d,%d,%d,%d\n", map[0], map[1], map[2],
                    map[3]);
        }
        for (int i = 0; i < h; ++i) {
            for (int j = 0; j < w; ++j) {
                int idx = map[i * stride + j];
                int cidx = (plane == 0) ? idx : (plane == 1 ? 8 + idx
                                                           : 16 + idx);
                if (x0 + j >= p->width || y0 + i >= p->height || cidx < 0 ||
                    cidx >= 24) {
                    fprintf(stderr,
                            "BADPRED pl=%d x=%d y=%d w=%d h=%d cidx=%d\n", plane,
                            x0 + j, y0 + i, p->width, p->height, cidx);
                    abort();
                }
                p->data[(size_t)(y0 + i) * p->stride + x0 + j] =
                    info->palette_colors[cidx];
            }
        }
        plane_w[plane] = w;
        plane_h[plane] = h;
    }
    (void)plane_w;
    (void)plane_h;
}



static int av1_neg_deinterleave(int diff, int ref, int max)
{
    if (!ref) return diff;
    if (ref >= (max - 1)) return max - diff - 1;
    if (2 * ref < max) {
        if (diff <= 2 * ref) {
            if (diff & 1) return ref + ((diff + 1) >> 1);
            return ref - (diff >> 1);
        }
        return diff;
    }
    if (diff <= 2 * (max - ref - 1)) {
        if (diff & 1) return ref + ((diff + 1) >> 1);
        return ref - (diff >> 1);
    }
    return max - (diff + 1);
}

static void av1_spatial_seg_pred(QwAv1DecoderState *state, int row, int col,
                                 int *cdf_num, int *pred)
{
    const QwAv1BlockInfo *ul = NULL, *up = NULL, *left = NULL;
    int prev_ul = -1, prev_u = -1, prev_l = -1;
    if (row > 0 && col > 0) ul = av1_block_at(state, row - 1, col - 1);
    if (row > 0) up = av1_block_at(state, row - 1, col);
    if (col > 0) left = av1_block_at(state, row, col - 1);
    if (ul) prev_ul = ul->segment_id;
    if (up) prev_u = up->segment_id;
    if (left) prev_l = left->segment_id;
    if (prev_ul < 0)
        *cdf_num = 0;
    else if (prev_ul == prev_u && prev_ul == prev_l)
        *cdf_num = 2;
    else if (prev_ul == prev_u || prev_ul == prev_l || prev_u == prev_l)
        *cdf_num = 1;
    else
        *cdf_num = 0;
    if (prev_u < 0) {
        *pred = prev_l < 0 ? 0 : prev_l;
        return;
    }
    if (prev_l < 0) {
        *pred = prev_u;
        return;
    }
    *pred = (prev_ul == prev_u) ? prev_u : prev_l;
}

static int av1_read_segment_id(QwAv1DecoderState *state, int cdf_num, int pred,
                               int skip)
{
    int max_seg = state->frame->segmentation.last_active_segid + 1;
    int coded, segment_id;
    if (skip) return pred;
    coded = (int)qwimage_range_read_symbol(
        &state->range, state->cdf.spatial_pred_seg_cdf[cdf_num], 8);
    segment_id = av1_neg_deinterleave(coded, pred, max_seg);
    if (segment_id < 0 || segment_id >= QWAV1_MAX_SEGMENTS) segment_id = 0;
    return segment_id;
}

static int av1_seg_skip_enabled(QwAv1DecoderState *state, int segment)
{
    return state->frame->segmentation.feature_enabled[segment][6];
}

#define QWAV1_MV_CLASSES 11
#define QWAV1_MV_CLASS0_SIZE 2
#define QWAV1_MV_FP_SIZE 4
#define QWAV1_MV_JOINTS 4

static int av1_read_mv_component(QwAv1DecoderState *state,
                                 QwAv1NmvComponent *comp, int use_subpel,
                                 int usehp)
{
    int sign = (int)qwimage_range_read_symbol(&state->range, comp->sign_cdf, 2);
    int mv_class = (int)qwimage_range_read_symbol(
        &state->range, comp->classes_cdf, QWAV1_MV_CLASSES);
    int class0 = mv_class == 0;
    int mag;
    int d;
    int fr;
    int hp;
    if (class0) {
        d = (int)qwimage_range_read_symbol(&state->range, comp->class0_cdf,
                                           QWAV1_MV_CLASS0_SIZE);
        mag = 0;
    } else {
        int n = mv_class + 0; /* CLASS0_BITS == 1 */
        d = 0;
        for (int i = 0; i < n; ++i)
            d |= (int)qwimage_range_read_symbol(&state->range,
                                                comp->bits_cdf[i], 2)
                 << i;
        mag = QWAV1_MV_CLASS0_SIZE << (mv_class + 2);
    }
    if (use_subpel) {
        fr = (int)qwimage_range_read_symbol(
            &state->range, class0 ? comp->class0_fp_cdf[d] : comp->fp_cdf,
            QWAV1_MV_FP_SIZE);
        hp = usehp ? (int)qwimage_range_read_symbol(
                         &state->range,
                         class0 ? comp->class0_hp_cdf : comp->hp_cdf, 2)
                   : 1;
    } else {
        fr = 3;
        hp = 1;
    }
    mag += ((d << 3) | (fr << 1) | hp) + 1;
    return sign ? -mag : mag;
}

static void av1_read_mv(QwAv1DecoderState *state, QwAv1NmvContext *ctx,
                        int ref_row, int ref_col, int use_subpel, int usehp,
                        int *out_row, int *out_col)
{
    int joint = (int)qwimage_range_read_symbol(&state->range, ctx->joints_cdf,
                                               QWAV1_MV_JOINTS);
    int dr = 0;
    int dc = 0;
    if (joint == 2 || joint == 3)
        dr = av1_read_mv_component(state, &ctx->comps[0], use_subpel, usehp);
    if (joint == 1 || joint == 3)
        dc = av1_read_mv_component(state, &ctx->comps[1], use_subpel, usehp);
    *out_row = ref_row + dr;
    *out_col = ref_col + dc;
}

static int av1_decode_block(QwAv1DecoderState *state, int row, int col,
                            int bsize, int partition)
{
    QwAv1BlockInfo info;
    QwAv1BlockInfo *above = av1_avail_up(state, row)
        ? av1_block_at(state, row - 1, col) : NULL;
    if (getenv("BLKDBG") && row < 4 && col < 12)
        fprintf(stderr, "OURBLK %d %d bs=%d part=%d tell=%d\n", row, col,
                bsize, partition, (int)qwimage_range_tell(&state->range));
    QwAv1BlockInfo *left = av1_avail_left(state, col)
        ? av1_block_at(state, row, col - 1) : NULL;
    int num_planes = state->num_planes;
    int skip;
    int segment;
    int angle_delta_y = 0;
    int angle_delta_uv = 0;
    (void)partition;

    if (getenv("BLKPOS") && row >= 16)
        fprintf(stderr, "BLKPOS enter row=%d col=%d bs=%d\n", row, col, bsize);
    memset(&info, 0, sizeof(info));
    info.coded = 1;
    info.bsize = (uint8_t)bsize;
    info.segment_id = 0;
    info.qindex = (int16_t)state->current_qindex;
    ++state->blocks_decoded;
#ifdef QWAV1_TRACE
    if (state->blocks_decoded < 40)
        fprintf(stderr, "av1: block %u at %d,%d bsize=%d\n",
                state->blocks_decoded, row, col, bsize);
#endif

    if (getenv("BLKTRACE"))
        fprintf(stderr, "OBLK %d %d bs=%d tell=%zu\n", row, col, bsize,
                qwimage_range_tell(&state->range));
    segment = 0;
    {
        int seg_cdf_num = 0, seg_pred = 0;
        int seg_enabled = state->frame->segmentation.enabled;
        if (seg_enabled) {
            av1_spatial_seg_pred(state, row, col, &seg_cdf_num, &seg_pred);
            if (state->frame->segmentation.segid_preskip)
                segment = av1_read_segment_id(state, seg_cdf_num, seg_pred, 0);
        }
        if (seg_enabled && av1_seg_skip_enabled(state, segment)) {
            skip = 1;
        } else {
            skip = qwimage_range_read_symbol(
                &state->range,
                state->cdf.skip_txfm_cdf[(above && above->skip) +
                                         (left && left->skip)],
                2);
        }
        if (seg_enabled && !state->frame->segmentation.segid_preskip)
            segment = av1_read_segment_id(state, seg_cdf_num, seg_pred, skip);
    }
    if (getenv("SKIPDBG") && row == 32 && col == 0)
        fprintf(stderr, "SKIPDBG above=%d left=%d ctx=%d skip=%d tell=%zu\n",
                above ? above->skip : -1, left ? left->skip : -1,
                (above && above->skip) + (left && left->skip), skip,
                qwimage_range_tell(&state->range));
    info.skip = (uint8_t)skip;
    info.segment_id = (uint8_t)segment;
    if (state->frame->segmentation.enabled)
        info.qindex = (int16_t)av1_get_qindex_for_segment(state, segment);
    if (getenv("SEGDBG") && row == 0)
        fprintf(stderr, "SEGDBG col=%d seg=%d q=%d skip=%d tell=%zu\n", col,
                segment, (int)info.qindex, skip,
                qwimage_range_tell(&state->range));
    if (getenv("SEGCOUNT") && skip)
        fprintf(stderr, "SEGCOUNT skip at row=%d col=%d bs=%d\n", row, col,
                bsize);

    if (getenv("PARTDBG") && row == 0 && col == 4)
        fprintf(stderr, "OURFIELD pre_mode tell=%d\n",
                (int)qwimage_range_tell(&state->range));
    /* CDEF unit strength. */
    if (!state->frame->coded_lossless && !state->frame->allow_intrabc &&
        state->frame->cdef_bits > 0) {
        int sb_mask = state->sb_size4 - 1;
        int in_sb = (row & sb_mask) == 0 && (col & sb_mask) == 0;
        int cdef_size = 16;
        int index = state->sb_size4 == 32
            ? (((col & 16) != 0) + 2 * ((row & 16) != 0)) : 0;
        if (in_sb) {
            state->cdef_transmitted[0] = 0;
            state->cdef_transmitted[1] = 0;
            state->cdef_transmitted[2] = 0;
            state->cdef_transmitted[3] = 0;
        }
        if (!state->cdef_transmitted[index] && !skip) {
            int strength = qwimage_range_read_literal(
                &state->range, (unsigned)state->frame->cdef_bits);
            QwAv1BlockInfo *unit = av1_block_at(
                state, row & ~(cdef_size - 1), col & ~(cdef_size - 1));
            unit->cdef_strength = (int8_t)strength;
            if (state->cdef_idx) {
                int base_r = row & ~(cdef_size - 1);
                int base_c = col & ~(cdef_size - 1);
                for (int i = base_r; i < base_r + cdef_size && i < state->mi_rows;
                     i += cdef_size)
                    for (int j = base_c;
                         j < base_c + cdef_size && j < state->mi_cols;
                         j += cdef_size)
                        state->cdef_idx[(size_t)i * state->mi_stride + j] =
                            (int8_t)strength;
            }
            state->cdef_transmitted[index] = 1;
        }
    }

    /* Delta q (frame-level delta_q_present). */
    if (state->frame->delta_q_present) {
        int sb_mask = state->sb_size4 - 1;
        if ((bsize != (state->seq->use_128x128_superblock
                           ? BLOCK_128X128 : BLOCK_64X64) || !skip) &&
            (col & sb_mask) == 0 && (row & sb_mask) == 0) {
            int abs = qwimage_range_read_symbol(&state->range,
                                                state->cdf.delta_q_cdf, 4);
            if (abs >= 3) {
                int rem_bits = qwimage_range_read_literal(&state->range, 3) + 1;
                int threshold = (1 << rem_bits) + 1;
                abs = qwimage_range_read_literal(&state->range,
                                                 (unsigned)rem_bits) + threshold;
            }
            if (abs) {
                int sign = qwimage_range_read_bit(&state->range);
                abs = sign ? -abs : abs;
            }
            if (getenv("DQDBG"))
                fprintf(stderr, "DQDBG row=%d col=%d abs=%d cur=%d res=%d\n",
                        row, col, abs, state->current_qindex,
                        state->frame->delta_q_res);
            state->current_qindex += abs * state->frame->delta_q_res;
            state->current_qindex = QWAV1_MAX(1, QWAV1_MIN(255,
                                                           state->current_qindex));
            info.qindex = (int16_t)state->current_qindex;
        }
    }

    info.use_intrabc = 0;
    if (state->frame->allow_intrabc) {
        int use = (int)qwimage_range_read_symbol(
            &state->range, state->cdf.intrabc_cdf, 2);
        info.use_intrabc = (uint8_t)use;
        if (getenv("INTRABC") && row < 8 && col < 16)
            fprintf(stderr, "INTRABCF r=%d c=%d use=%d tell=%zu\n", row, col,
                    use, qwimage_range_tell(&state->range));
        if (use) {
            int ref_row = 0;
            int ref_col = 0;
            int dv_row;
            int dv_col;
            QwAv1BlockInfo *cand[2];
            cand[0] = above;
            cand[1] = left;
            for (int k = 0; k < 2; ++k) {
                if (cand[k] && cand[k]->use_intrabc) {
                    ref_row = cand[k]->dv_row;
                    ref_col = cand[k]->dv_col;
                    break;
                }
            }
            av1_read_mv(state, &state->ndvc, ref_row, ref_col, 0, 0, &dv_row,
                        &dv_col);
            info.dv_row = (int16_t)dv_row;
            info.dv_col = (int16_t)dv_col;
            info.mode = DC_PRED;
            info.uv_mode = UV_DC_PRED;
            info.skip = 1;
            skip = 1;
            if (getenv("INTRABC"))
                fprintf(stderr, "INTRABC r=%d c=%d bs=%d dv=%d,%d tell=%zu\n",
                        row, col, bsize, dv_row, dv_col,
                        qwimage_range_tell(&state->range));
            goto intrabc_done;
        }
    }

    /* Intra mode. */
    {
        int above_ctx = above ? qwav1_intra_mode_context[above->mode] :
                                qwav1_intra_mode_context[DC_PRED];
        int left_ctx = left ? qwav1_intra_mode_context[left->mode] :
                             qwav1_intra_mode_context[DC_PRED];
        if (getenv("MODEDBG") && row == 32 && (col == 0 || col == 8))
            fprintf(stderr,
                    "OURYMODE r=%d c=%d above=%d left=%d ac=%d lc=%d cdf0=%d "
                    "tell=%zu\n",
                    row, col, above ? above->mode : -1,
                    left ? left->mode : -1, above_ctx, left_ctx,
                    state->cdf.kf_y_mode_cdf[above_ctx][left_ctx][0],
                    qwimage_range_tell(&state->range));
        info.mode = (uint8_t)qwimage_range_read_symbol(
            &state->range, state->cdf.kf_y_mode_cdf[above_ctx][left_ctx],
            INTRA_MODES);
        if (getenv("OURMI"))
            fprintf(stderr, "OURMI %d %d bs=%d mode=%d uv=%d\n", row, col,
                    bsize, info.mode, info.uv_mode);
    }
    if (qwav1_use_angle_delta(bsize) && qwav1_is_directional_mode(info.mode)) {
        angle_delta_y = qwimage_range_read_symbol(
            &state->range,
            state->cdf.angle_delta_cdf[info.mode - V_PRED],
            2 * QWAV1_MAX_ANGLE_DELTA + 1) - QWAV1_MAX_ANGLE_DELTA;
    }
    info.angle_delta[PLANE_TYPE_Y] = (int8_t)angle_delta_y;
    if (getenv("MODEDBG") && row == 32 && (col == 0 || col == 8))
        fprintf(stderr, "MODEDBG r=%d c=%d ymode=%d tell=%zu\n", row, col,
                info.mode, qwimage_range_tell(&state->range));

    if (!state->seq->monochrome &&
        qwav1_is_chroma_reference(row, col, bsize,
                                  state->seq->subsampling_x,
                                  state->seq->subsampling_y)) {
        int cfl_allowed = 1;
        if (state->seg_lossless[segment]) {
            int plane_bsize = qwav1_get_plane_block_size(
                bsize, state->seq->subsampling_x, state->seq->subsampling_y);
            cfl_allowed = plane_bsize == BLOCK_4X4;
        } else {
            cfl_allowed = qwav1_block_size_wide[bsize] <= 32 &&
                          qwav1_block_size_high[bsize] <= 32;
        }
        info.uv_mode = (uint8_t)qwimage_range_read_symbol(
            &state->range, state->cdf.uv_mode_cdf[cfl_allowed][info.mode],
            UV_INTRA_MODES - !cfl_allowed);
        if (info.uv_mode == UV_CFL_PRED) {
            int joint_sign = qwimage_range_read_symbol(
                &state->range, state->cdf.cfl_sign_cdf, 8);
            int alpha_u = 0;
            int alpha_v = 0;
            int sign_u = ((joint_sign + 1) * 11) >> 5;
            int sign_v = (joint_sign + 1) - 3 * sign_u;
            if (sign_u != CFL_SIGN_ZERO) {
                int context = joint_sign + 1 - 3;
                alpha_u = qwimage_range_read_symbol(
                    &state->range, state->cdf.cfl_alpha_cdf[context], 16);
            }
            if (sign_v != CFL_SIGN_ZERO) {
                int context = sign_v * 3 + sign_u - 3;
                alpha_v = qwimage_range_read_symbol(
                    &state->range, state->cdf.cfl_alpha_cdf[context], 16);
            }
            info.cfl_alpha_signs = (int8_t)joint_sign;
            info.cfl_alpha_idx = (uint8_t)((alpha_u << 4) + alpha_v);
        }
        if (getenv("UVDBG"))
            fprintf(stderr,
                    "OUVUV r=%d c=%d uv=%d signs=%d idx=%d tell=%zu\n", row,
                    col, (int)info.uv_mode, (int)info.cfl_alpha_signs,
                    (int)info.cfl_alpha_idx, qwimage_range_tell(&state->range));
        if (qwav1_use_angle_delta(bsize) && info.uv_mode != UV_CFL_PRED &&
            info.uv_mode <= UV_D67_PRED && info.uv_mode >= UV_V_PRED) {
            int mode = info.uv_mode - UV_V_PRED + V_PRED;
            angle_delta_uv = qwimage_range_read_symbol(
                &state->range, state->cdf.angle_delta_cdf[mode - V_PRED],
                2 * QWAV1_MAX_ANGLE_DELTA + 1) - QWAV1_MAX_ANGLE_DELTA;
        }
    } else {
        info.uv_mode = UV_DC_PRED;
    }
    info.angle_delta[PLANE_TYPE_UV] = (int8_t)angle_delta_uv;

    info.palette_size[0] = 0;
    info.palette_size[1] = 0;
    if (qwav1_allow_palette(state->frame->allow_screen_content_tools, bsize)) {
        int bsize_ctx = qwav1_num_pels_log2_lookup[bsize] - 6;
        int chroma_ref = qwav1_is_chroma_reference(
            row, col, bsize, state->seq->subsampling_x,
            state->seq->subsampling_y);
        /* Palette syntax order follows the reference decoder: the luma
         * palette (size + colours) precedes the chroma palette mode. */
        if (info.mode == DC_PRED) {
            int ctx = (above && above->palette_size[0] > 0) +
                      (left && left->palette_size[0] > 0);
            int modev = qwimage_range_read_symbol(
                &state->range, state->cdf.palette_y_mode_cdf[bsize_ctx][ctx],
                2);
            if (modev) {
                int n = qwimage_range_read_symbol(
                            &state->range,
                            state->cdf.palette_y_size_cdf[bsize_ctx], 7) + 2;
                info.palette_size[0] = (uint8_t)n;
                av1_read_palette_colors_y(state, row, col, info.palette_colors,
                                          n, state->bit_depth);
            }
        }
        if (!state->seq->monochrome && info.uv_mode == UV_DC_PRED &&
            chroma_ref) {
            int modev = qwimage_range_read_symbol(
                &state->range,
                state->cdf.palette_uv_mode_cdf[info.palette_size[0] > 0], 2);
            if (modev) {
                int n = qwimage_range_read_symbol(
                            &state->range,
                            state->cdf.palette_uv_size_cdf[bsize_ctx], 7) + 2;
                info.palette_size[1] = (uint8_t)n;
                av1_read_palette_colors_uv(state, row, col, info.palette_colors,
                                           n, state->bit_depth);
                if (getenv("PALDBG") && row == 0 && col == 0)
                    fprintf(stderr,
                            "PALUTEL n=%d u0=%d u1=%d v0=%d v1=%d tell=%d\n", n,
                            info.palette_colors[8], info.palette_colors[9],
                            info.palette_colors[16], info.palette_colors[17],
                            (int)qwimage_range_tell(&state->range));
            }
        }
    }

    if (state->seq->enable_filter_intra && info.mode == DC_PRED &&
        info.palette_size[0] == 0 &&
        qwav1_block_size_wide[bsize] <= 32 &&
        qwav1_block_size_high[bsize] <= 32) {
        int use_fi = (int)qwimage_range_read_symbol(
            &state->range, state->cdf.filter_intra_cdf[bsize], 2);
        info.use_filter_intra = (uint8_t)use_fi;
        if (use_fi) {
            int fi_mode = (int)qwimage_range_read_symbol(
                &state->range, state->cdf.filter_intra_mode_cdf,
                FILTER_INTRA_MODES);
            info.filter_intra_mode = (uint8_t)fi_mode;
        }
    }

    if (info.palette_size[0] || info.palette_size[1]) {
        int is_chroma_ref = qwav1_is_chroma_reference(
            row, col, bsize, state->seq->subsampling_x,
            state->seq->subsampling_y);
        uint8_t *map_y = NULL;
        uint8_t *map_uv = NULL;
        if (info.palette_size[0]) {
            int w = qwav1_block_size_wide[bsize];
            int h = qwav1_block_size_high[bsize];
            map_y = (uint8_t *)malloc((size_t)w * h + 32);
            if (!map_y) return 0;
            memset(map_y + (size_t)w * h, 0xA5, 32);
            av1_decode_palette_tokens(state, &info, row, col, 0, map_y, w, h,
                                      state->bit_depth);
            av1_palette_canary(map_y, w, h, 0, row, col);
        }
        if (info.palette_size[1] && is_chroma_ref) {
            int w = qwav1_block_size_wide[bsize] >> state->seq->subsampling_x;
            int h = qwav1_block_size_high[bsize] >> state->seq->subsampling_y;
            map_uv = (uint8_t *)malloc((size_t)w * h + 32);
            if (!map_uv) {
                free(map_y);
                return 0;
            }
            memset(map_uv + (size_t)w * h, 0xA5, 32);
            av1_decode_palette_tokens(state, &info, row, col, 1, map_uv, w, h,
                                      state->bit_depth);
            av1_palette_canary(map_uv, w, h, 1, row, col);
        }
        av1_palette_predict(state, &info, row, col, bsize, map_y,
                            info.palette_size[0] ? qwav1_block_size_wide[bsize]
                                                 : 0,
                            map_uv,
                            info.palette_size[1]
                                ? (qwav1_block_size_wide[bsize] >>
                                   state->seq->subsampling_x)
                                : 0);
        free(map_y);
        free(map_uv);
    }
intrabc_done:
    info.tx_size = (uint8_t)av1_read_tx_size(state, row, col, bsize, skip);
    if (getenv("TXALL"))
        fprintf(stderr, "OURTX %d %d bs=%d skip=%d tx=%d\n", row, col, bsize,
                skip, info.tx_size);
    if (getenv("TXDBG") && row == 0 && col == 0)
        fprintf(stderr, "TXDBG bs=%d tx=%d q=%d skip=%d tell=%zu\n", bsize,
                info.tx_size, (int)info.qindex, skip,
                qwimage_range_tell(&state->range));
    av1_set_txfm_context(state, row, col, bsize, info.tx_size, skip);
    if (getenv("PARTDBG") && col == 8 && row == 0)
        fprintf(stderr, "OURYCTX above=%d left=%d ctx=%d\n",
                above ? (int)above->mode : -1,
                left ? (int)left->mode : -1,
                (above ? qwav1_intra_mode_context[above->mode] : 0) +
                    (left ? qwav1_intra_mode_context[left->mode] : 0));
    if (getenv("PARTDBG") && (col == 8 || (row == 2 && col == 4)))
        fprintf(stderr, "OURBLK3 skip=%d y=%d uv=%d tx=%d tell=%d\n", skip,
                info.mode, info.uv_mode, info.tx_size,
                (int)qwimage_range_tell(&state->range));
    if (getenv("PARTDBG") && row == 2 && col == 0)
        fprintf(stderr, "OURBLK2 skip=%d y=%d uv=%d tx=%d tell=%d\n", skip,
                info.mode, info.uv_mode, info.tx_size,
                (int)qwimage_range_tell(&state->range));
#ifdef QWAV1_TRACE
    if (state->blocks_decoded < 8)
        fprintf(stderr,
                "av1: mode skip=%d y=%d uv=%d tx=%d tell=%zu\n", skip,
                info.mode, info.uv_mode, info.tx_size,
                qwimage_range_tell(&state->range));
#endif

        {
            int bw = qwav1_mi_size_wide[bsize];
            int bh = qwav1_mi_size_high[bsize];
            for (int y = 0; y < bh && row + y < state->mi_rows; ++y)
                for (int x = 0; x < bw && col + x < state->mi_cols; ++x)
                    *av1_block_at(state, row + y, col + x) = info;
        }

    if (skip) {
        av1_reset_entropy_context(state, row, col, bsize,
                                  qwav1_is_chroma_reference(
                                      row, col, bsize,
                                      state->seq->subsampling_x,
                                      state->seq->subsampling_y));
    }

    /* Coefficient traversal (page 60-70 of the AV1 specification). */
    {
        int max_blocks_wide = qwav1_mi_size_wide[bsize];
        int max_blocks_high = qwav1_mi_size_high[bsize];
        int is_chroma_ref = qwav1_is_chroma_reference(
            row, col, bsize, state->seq->subsampling_x,
            state->seq->subsampling_y);
        /* Decode the full transform grid of the block even when it extends
         * past the frame edge; reconstruction is clipped below. */
        (void)0;
        for (int unit_row = 0; unit_row < max_blocks_high; unit_row += 16) {
            for (int unit_col = 0; unit_col < max_blocks_wide; unit_col += 16) {
                int unit_height = QWAV1_MIN(unit_row + 16, max_blocks_high);
                int unit_width = QWAV1_MIN(unit_col + 16, max_blocks_wide);
                for (int plane = 0; plane < num_planes; ++plane) {
                    int ssx = plane ? state->seq->subsampling_x : 0;
                    int ssy = plane ? state->seq->subsampling_y : 0;
                    int tx_size;
                    int txw;
                    int txh;
                    int plane_bsize;
                    int plane_unit_height;
                    int plane_unit_width;
                    if (plane && !is_chroma_ref) break;
                    tx_size = av1_get_plane_tx_size(state, &info, plane);
                    txw = qwav1_tx_size_wide_unit[tx_size];
                    txh = qwav1_tx_size_high_unit[tx_size];
                    plane_bsize = qwav1_get_plane_block_size(
                        bsize, ssx, ssy);
                    plane_unit_height = (unit_height + (1 << ssy) - 1) >> ssy;
                    plane_unit_width = (unit_width + (1 << ssx) - 1) >> ssx;
                    for (int blk_row = unit_row >> ssy;
                         blk_row < plane_unit_height; blk_row += txh) {
                        for (int blk_col = unit_col >> ssx;
                             blk_col < plane_unit_width; blk_col += txw) {
                            int cul = 0;
                            int abs_row = (row >> ssy) + blk_row;
                            int abs_col = (col >> ssx) + blk_col;
                            if (state->lf_tx[plane]) {
                                int lw = (qwav1_tx_size_wide[tx_size] >> 2)
                                         << ssx;
                                int lh = (qwav1_tx_size_high[tx_size] >> 2)
                                         << ssy;
                                int lr0 = abs_row << ssy;
                                int lc0 = abs_col << ssx;
                                for (int r = 0; r < lh; ++r) {
                                    for (int c = 0; c < lw; ++c) {
                                        int rr = lr0 + r;
                                        int cc = lc0 + c;
                                        if (rr < state->mi_rows &&
                                            cc < state->mi_cols)
                                            state->lf_tx[plane]
                                                [(size_t)rr *
                                                     state->mi_stride +
                                                 cc] = (uint8_t)tx_size;
                                    }
                                }
                            }
#ifdef QWAV1_TRACE
                            if (plane == 1 && abs_col == 2 && abs_row == 0)
                                fprintf(stderr,
                                        "UDBG bsize=%d tx=%d pbsize=%d\n",
                                        bsize, tx_size, plane_bsize);
#endif
                            if (skip) {
                                state->eob = 0;
                                state->tx_type = DCT_DCT;
                            } else if (!av1_read_coeffs_txb(
                                           state, plane, blk_row, blk_col,
                                           tx_size, plane_bsize, abs_col,
                                           abs_row, segment,
                                           plane ? (info.uv_mode == UV_CFL_PRED
                                                        ? DC_PRED
                                                        : info.uv_mode)
                                                 : (info.use_filter_intra
                                                        ? qwav1_fimode_to_intradir
                                                              [info.filter_intra_mode]
                                                        : info.mode),
                                           &cul)) {
                                return 0;
                            }
                            if (abs_col >= state->mi_cols ||
                                abs_row >= state->mi_rows)
                                continue;
                            if (!skip)
                                av1_set_entropy_contexts(
                                    state, plane, tx_size, cul,
                                    blk_col + (col >> ssx),
                                    blk_row + (row >> ssy));
                            {
                                int pmode = plane ? info.uv_mode : info.mode;
                                int pangle = plane ? info.angle_delta[1]
                                                   : info.angle_delta[0];
                                int calpha = 0;
                                if (plane && pmode == UV_CFL_PRED) {
                                    int joint = info.cfl_alpha_signs;
                                    int su = ((joint + 1) * 11) >> 5;
                                    int sv = (joint + 1) - 3 * su;
                                    int au = 0;
                                    int av = 0;
                                    if (su) {
                                        int idx = (info.cfl_alpha_idx >> 4) & 15;
                                        au = su == 2 ? idx + 1 : -(idx + 1);
                                    }
                                    if (sv) {
                                        int idx = info.cfl_alpha_idx & 15;
                                        av = sv == 2 ? idx + 1 : -(idx + 1);
                                    }
                                    calpha = plane == 1 ? au : av;
                                }
                                int cfl_dc = -1;
                                if (plane && info.uv_mode == UV_CFL_PRED) {
                                    QwAv1Plane *pp = &state->image.planes[plane];
                                    int csx = state->seq->subsampling_x;
                                    int csy = state->seq->subsampling_y;
                                    int px = (col * 4) >> csx;
                                    int py = (row * 4) >> csy;
                                    int bw = (qwav1_mi_size_wide[bsize] * 4) >> csx;
                                    int bh = (qwav1_mi_size_high[bsize] * 4) >> csy;
                                    int sum = 0;
                                    int n_above = 0;
                                    int n_left = 0;
                                    if (py > 0) {
                                        n_above = bw;
                                        for (int j = 0; j < bw; ++j) {
                                            int sx = px + j;
                                            if (sx >= pp->width) sx = pp->width - 1;
                                            sum += pp->data[(size_t)(py - 1) *
                                                                pp->stride +
                                                            sx];
                                        }
                                    }
                                    if (px > 0) {
                                        n_left = bh;
                                        for (int i = 0; i < bh; ++i) {
                                            int sy = py + i;
                                            if (sy >= pp->height) sy = pp->height - 1;
                                            sum += pp->data[(size_t)sy * pp->stride +
                                                            px - 1];
                                        }
                                    }
                                    if (n_above && n_left)
                                        cfl_dc = (sum + ((bw + bh) >> 1)) /
                                                 (bw + bh);
                                    else if (n_above)
                                        cfl_dc = (sum + (bw >> 1)) / bw;
                                    else if (n_left)
                                        cfl_dc = (sum + (bh >> 1)) / bh;
                                    if (getenv("CFLDC") && plane == 1)
                                        fprintf(stderr,
                                                "CFLDC r=%d c=%d px=%d py=%d "
                                                "bw=%d bh=%d na=%d nl=%d "
                                                "sum=%d dc=%d\n",
                                                row, col, px, py, bw, bh,
                                                n_above, n_left, sum, cfl_dc);
                                }
                                int txw_mi = qwav1_tx_size_wide_unit[tx_size];
                                int txh_mi = qwav1_tx_size_high_unit[tx_size];
                                int har = 0;
                                int hbl = 0;
                                int blk_bw = qwav1_mi_size_wide[bsize];
                                int blk_bh = qwav1_mi_size_high[bsize];
                                int ftype = 0;
                                int ar = row - 1;
                                int ac = col;
                                int lr = row, lc = col - 1;
                                if (plane) {
                                    if (state->seq->subsampling_x && (col & 1))
                                        ac++;
                                    if (state->seq->subsampling_y && (row & 1))
                                        ar--;
                                    if (state->seq->subsampling_x && (col & 1))
                                        lc--;
                                    if (state->seq->subsampling_y && !(row & 1))
                                        lr++;
                                }
                                if (ar >= 0 && ac >= 0 &&
                                    av1_block_at(state, ar, ac)->coded) {
                                    int m = plane ? av1_block_at(state, ar, ac)
                                                        ->uv_mode
                                                  : av1_block_at(state, ar, ac)
                                                        ->mode;
                                    if (m >= SMOOTH_PRED && m <= SMOOTH_H_PRED)
                                        ftype = 1;
                                }
                                if (lr >= 0 && lc >= 0 &&
                                    av1_block_at(state, lr, lc)->coded) {
                                    int m = plane ? av1_block_at(state, lr, lc)
                                                        ->uv_mode
                                                  : av1_block_at(state, lr, lc)
                                                        ->mode;
                                    if (m >= SMOOTH_PRED && m <= SMOOTH_H_PRED)
                                        ftype = 1;
                                }
                                if (pmode > PAETH_PRED && !calpha)
                                    pmode = DC_PRED;
                                if (abs_row > 0 &&
                                    abs_col + txw_mi <
                                        state->tile_mi_col_end) {
                                    if (abs_col + txw_mi < col + blk_bw &&
                                        abs_row - 1 >= row)
                                        har = 1;
                                    else if (av1_block_at(state, abs_row - 1,
                                                          abs_col + txw_mi)
                                                 ->coded)
                                        har = 1;
                                }
                                if (abs_col > 0 &&
                                    abs_row + txh_mi <
                                        state->tile_mi_row_end) {
                                    if (abs_row + txh_mi < row + blk_bh &&
                                        abs_col - 1 >= col)
                                        hbl = 0;
                                    else if (av1_block_at(state, abs_row + txh_mi,
                                                          abs_col - 1)
                                                 ->coded)
                                        hbl = 1;
                                }
                                if (getenv("ARDBG") && plane == 0 &&
                                    abs_row == 1 && abs_col == 0)
                                    fprintf(stderr,
                                            "ARDBG abs=%d,%d txw_mi=%d "
                                            "tile_col_end=%d col=%d blk_bw=%d "
                                            "bsize_at=%d har=%d\n",
                                            abs_row, abs_col, txw_mi,
                                            state->tile_mi_col_end, col,
                                            blk_bw,
                                            av1_block_at(state, abs_row - 1,
                                                         abs_col + txw_mi)
                                                ->bsize,
                                            har);
                                if (info.use_intrabc) {
                                    int sx = (abs_col * 4) + (info.dv_col >> 3);
                                    int sy = (abs_row * 4) + (info.dv_row >> 3);
                                    int tw = qwav1_tx_size_wide[tx_size];
                                    int th = qwav1_tx_size_high[tx_size];
                                    int px = sx >> ssx;
                                    int py = sy >> ssy;
                                    int cw = tw >> ssx;
                                    int ch = th >> ssy;
                                    QwAv1Plane *dp = &state->image.planes[plane];
                                    for (int ry = 0; ry < ch; ++ry) {
                                        int dy = abs_row * 4 + (ry << ssy);
                                        int syy = py + ry;
                                        if (dy >> ssy >= dp->height) break;
                                        if (syy < 0) syy = 0;
                                        if (syy >= dp->height) syy = dp->height - 1;
                                        for (int rx = 0; rx < cw; ++rx) {
                                            int dx = abs_col * 4 + (rx << ssx);
                                            int sxx = px + rx;
                                            if (dx >> ssx >= dp->width) break;
                                            if (sxx < 0) sxx = 0;
                                            if (sxx >= dp->width)
                                                sxx = dp->width - 1;
                                            dp->data[(size_t)(dy >> ssy) *
                                                         dp->stride +
                                                     (dx >> ssx)] =
                                                dp->data[(size_t)syy * dp->stride +
                                                         sxx];
                                        }
                                    }
                                } else if (!info.palette_size[plane != 0])
                                    qwav1_predict_intra_block(
                                        state, plane, abs_col * 4,
                                        abs_row * 4,
                                        qwav1_tx_size_wide[tx_size],
                                        qwav1_tx_size_high[tx_size], pmode,
                                        pangle, info.use_filter_intra,
                                        info.filter_intra_mode, calpha, -1,
                                        har, hbl, ftype);
                            }
                            qwav1_inverse_transform_add(
                                state, plane, abs_col * 4, abs_row * 4,
                                tx_size, state->tx_type);
                        }
                    }
                }
            }
        }
    }
#ifdef QWAV1_TRACE
    if (state->blocks_decoded < 20)
        fprintf(stderr,
                "av1: block done %d,%d bs=%d skip=%d y=%d uv=%d fi=%d tx=%d ang=%d,%d tell=%zu\\n",
                row, col, bsize, skip, info.mode, info.uv_mode,
                info.use_filter_intra, info.tx_size, info.angle_delta[0], info.angle_delta[1],
                qwimage_range_tell(&state->range));
#endif
    if (getenv("BLKPOS") && row == 16 && col == 0)
        fprintf(stderr, "BLKPOS px=%d py=%d val=%d\n", col * 4, row * 4,
                state->image.planes[0].data[(size_t)(row * 4) *
                                                state->image.planes[0].stride +
                                            col * 4]);
    return 1;
}


static int av1_decode_partition(QwAv1DecoderState *state, int row, int col,
                                int bsize)
{
    int num4x4;
    int half;
    int quarter;
    int has_rows;
    int has_cols;
    int partition;
    int subsize;
    int split_size;
    if (row >= state->mi_rows || col >= state->mi_cols) return 1;
    av1_read_lr_units(state, row, col, bsize);
    if (getenv("PARTDBG"))
        fprintf(stderr, "PART %d %d bs=%d tell=%zu\n", row, col, bsize,
                qwimage_range_tell(&state->range));
    num4x4 = qwav1_mi_size_wide[bsize];
    half = num4x4 >> 1;
    quarter = half >> 1;
    has_rows = (row + half) < state->mi_rows;
    has_cols = (col + half) < state->mi_cols;
    if (bsize < BLOCK_8X8) {
        partition = PARTITION_NONE;
    } else if (has_rows && has_cols) {
        partition = av1_read_partition(state, row, col, has_rows, has_cols,
                                       bsize);
    } else if (has_cols) {
        partition = av1_read_partition(state, row, col, has_rows, has_cols,
                                       bsize);
    } else if (has_rows) {
        partition = av1_read_partition(state, row, col, has_rows, has_cols,
                                       bsize);
    } else {
        partition = PARTITION_SPLIT;
    }
    if (getenv("PARTDBG") && ((row < 6 && col < 12) ||
                              (getenv("PARTPOS") && row == 32 && col == 8))) {
        int q;
        fprintf(stderr, "OURCTX %d %d bs=%d ctx=%d hr=%d hc=%d -> %d tell=%d cdf=",
                row, col, bsize, av1_partition_context(state, row, col, bsize),
                has_rows, has_cols, partition,
                (int)qwimage_range_tell(&state->range));
        for (q = 0; q < 11; ++q)
            fprintf(stderr, "%d,", state->cdf.partition_cdf
                                      [av1_partition_context(state, row, col,
                                                             bsize)][q]);
        fprintf(stderr, "\n");
    }
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: parttype %d,%d bsize=%d type=%d\n", row, col, bsize,
            partition);
#endif
    subsize = av1_partition_subsize(bsize, partition);
    split_size = av1_partition_subsize(bsize, PARTITION_SPLIT);
    if (subsize == BLOCK_INVALID) return 0;
    switch (partition) {
    case PARTITION_NONE:
        if (!av1_decode_block(state, row, col, subsize, partition)) return 0;
        break;
    case PARTITION_HORZ:
        if (!av1_decode_block(state, row, col, subsize, partition)) return 0;
        if (has_rows &&
            !av1_decode_block(state, row + half, col, subsize, partition))
            return 0;
        break;
    case PARTITION_VERT:
        if (!av1_decode_block(state, row, col, subsize, partition)) return 0;
        if (has_cols &&
            !av1_decode_block(state, row, col + half, subsize, partition))
            return 0;
        break;
    case PARTITION_SPLIT:
        if (!av1_decode_partition(state, row, col, subsize) ||
            !av1_decode_partition(state, row, col + half, subsize) ||
            !av1_decode_partition(state, row + half, col, subsize) ||
            !av1_decode_partition(state, row + half, col + half, subsize))
            return 0;
        break;
    case PARTITION_HORZ_A:
        if (!av1_decode_block(state, row, col, split_size, partition) ||
            !av1_decode_block(state, row, col + half, split_size, partition) ||
            !av1_decode_block(state, row + half, col, subsize, partition))
            return 0;
        break;
    case PARTITION_HORZ_B:
        if (!av1_decode_block(state, row, col, subsize, partition) ||
            !av1_decode_block(state, row + half, col, split_size, partition) ||
            !av1_decode_block(state, row + half, col + half, split_size,
                              partition))
            return 0;
        break;
    case PARTITION_VERT_A:
        if (!av1_decode_block(state, row, col, split_size, partition) ||
            !av1_decode_block(state, row + half, col, split_size, partition) ||
            !av1_decode_block(state, row, col + half, subsize, partition))
            return 0;
        break;
    case PARTITION_VERT_B:
        if (!av1_decode_block(state, row, col, subsize, partition) ||
            !av1_decode_block(state, row, col + half, split_size, partition) ||
            !av1_decode_block(state, row + half, col + half, split_size,
                              partition))
            return 0;
        break;
    case PARTITION_HORZ_4:
        for (int index = 0; index < 4; ++index) {
            int this_row = row + index * quarter;
            if (index > 0 && this_row >= state->mi_rows) break;
            if (!av1_decode_block(state, this_row, col, subsize, partition))
                return 0;
        }
        break;
    case PARTITION_VERT_4:
        for (int index = 0; index < 4; ++index) {
            int this_col = col + index * quarter;
            if (index > 0 && this_col >= state->mi_cols) break;
            if (!av1_decode_block(state, row, this_col, subsize, partition))
                return 0;
        }
        break;
    default:
        return 0;
    }
    av1_update_partition_context(state, row, col, subsize, bsize, partition);
    return 1;
}

static int av1_alloc_image(QwAv1DecoderState *state)
{
    const QwAv1SequenceHeader *seq = state->seq;
    int num_planes = seq->monochrome ? 1 : 3;
    int ssx = seq->subsampling_x;
    int ssy = seq->subsampling_y;
    state->num_planes = num_planes;
    state->image.width = state->frame->upscaled_width;
    state->image.height = state->frame->upscaled_height;
    state->image.bit_depth = seq->bit_depth;
    state->image.num_planes = num_planes;
    state->image.subsampling_x = ssx;
    state->image.subsampling_y = ssy;
    state->image.full_range = seq->color_range;
    state->image.matrix_coefficients = seq->matrix_coefficients;
    state->image.color_primaries = seq->color_primaries;
    state->image.transfer_characteristics = seq->transfer_characteristics;
    for (int plane = 0; plane < num_planes; ++plane) {
        int sx = plane ? ssx : 0;
        int sy = plane ? ssy : 0;
        int width = (state->frame->frame_width + (1 << sx) - 1) >> sx;
        int height = (state->frame->frame_height + (1 << sy) - 1) >> sy;
        state->image.planes[plane].width = width;
        state->image.planes[plane].height = height;
        state->image.planes[plane].stride = width + QWAV1_PLANE_PAD;
        state->image.planes[plane].data =
            (uint16_t *)calloc((size_t)(width + QWAV1_PLANE_PAD) *
                                   (size_t)(height + QWAV1_PLANE_PAD),
                               sizeof(uint16_t));
        if (!state->image.planes[plane].data) return 0;
    }
    return 1;
}

void qwav1_image_free(QwAv1Image *image)
{
    if (!image) return;
    for (int plane = 0; plane < 3; ++plane) {
        free(image->planes[plane].data);
        image->planes[plane].data = NULL;
    }
}


/* Apply loop restoration (Wiener only for now) after CDEF. */
static void av1_wiener_region(const uint16_t *src, const uint16_t *deblock,
                              int deblock_stride, int sw, int sh, int stride,
                              uint16_t *dst, int x0, int y0, int x1, int y1,
                              const int16_t *fh, const int16_t *fv, int bd)
{
    int w = x1 - x0;
    int h = y1 - y0;
    const int B = 3;
    int ext = w + 2 * B;
    int32_t *base;
    int32_t *tmp;
    if (w <= 0 || h <= 0) return;
    base = (int32_t *)calloc((size_t)ext * (size_t)(h + 2 * B),
                             sizeof(int32_t));
    tmp = (int *)malloc((size_t)ext * (size_t)(h + 2 * B) * sizeof(int));
    if (!base || !tmp) {
        free(base);
        free(tmp);
        return;
    }
    for (int i = -B; i < h + B; ++i) {
        int sy = y0 + i;
        const uint16_t *row_src = src;
        int rstride = stride;
        if (i < 0 && y0 > 0 && deblock) {
            row_src = deblock;
            rstride = deblock_stride;
            sy = (i == -1) ? y0 - 1 : y0 - 2;
        } else if (i >= h && (y0 + h) < sh && deblock) {
            row_src = deblock;
            rstride = deblock_stride;
            sy = (i == h) ? y0 + h : y0 + h + 1;
        }
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        for (int j = -B; j < w + B; ++j) {
            int sx = x0 + j;
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            base[(size_t)(i + B) * (size_t)ext + (size_t)(j + B)] =
                (int32_t)row_src[(size_t)sy * (size_t)rstride + sx];
        }
    }
    for (int i = -B; i < h + B; ++i) {
        for (int j = 0; j < w; ++j) {
            int64_t sum = 1 << 14;
            for (int k = -3; k <= 3; ++k) {
                sum += (int64_t)fh[k + 3] *
                       base[(size_t)(i + B) * (size_t)ext +
                            (size_t)(j + B + k)];
            }
            sum = (sum + 4) >> 3;
            if (sum < 0) sum = 0;
            if (sum > 8191) sum = 8191;
            tmp[(size_t)(i + B) * (size_t)ext + (size_t)(j + B)] = (int)sum;
        }
    }
    (void)bd;
    for (int i = 0; i < h; ++i) {
        for (int j = 0; j < w; ++j) {
            int64_t sum = -((int64_t)1 << 18);
            for (int k = -3; k <= 3; ++k) {
                sum += (int64_t)fv[k + 3] *
                       tmp[(size_t)(i + k + B) * (size_t)ext +
                           (size_t)(j + B)];
            }
            sum += 1 << 10;
            sum >>= 11;
            if (sum < 0) sum = 0;
            if (sum > 255) sum = 255;
            dst[(size_t)(y0 + i) * stride + x0 + j] = (uint16_t)sum;
        }
    }
    free(base);
    free(tmp);
}

/* ---- self-guided restoration (SGRPROJ) ---- */
#define QWAV1_SGR_BORDER 3
#define QWAV1_SGR_PRJ_BITS 7
#define QWAV1_SGR_RST_BITS 4
#define QWAV1_SGR_SGR_BITS 8
#define QWAV1_SGR_MTABLE_BITS 20
#define QWAV1_SGR_RECIP_BITS 12

static const int8_t qwav1_sgr_r[16][2] = {
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 2, 1 },
    { 0, 1 },
    { 0, 1 },
    { 0, 1 },
    { 0, 1 },
    { 2, 0 },
    { 2, 0 },
};

static const int16_t qwav1_sgr_s[16][2] = {
    { 140, 3236 },
    { 112, 2158 },
    { 93, 1618 },
    { 80, 1438 },
    { 70, 1295 },
    { 58, 1177 },
    { 47, 1079 },
    { 37, 996 },
    { 30, 925 },
    { 25, 863 },
    { -1, 2589 },
    { -1, 1618 },
    { -1, 1177 },
    { -1, 925 },
    { 56, -1 },
    { 22, -1 },
};

static const int32_t qwav1_x_by_xplus1[256] = {
      1, 128, 171, 192, 205, 213, 219, 224, 228, 230, 233, 235, 236, 238, 239, 240,
    241, 242, 243, 243, 244, 244, 245, 245, 246, 246, 247, 247, 247, 247, 248, 248,
    248, 248, 249, 249, 249, 249, 249, 250, 250, 250, 250, 250, 250, 250, 251, 251,
    251, 251, 251, 251, 251, 251, 251, 251, 252, 252, 252, 252, 252, 252, 252, 252,
    252, 252, 252, 252, 252, 252, 252, 252, 252, 253, 253, 253, 253, 253, 253, 253,
    253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253,
    253, 253, 253, 253, 253, 253, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254,
    254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254,
    254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254,
    254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254,
    254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 256,
};

static const int32_t qwav1_one_by_x[25] = {
    4096, 2048, 1365, 1024,  819,  683,  585,  512,  455,  410,  372,  341,  315,
     293,  273,  256,  241,  228,  216,  205,  195,  186,  178,  171,  164,
};

static int av1_sgr_r2(int64_t x, int n)
{
    return (int)((x + ((int64_t)1 << (n - 1))) >> n);
}

static void av1_sgr_calc_intermediate(const int32_t *dgd, int stride, int width,
                                      int height, int bd, int pidx, int ridx,
                                      int pass, int32_t *Abuf, int32_t *Bbuf,
                                      int buf_stride)
{
    int r = qwav1_sgr_r[pidx][ridx];
    int step = pass == 0 ? 1 : 2;
    int n;
    if (r <= 0) return;
    n = (2 * r + 1) * (2 * r + 1);
    for (int i = -1; i < height + 1; i += step) {
        for (int j = -1; j < width + 1; ++j) {
            int32_t sum = 0;
            int32_t sumsq = 0;
            int64_t a, b, p, z;
            int32_t A, B;
            for (int yy = -r; yy <= r; ++yy) {
                const int32_t *row = dgd + (size_t)(i + yy) * (size_t)stride;
                for (int xx = -r; xx <= r; ++xx) {
                    int32_t v = row[j + xx];
                    sum += v;
                    sumsq += v * v;
                }
            }
            a = bd == 8 ? sumsq : av1_sgr_r2(sumsq, 2 * (bd - 8));
            b = bd == 8 ? sum : av1_sgr_r2(sum, bd - 8);
            p = a * n < b * b ? 0 : a * n - b * b;
            z = (p * qwav1_sgr_s[pidx][ridx] +
                 ((int64_t)1 << (QWAV1_SGR_MTABLE_BITS - 1))) >>
                QWAV1_SGR_MTABLE_BITS;
            if (z > 255) z = 255;
            A = qwav1_x_by_xplus1[z];
            B = av1_sgr_r2((int64_t)(256 - A) * b * qwav1_one_by_x[n - 1],
                           QWAV1_SGR_RECIP_BITS);
            Abuf[(size_t)(i + QWAV1_SGR_BORDER) * (size_t)buf_stride +
                 (size_t)(j + QWAV1_SGR_BORDER)] = A;
            Bbuf[(size_t)(i + QWAV1_SGR_BORDER) * (size_t)buf_stride +
                 (size_t)(j + QWAV1_SGR_BORDER)] = B;
        }
    }
}

static void av1_sgr_filter(const int32_t *dgd, int stride, int width, int height,
                           int bd, int pidx, int ridx, int fast,
                           int32_t *dst, int dst_stride)
{
    int ext = width + 2 * QWAV1_SGR_BORDER;
    int bs = ((ext + 3) & ~3) + 16;
    size_t size = (size_t)(height + 2 * QWAV1_SGR_BORDER) * (size_t)bs;
    int32_t *Abuf = (int32_t *)calloc(size, sizeof(int32_t));
    int32_t *Bbuf = (int32_t *)calloc(size, sizeof(int32_t));
    if (!Abuf || !Bbuf) {
        free(Abuf);
        free(Bbuf);
        return;
    }
    av1_sgr_calc_intermediate(dgd, stride, width, height, bd, pidx, ridx,
                              fast ? 1 : 0, Abuf, Bbuf, bs);
    for (int i = 0; i < height; ++i) {
        for (int j = 0; j < width; ++j) {
            int k = (i + QWAV1_SGR_BORDER) * bs + (j + QWAV1_SGR_BORDER);
            int nb;
            int64_t a;
            int64_t b;
            if (fast && (i & 1) == 0) {
                a = ((int64_t)Abuf[k - bs] + Abuf[k + bs]) * 6 +
                    ((int64_t)Abuf[k - 1 - bs] + Abuf[k - 1 + bs] +
                     Abuf[k + 1 - bs] + Abuf[k + 1 + bs]) *
                        5;
                b = ((int64_t)Bbuf[k - bs] + Bbuf[k + bs]) * 6 +
                    ((int64_t)Bbuf[k - 1 - bs] + Bbuf[k - 1 + bs] +
                     Bbuf[k + 1 - bs] + Bbuf[k + 1 + bs]) *
                        5;
                nb = 5;
            } else if (fast) {
                a = (int64_t)Abuf[k] * 6 + ((int64_t)Abuf[k - 1] + Abuf[k + 1]) * 5;
                b = (int64_t)Bbuf[k] * 6 + ((int64_t)Bbuf[k - 1] + Bbuf[k + 1]) * 5;
                nb = 4;
            } else {
                a = ((int64_t)Abuf[k] + Abuf[k - 1] + Abuf[k + 1] + Abuf[k - bs] +
                     Abuf[k + bs]) *
                        4 +
                    ((int64_t)Abuf[k - 1 - bs] + Abuf[k - 1 + bs] +
                     Abuf[k + 1 - bs] + Abuf[k + 1 + bs]) *
                        3;
                b = ((int64_t)Bbuf[k] + Bbuf[k - 1] + Bbuf[k + 1] + Bbuf[k - bs] +
                     Bbuf[k + bs]) *
                        4 +
                    ((int64_t)Bbuf[k - 1 - bs] + Bbuf[k - 1 + bs] +
                     Bbuf[k + 1 - bs] + Bbuf[k + 1 + bs]) *
                        3;
                nb = 5;
            }
            {
                int64_t v = a * dgd[(size_t)i * stride + j] + b;
                dst[(size_t)i * dst_stride + j] =
                    av1_sgr_r2(v, QWAV1_SGR_SGR_BITS + nb - QWAV1_SGR_RST_BITS);
            }
        }
    }
    free(Abuf);
    free(Bbuf);
}

static void av1_sgr_region(const uint16_t *src, const uint16_t *deblock,
                           int deblock_stride, int sw, int sh, int stride,
                           uint16_t *dst, int x0, int y0,
                           int x1, int y1, int bd,
                           const QwAv1RestorationUnit *unit)
{
    int w = x1 - x0;
    int h = y1 - y0;
    int ext = w + 2 * QWAV1_SGR_BORDER;
    int pidx = unit->ep;
    int r0 = qwav1_sgr_r[pidx][0];
    int r1 = qwav1_sgr_r[pidx][1];
    int xq0 = 0;
    int xq1 = 0;
    int32_t *base;
    int32_t *dgd;
    int32_t *flt0 = NULL;
    int32_t *flt1 = NULL;
    size_t plane = (size_t)ext * (size_t)(h + 2 * QWAV1_SGR_BORDER);
    if (w <= 0 || h <= 0) return;
    base = (int32_t *)calloc(plane, sizeof(int32_t));
    flt0 = (int32_t *)calloc((size_t)w * (size_t)h, sizeof(int32_t));
    flt1 = (int32_t *)calloc((size_t)w * (size_t)h, sizeof(int32_t));
    if (!base || !flt0 || !flt1) {
        free(base);
        free(flt0);
        free(flt1);
        return;
    }
    for (int i = -QWAV1_SGR_BORDER; i < h + QWAV1_SGR_BORDER; ++i) {
        int sy = y0 + i;
        const uint16_t *row_src = src;
        /* Internal stripe boundaries use the saved deblocked lines: rows
         * v_start-2, v_start-1 above and v_end, v_end+1 below, with the
         * outer-most saved line duplicated (RESTORATION_CTX_VERT). */
        if (i < 0 && y0 > 0 && deblock) {
            row_src = deblock;
            sy = (i == -1) ? y0 - 1 : y0 - 2;
        } else if (i >= h && (y0 + h) < sh && deblock) {
            row_src = deblock;
            sy = (i == h) ? y0 + h : y0 + h + 1;
        }
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        for (int j = -QWAV1_SGR_BORDER; j < w + QWAV1_SGR_BORDER; ++j) {
            int sx = x0 + j;
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            base[(size_t)(i + QWAV1_SGR_BORDER) * (size_t)ext +
                 (size_t)(j + QWAV1_SGR_BORDER)] =
                (int32_t)row_src[(size_t)sy *
                                     (size_t)(row_src == deblock
                                                  ? deblock_stride
                                                  : stride) +
                                 sx];
        }
    }
    dgd = base + (size_t)QWAV1_SGR_BORDER * (size_t)ext + QWAV1_SGR_BORDER;
    if (r0 > 0) av1_sgr_filter(dgd, ext, w, h, bd, pidx, 0, 1, flt0, w);
    if (r1 > 0) av1_sgr_filter(dgd, ext, w, h, bd, pidx, 1, 0, flt1, w);
    if (r0 == 0) {
        xq0 = 0;
        xq1 = (1 << QWAV1_SGR_PRJ_BITS) - unit->xqd[1];
    } else if (r1 == 0) {
        xq0 = unit->xqd[0];
        xq1 = 0;
    } else {
        xq0 = unit->xqd[0];
        xq1 = (1 << QWAV1_SGR_PRJ_BITS) - xq0 - unit->xqd[1];
    }
    if (getenv("OURDBG") && x0 == 64 && h == 56 && deblock) {
        fprintf(stderr, "OURDBG plane? w=%d sw=%d sh=%d stride=%d "
                "snap=%d deblock=%d\n", w, sw, sh, stride,
                (int)src[(size_t)54 * stride + 80],
                (int)deblock[(size_t)54 * stride + 80]);
        for (int rr = 54; rr <= 57; ++rr) {
            fprintf(stderr, "OURDBG deblock row%d:", rr);
            for (int q = 80; q < 88; ++q)
                fprintf(stderr, " %d", deblock[(size_t)rr * stride + q]);
            fprintf(stderr, "\n");
        }
    }
    if (getenv("OURDGD") && x0 == 64 && h == 56) {
        int ext2 = w + 2 * QWAV1_SGR_BORDER;
        const int32_t *d2 = base + (size_t)QWAV1_SGR_BORDER * (size_t)ext2 +
                            QWAV1_SGR_BORDER;
        for (int rr = 54; rr <= 56; ++rr) {
            fprintf(stderr, "OURDGD row%d:", rr);
            for (int q = 16; q < 24; ++q)
                fprintf(stderr, " %d", d2[(size_t)rr * ext2 + q]);
            fprintf(stderr, "\n");
        }
    }
    if (getenv("OURSGRF") && w >= 8 && h >= 8) {
        fprintf(stderr, "OURSGRF w=%d h=%d eps=%d xq=%d,%d\n", w, h, pidx,
                xq0, xq1);
        fprintf(stderr, "OURSGRF src:");
        for (int q = 0; q < 8; ++q)
            fprintf(stderr, " %d", src[(size_t)y0 * stride + x0 + q]);
        fprintf(stderr, "\nOURSGRF f0:");
        for (int q = 0; q < 8; ++q) fprintf(stderr, " %d", flt0[q]);
        fprintf(stderr, "\nOURSGRF f1:");
        for (int q = 0; q < 8; ++q) fprintf(stderr, " %d", flt1[q]);
        fprintf(stderr, "\n");
        if (h >= 56) {
            for (int rr = 54; rr <= 56; ++rr) {
                fprintf(stderr, "OURSGRF row%d f0:", rr);
                for (int q = 0; q < 8; ++q)
                    fprintf(stderr, " %d", flt0[rr * w + 80 + q]);
                fprintf(stderr, " f1:");
                for (int q = 0; q < 8; ++q)
                    fprintf(stderr, " %d", flt1[rr * w + 80 + q]);
                fprintf(stderr, "\n");
            }
            for (int rr = 36; rr <= 40; ++rr) {
                fprintf(stderr, "OURSGRF row%d f0:", rr);
                for (int q = 0; q < 8; ++q)
                    fprintf(stderr, " %d", flt0[rr * w + 80 + q]);
                fprintf(stderr, " f1:");
                for (int q = 0; q < 8; ++q)
                    fprintf(stderr, " %d", flt1[rr * w + 80 + q]);
                fprintf(stderr, "\n");
            }
        }
        if (h >= 16 && h < 56) {
            for (int rr = 9; rr <= 14; ++rr) {
                fprintf(stderr, "OURSGRF row%d f0:", rr);
                for (int q = 0; q < 8; ++q)
                    fprintf(stderr, " %d", flt0[rr * w + 80 + q]);
                fprintf(stderr, " f1:");
                for (int q = 0; q < 8; ++q)
                    fprintf(stderr, " %d", flt1[rr * w + 80 + q]);
                fprintf(stderr, "\n");
            }
        }
    }
    for (int i = 0; i < h; ++i) {
        for (int j = 0; j < w; ++j) {
            int32_t u = (int32_t)src[(size_t)(y0 + i) * stride + x0 + j]
                        << QWAV1_SGR_RST_BITS;
            int64_t v = (int64_t)u << QWAV1_SGR_PRJ_BITS;
            int out;
            if (r0 > 0) v += (int64_t)xq0 * ((int64_t)flt0[(size_t)i * w + j] - u);
            if (r1 > 0) v += (int64_t)xq1 * ((int64_t)flt1[(size_t)i * w + j] - u);
            out = av1_sgr_r2(v, QWAV1_SGR_PRJ_BITS + QWAV1_SGR_RST_BITS);
            if (out < 0) out = 0;
            if (out > 255) out = 255;
            dst[(size_t)(y0 + i) * stride + x0 + j] = (uint16_t)out;
        }
    }
    free(base);
    free(flt0);
    free(flt1);
}

static void av1_lr_apply(QwAv1DecoderState *state)
{
    int bd = state->bit_depth;
    if (bd != 8) return;
    for (int plane = 0; plane < state->num_planes; ++plane) {
        QwAv1Plane *p = &state->image.planes[plane];
        int size = state->rest_unit_size[plane];
        int ux_n = state->rest_units_x[plane];
        int uy_n = state->rest_units_y[plane];
        uint16_t *snap = NULL;
        if (!state->rest_unit[plane] || !p->data || size <= 0) continue;
        snap = (uint16_t *)malloc((size_t)p->stride * (size_t)p->height *
                                  sizeof(uint16_t));
        if (!snap) continue;
        for (int y = 0; y < p->height; ++y)
            memcpy(snap + (size_t)y * p->stride,
                   p->data + (size_t)y * p->stride,
                   (size_t)p->stride * sizeof(uint16_t));
        {
            int ssy = plane ? state->seq->subsampling_y : 0;
            int voffset = 8 >> ssy;
            int ext_size = size * 3 / 2;
            int uy = 0;
            int row_y = 0;
            while (row_y < p->height && uy < uy_n) {
                int remaining = p->height - row_y;
                int h = (remaining < ext_size) ? remaining : size;
                int v_start = row_y;
                int v_end = row_y + h;
                if (v_start > voffset)
                    v_start -= voffset;
                else
                    v_start = 0;
                if (v_end < p->height) v_end -= voffset;
                for (int ux = 0; ux < ux_n; ++ux) {
                    QwAv1RestorationUnit *unit =
                        &state->rest_unit[plane][(size_t)uy * ux_n + ux];
                    int x0 = ux * size;
                    int x1 = x0 + size;
                    int y0 = v_start;
                    int y1 = v_end;
                    if (x1 > p->width) x1 = p->width;
                    if (y1 > p->height) y1 = p->height;
                if (getenv("LRPRE") && plane == 0 && uy == 0) {
                    int d56 = 0, d57 = 0, d58 = 0;
                    QwAv1Plane *pl = &state->image.planes[0];
                    for (int x = 0; x < pl->width; ++x) {
                        d56 += state->pre_cdef[0]
                                   ? (state->pre_cdef[0][(size_t)56 *
                                                             pl->stride +
                                                         x] !=
                                      snap[(size_t)56 * pl->stride + x])
                                   : 0;
                        d57 += state->pre_cdef[0]
                                   ? (state->pre_cdef[0][(size_t)57 *
                                                             pl->stride +
                                                         x] !=
                                      snap[(size_t)57 * pl->stride + x])
                                   : 0;
                        d58 += state->pre_cdef[0]
                                   ? (state->pre_cdef[0][(size_t)58 *
                                                             pl->stride +
                                                         x] !=
                                      snap[(size_t)58 * pl->stride + x])
                                   : 0;
                    }
                    fprintf(stderr, "LRPRE d56=%d d57=%d d58=%d\n", d56, d57,
                            d58);
                }
                if (getenv("SGRVAL"))
                    fprintf(stderr,
                            "SGRUNIT p=%d ux=%d uy=%d type=%d ep=%d xq=%d,%d\n",
                            plane, ux, uy, unit->type, unit->ep, unit->xqd[0],
                            unit->xqd[1]);
                if (unit->type == 1) {
                    int first_h = 56 >> ssy;
                    int next_h = 64 >> ssy;
                    int sy2 = 0;
                    while (sy2 < p->height) {
                        int sh2 = sy2 == 0 ? first_h : next_h;
                        int b0 = sy2;
                        int b1 = sy2 + sh2;
                        int by0 = y0 > b0 ? y0 : b0;
                        int by1 = y1 < b1 ? y1 : b1;
                        if (by0 < by1)
                            av1_wiener_region(snap, state->deblock[plane],
                                              state->deblock_stride[plane],
                                              p->width, p->height, p->stride,
                                              p->data, x0, by0, x1, by1,
                                              unit->hfilter, unit->vfilter, bd);
                        sy2 = b1;
                    }
                } else if (unit->type == 2) {
                    /* SGR is applied per stripe: first stripe is 56 rows,
                     * subsequent stripes are 64 rows. */
                    int first_h = 56 >> ssy;
                    int next_h = 64 >> ssy;
                    int sy = 0;
                    while (sy < p->height) {
                        int sh = sy == 0 ? first_h : next_h;
                        int band0 = sy;
                        int band1 = sy + sh;
                        int by0 = y0 > band0 ? y0 : band0;
                        int by1 = y1 < band1 ? y1 : band1;
                        if (by0 < by1)
                            av1_sgr_region(snap, state->deblock[plane],
                                           state->deblock_stride[plane],
                                           p->width, p->height, p->stride,
                                           p->data, x0, by0, x1, by1, bd,
                                           unit);
                        sy = band1;
                    }
                    }
                }
                row_y += h;
                ++uy;
            }
        }
        free(snap);
    }
}


/* libaom av1_zero_left_context(): at the start of each superblock row the
 * left-side contexts are cleared; only the above contexts carry over. */
static void av1_zero_left_context(QwAv1DecoderState *state)
{
    memset(state->left_partition, 0, sizeof(state->left_partition));
    for (int plane = 0; plane < 3; ++plane) {
        int sy = plane ? state->seq->subsampling_y : 0;
        size_t rows = (size_t)((state->mi_rows_pad + (1 << sy) - 1) >> sy);
        if (state->left_entropy[plane])
            memset(state->left_entropy[plane], 0, rows ? rows : 1);
    }
    if (state->left_txfm)
        memset(state->left_txfm, 64, (size_t)state->mi_rows_pad);
}

static int av1_alloc_state(QwAv1DecoderState *state)
{
    size_t mi_count = (size_t)state->mi_rows_pad * (size_t)state->mi_stride;
    state->mi = (QwAv1BlockInfo *)calloc(mi_count, sizeof(QwAv1BlockInfo));
    state->cdef_idx = (int8_t *)malloc(mi_count);
    if (state->cdef_idx)
        memset(state->cdef_idx, state->frame->cdef_bits ? -1 : 0, mi_count);
    state->above_partition = (uint8_t *)calloc((size_t)state->mi_cols_pad, 1);
    state->above_txfm = (uint8_t *)malloc((size_t)state->mi_cols_pad);
    state->left_txfm = (uint8_t *)malloc((size_t)state->mi_rows_pad);
    if (!state->mi || !state->above_partition || !state->above_txfm ||
        !state->left_txfm) {
        return 0;
    }
    memset(state->above_txfm, 64, (size_t)state->mi_cols_pad);
    memset(state->left_txfm, 64, (size_t)state->mi_rows_pad);
    for (int plane = 0; plane < 3; ++plane) {
        int sx = plane ? state->seq->subsampling_x : 0;
        int sy = plane ? state->seq->subsampling_y : 0;
        size_t cols = (size_t)((state->mi_cols_pad + (1 << sx) - 1) >> sx);
        size_t rows = (size_t)((state->mi_rows_pad + (1 << sy) - 1) >> sy);
        state->above_entropy[plane] = (uint8_t *)calloc(cols ? cols : 1, 1);
        state->lf_tx[plane] = (uint8_t *)calloc(mi_count ? mi_count : 1, 1);
        if (!state->lf_tx[plane]) return 0;
        state->left_entropy[plane] = (uint8_t *)calloc(rows ? rows : 1, 1);
        if (!state->above_entropy[plane] || !state->left_entropy[plane])
            return 0;
    }
    for (int plane = 0; plane < 3; ++plane) {
        int type = state->frame->restoration_type[plane];
        int ssx = plane ? state->seq->subsampling_x : 0;
        int ssy = plane ? state->seq->subsampling_y : 0;
        int size = state->frame->restoration_unit_size[plane];
        int pw = (int)state->frame->upscaled_width >> ssx;
        int ph = (int)state->frame->frame_height >> ssy;
        int ux, uy;
        state->rest_unit[plane] = NULL;
        state->rest_unit_size[plane] = size ? size : 1;
        state->rest_units_x[plane] = 0;
        state->rest_units_y[plane] = 0;
        state->rest_ref_xqd[plane][0] =
            (int8_t)((QWAV1_SGRPRJ_MIN0 + QWAV1_SGRPRJ_MAX0) / 2);
        state->rest_ref_xqd[plane][1] =
            (int8_t)((QWAV1_SGRPRJ_MIN1 + QWAV1_SGRPRJ_MAX1) / 2);
        for (int i = 0; i < 7; ++i) {
            int v = (i == 0 || i == 6) ? 3 : (i == 1 || i == 5) ? -7 : 15;
            if (i == 3) v = -2 * (3 - 7 + 15);
            state->rest_ref_vfilter[plane][i] = (int16_t)v;
            state->rest_ref_hfilter[plane][i] = (int16_t)v;
        }
        if (!type || plane >= (state->seq->monochrome ? 1 : 3)) continue;
        ux = (pw + (size >> 1)) / (size ? size : 1);
        uy = (ph + (size >> 1)) / (size ? size : 1);
        if (ux < 1) ux = 1;
        if (uy < 1) uy = 1;
        state->rest_units_x[plane] = ux;
        state->rest_units_y[plane] = uy;
        state->rest_unit[plane] = (QwAv1RestorationUnit *)calloc(
            (size_t)ux * (size_t)uy, sizeof(QwAv1RestorationUnit));
        if (!state->rest_unit[plane]) return 0;
    }
    return 1;
}

static void av1_free_state(QwAv1DecoderState *state)
{
    for (int plane = 0; plane < 3; ++plane) {
        free(state->deblock[plane]);
        state->deblock[plane] = NULL;
        free(state->pre_cdef[plane]);
        state->pre_cdef[plane] = NULL;
    }
    free(state->cdef_idx);
    free(state->mi);
    free(state->above_partition);
    free(state->above_txfm);
    free(state->left_txfm);
    for (int plane = 0; plane < 3; ++plane) {
        free(state->lf_tx[plane]);
        free(state->above_entropy[plane]);
        free(state->left_entropy[plane]);
    }
    for (int plane = 0; plane < 3; ++plane) free(state->rest_unit[plane]);
    qwav1_image_free(&state->image);
}

int qwav1_decode_image(const void *data, size_t size, QwAv1Image *out_image)
{
    QwAv1SequenceHeader seq;
    QwAv1FrameHeader frame;
    QwAv1DecoderState state;
    int tile_count;
    if (!data || !size || !out_image) return 0;
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: decode entry\n");
    fflush(stderr);
#endif
    if (!qwimage_av1_parse_still(data, size, &seq, &frame)) return 0;
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: parsed\n");
    fflush(stderr);
#endif
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: parsed dims=%d.%d\n", frame.upscaled_width,
            frame.upscaled_height);
    fflush(stderr);
#endif
    if (getenv("AV1DBG2"))
        fprintf(stderr,
                "AV1DBG2 mi=%dx%d fmi=%dx%d fw=%d fh=%d tiles=%d,%d count=%d "
                "mib=%d\n",
                state.mi_cols, state.mi_rows, frame.mi_cols, frame.mi_rows,
                frame.frame_width, frame.frame_height, frame.tiles.cols,
                frame.tiles.rows, frame.tile_count, seq.mib_size);
    if (getenv("AV1WHY"))
        fprintf(stderr, "AV1WHY w=%d h=%d tiles=%d,%d count=%d\n",
                frame.frame_width, frame.frame_height, frame.tiles.cols,
                frame.tiles.rows, frame.tile_count);
    if (frame.frame_width <= 0 || frame.frame_height <= 0 ||
        frame.tiles.cols * frame.tiles.rows != frame.tile_count ||
        frame.tile_count != 1) {
        return 0;
    }
    memset(&state, 0, sizeof(state));
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: state zeroed\n");
    fflush(stderr);
#endif
    state.seq = &seq;
    state.frame = &frame;
    state.mi_cols = frame.mi_cols;
    state.mi_rows = frame.mi_rows;
    state.mi_cols_pad =
        (frame.mi_cols + seq.mib_size - 1) / seq.mib_size * seq.mib_size;
    state.mi_rows_pad =
        (frame.mi_rows + seq.mib_size - 1) / seq.mib_size * seq.mib_size;
    state.mi_stride = state.mi_cols_pad;
    state.bit_depth = seq.bit_depth;
    state.base_qindex = frame.quant.base_q_idx;
    state.current_qindex = frame.quant.base_q_idx;
    state.q_ctx = state.base_qindex <= 20 ? 0 :
                  (state.base_qindex <= 60 ? 1 :
                   (state.base_qindex <= 120 ? 2 : 3));
    state.sb_size4 = seq.mib_size;
    state.tile_mi_col_start = 0;
    state.tile_mi_row_start = 0;
    state.tile_mi_col_end = frame.mi_cols;
    state.tile_mi_row_end = frame.mi_rows;
    if (!av1_alloc_state(&state) || !av1_alloc_image(&state)) {
        av1_free_state(&state);
        return 0;
    }
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: allocated\n");
    fflush(stderr);
#endif
    for (int segment = 0; segment < QWAV1_MAX_SEGMENTS; ++segment) {
        state.seg_qindex[segment] = av1_get_qindex_for_segment(&state, segment);
        state.seg_lossless[segment] =
            state.seg_qindex[segment] == 0 &&
            frame.quant.delta_q_y_dc == 0 && frame.quant.delta_q_u_dc == 0 &&
            frame.quant.delta_q_u_ac == 0 && frame.quant.delta_q_v_dc == 0 &&
            frame.quant.delta_q_v_ac == 0;
    }
    qwav1_cdf_context_init(&state.cdf);
    state.ndvc = qwav1_nmv_default;
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: cdf ready\n");
    fflush(stderr);
#endif
    tile_count = 1;
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1: state ready, decoding partition\n");
    fflush(stderr);
#endif
    for (int tile = 0; tile < tile_count; ++tile) {
        {
            const uint8_t *tp = frame.tile_ptr[tile];
            size_t tsz = frame.tile_size[tile];
            const char *sh = getenv("AV1SHIFT");
            if (sh) {
                int k = atoi(sh);
                if (k > 0 && (size_t)k < tsz) {
                    tp += k;
                    tsz -= (size_t)k;
                } else if (k < 0) {
                    tp += k;
                    tsz += (size_t)(-k);
                }
            }
            qwimage_range_init(&state.range, tp, tsz);
        }
#ifdef QWAV1_TRACE
        fprintf(stderr, "av1: range init done\n");
        fflush(stderr);
#endif
        state.range.allow_update_cdf = !frame.disable_cdf_update;
        if (getenv("AV1DBG2"))
            fprintf(stderr, "AV1DBG2 tile=%d mi=%dx%d bsize=%d\n", tile,
                    state.mi_cols, state.mi_rows,
                    seq.use_128x128_superblock ? BLOCK_128X128 : BLOCK_64X64);
        {
            int sb = seq.use_128x128_superblock ? BLOCK_128X128
                                                : BLOCK_64X64;
            int sb_mi = seq.mib_size;
            for (int sb_row = 0; sb_row < state.mi_rows; sb_row += sb_mi) {
                av1_zero_left_context(&state);
                for (int sb_col = 0; sb_col < state.mi_cols; sb_col += sb_mi) {
                    if (!av1_decode_partition(&state, sb_row, sb_col, sb) ||
                        state.range.error) {
                        av1_free_state(&state);
                        return 0;
                    }
                }
            }
        }
    }
#ifdef QWAV1_TRACE
    {
        size_t bits = frame.tile_size[0] * 8u;
        fprintf(stderr,
                "av1: %ux%u mi=%dx%d tile=%zuB blocks=%u tx=%u/%u/%u nz=%u max_eob=%u tell=%zu err=%d\n",
                (unsigned)frame.upscaled_width,
                (unsigned)frame.upscaled_height, state.mi_cols, state.mi_rows,
                frame.tile_size[0], state.blocks_decoded, state.tx_by_plane[0],
                state.tx_by_plane[1], state.tx_by_plane[2], state.nonzero_tx,
                state.max_eob, qwimage_range_tell(&state.range),
                state.range.error);
        (void)bits;
    }
#endif
    if (getenv("PIXDBG"))
        fprintf(stderr,
                "PIXDBG p00=%d p(0,64)=%d p(0,90)=%d stride=%d h=%d w=%d "
                "blocks=%u\n",
                state.image.planes[0].data[0],
                state.image.planes[0].data[(size_t)64 *
                                           state.image.planes[0].stride],
                state.image.planes[0].data[(size_t)90 *
                                           state.image.planes[0].stride],
                state.image.planes[0].stride, state.image.planes[0].height,
                state.image.planes[0].width, state.blocks_decoded);
    if (getenv("AV1DBG2"))
        fprintf(stderr,
                "AV1DBG2 out blocks=%u tsz=%zu tell=%zu err=%d planes=%d\n",
                state.blocks_decoded, frame.tile_size[0],
                qwimage_range_tell(&state.range), state.range.error,
                state.num_planes);
    if (getenv("QM2"))
        fprintf(stderr, "QM2 use=%d y=%d u=%d v=%d\n",
                (int)frame.quant.using_qmatrix, (int)frame.quant.qmatrix_y,
                (int)frame.quant.qmatrix_u, (int)frame.quant.qmatrix_v);
    if (getenv("SEGINFO")) {
        fprintf(stderr, "SEGINFO seg=%d enabled=%d upd=%d data=%d\n",
                (int)frame.segmentation.enabled, (int)frame.segmentation.enabled,
                (int)frame.segmentation.update_map,
                (int)frame.segmentation.update_data);
        for (int sg = 0; sg < QWAV1_MAX_SEGMENTS; ++sg)
            for (int ft = 0; ft < QWAV1_MAX_SEG_FEATURES; ++ft)
                if (frame.segmentation.feature_enabled[sg][ft])
                    fprintf(stderr, "SEGF seg=%d feat=%d data=%d\n", sg, ft,
                            (int)frame.segmentation.feature_data[sg][ft]);
    }
    if (getenv("QINFO"))
        fprintf(stderr,
                "QINFO base=%d ydc=%d udc=%d uac=%d vdc=%d vac=%d\n",
                (int)frame.quant.base_q_idx, (int)frame.quant.delta_q_y_dc,
                (int)frame.quant.delta_q_u_dc, (int)frame.quant.delta_q_u_ac,
                (int)frame.quant.delta_q_v_dc, (int)frame.quant.delta_q_v_ac);
    if (!getenv("QWAV1_NOF")) {
        qwav1_loop_filter(&state);
        if (getenv("CDEFROWS")) {
            QwAv1Plane *pl = &state.image.planes[0];
            for (int y = 48; y < 72 && y < pl->height; ++y) {
                int d = 0;
                for (int x = 0; x < pl->width; ++x)
                    if (state.pre_cdef[0] &&
                        state.pre_cdef[0][(size_t)y * pl->stride + x] !=
                            pl->data[(size_t)y * pl->stride + x])
                        ++d;
                fprintf(stderr, "CDEFROWS y=%d d=%d\n", y, d);
            }
        }
        if (getenv("PRECMP")) {
            int diffs = 0;
            for (int y = 52; y < 60; ++y) {
                QwAv1Plane *pl = &state.image.planes[0];
                if (!state.pre_cdef[0]) break;
                for (int x = 0; x < pl->width; ++x)
                    if (state.pre_cdef[0][(size_t)y * pl->stride + x] !=
                        pl->data[(size_t)y * pl->stride + x])
                        ++diffs;
            }
            fprintf(stderr, "PRECMP diff_rows_52_59=%d\n", diffs);
        }
        for (int pl = 0; pl < state.num_planes; ++pl) {
            QwAv1Plane *pp = &state.image.planes[pl];
            if (!pp->data) continue;
            if (!state.deblock[pl] &&
                !(state.deblock[pl] = (uint16_t *)malloc(
                      (size_t)pp->stride * (size_t)pp->height *
                      sizeof(uint16_t))))
                continue;
            for (int yy = 0; yy < pp->height; ++yy)
                memcpy(state.deblock[pl] + (size_t)yy * pp->stride,
                       pp->data + (size_t)yy * pp->stride,
                       (size_t)pp->stride * sizeof(uint16_t));
            state.deblock_stride[pl] = pp->stride;
            if (getenv("SNAPDBG"))
                fprintf(stderr,
                        "SNAPDBG pl=%d stride=%d h=%d plane54=%d snap54=%d\n",
                        pl, pp->stride, pp->height,
                        (int)pp->data[(size_t)54 * pp->stride + 80],
                        (int)state.deblock[pl][(size_t)54 * pp->stride + 80]);
        }
        if (!getenv("QWAV1_NOCDEF")) qwav1_cdef_apply(&state);
        if (!getenv("QWAV1_NOLRREAD") && !getenv("QWAV1_NOAPPLYLR") &&
            !getenv("QWAV1_NOCDEF"))
            av1_lr_apply(&state);
    }
    *out_image = state.image;
    memset(&state.image, 0, sizeof(state.image));
    av1_free_state(&state);
    return 1;
}

