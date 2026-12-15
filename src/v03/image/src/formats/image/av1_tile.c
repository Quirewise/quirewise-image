#include "av1_internal.h"
#include "av1_scan_tables.h"
#include "av1_txb_tables.h"
#include "av1_qm_tables.h"
#include "av1_mv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "av1_tile_private.h"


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

QW_AV1_LOCAL const int qwav1_txb_bhl_tab[QWAV1_TX_SIZES_ALL] = {
    2, 3, 4, 5, 5, 3, 2, 4, 3, 5, 4, 5, 5, 4, 2, 5, 3, 5, 4
};

QW_AV1_LOCAL const int qwav1_txb_wide_tab[QWAV1_TX_SIZES_ALL] = {
    4, 8, 16, 32, 32, 4, 8, 8, 16, 16, 32, 32, 32, 4, 16, 8, 32, 16, 32
};

QW_AV1_LOCAL const int qwav1_txb_high_tab[QWAV1_TX_SIZES_ALL] = {
    4, 8, 16, 32, 32, 8, 4, 16, 8, 32, 16, 32, 32, 16, 4, 32, 8, 32, 16
};

QW_AV1_LOCAL const int qwav1_tx_scale_tab[QWAV1_TX_SIZES_ALL] = {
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

QW_AV1_LOCAL const int qwav1_num_ext_tx_set[EXT_TX_SET_TYPES] = {1, 2, 5, 7, 12, 16};

QW_AV1_LOCAL const int qwav1_ext_tx_inv[EXT_TX_SET_TYPES][QWAV1_TX_TYPES] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 0, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 0, 10, 11, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {9, 10, 11, 0, 1, 2, 4, 5, 3, 6, 7, 8, 0, 0, 0, 0},
    {9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 4, 5, 3, 6, 7, 8}
};

QW_AV1_LOCAL const int qwav1_tx_type_class[QWAV1_TX_TYPES] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 1, 2, 1, 2, 1
};

QW_AV1_LOCAL const int qwav1_bsize_max_depth[QWAV1_BLOCK_SIZES_ALL] = {
    0, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2
};

QW_AV1_LOCAL const int qwav1_bsize_tx_cat[QWAV1_BLOCK_SIZES_ALL] = {
    0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 4, 4, 4, 2, 2, 3, 3, 4, 4
};

static const int qwav1_fimode_to_intradir[FILTER_INTRA_MODES] = {
    DC_PRED, V_PRED, H_PRED, D157_PRED, DC_PRED
};

QW_AV1_LOCAL const int qwav1_kskip[5][5] = {
    {1, 2, 2, 2, 3}, {2, 4, 4, 4, 5}, {2, 4, 4, 4, 5},
    {2, 4, 4, 4, 5}, {3, 5, 5, 5, 6}
};

QW_AV1_LOCAL const int qwav1_kdc_sign[4 * 16 + 1] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2
};

QW_AV1_LOCAL const int qwav1_nz1d_offset[32] = {
    26, 31, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36,
    36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36
};

QW_AV1_LOCAL QwAv1BlockInfo *av1_block_at(QwAv1DecoderState *state, int row, int col)
{
    return &state->mi[(size_t)row * (size_t)state->mi_stride + (size_t)col];
}

QW_AV1_LOCAL int av1_avail_up(const QwAv1DecoderState *state, int row)
{
    return row > state->tile_mi_row_start;
}

QW_AV1_LOCAL int av1_avail_left(const QwAv1DecoderState *state, int col)
{
    return col > state->tile_mi_col_start;
}

QW_AV1_LOCAL int av1_tx_size_entropy_ctx(int tx_size)
{
    return (qwav1_txsize_sqr_map[tx_size] +
            qwav1_txsize_sqr_up_map[tx_size] + 1) >> 1;
}

QW_AV1_LOCAL int av1_padded_index(int index, int bhl)
{
    return index + ((index >> bhl) << 2);
}

QW_AV1_LOCAL int av1_clip3(int value)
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

QW_AV1_LOCAL int av1_ext_tx_set_type(int tx_size, int is_inter, int reduced)
{
    return qwav1_ext_tx_set_lookup[reduced != 0][is_inter != 0][tx_size];
}

QW_AV1_LOCAL int av1_get_ext_tx_set(int tx_size, int is_inter, int reduced)
{
    return qwav1_ext_tx_set_index[is_inter != 0]
                                 [av1_ext_tx_set_type(tx_size, is_inter, reduced)];
}

QW_AV1_LOCAL int av1_tx_size_from_mode(int bsize, int tx_mode)
{
    int largest = qwav1_tx_mode_to_biggest_tx_size[tx_mode];
    int max_rect = qwav1_max_txsize_rect_lookup[bsize];
    if (bsize == BLOCK_4X4)
        return QWAV1_MIN(qwav1_max_txsize_lookup[bsize], largest);
    if (qwav1_txsize_sqr_map[max_rect] <= largest) return max_rect;
    return largest;
}

QW_AV1_LOCAL int av1_partition_context(const QwAv1DecoderState *state, int row,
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

QW_AV1_LOCAL int av1_partition_cdf_length(int bsize)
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

QW_AV1_LOCAL void av1_gather_horz(uint16_t out[3], const uint16_t *in, int bsize)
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

QW_AV1_LOCAL void av1_gather_vert(uint16_t out[3], const uint16_t *in, int bsize)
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
    QwAv1BlockInfo *left = av1_avail_left(state, col)
        ? av1_block_at(state, row, col - 1) : NULL;
    int num_planes = state->num_planes;
    int skip;
    int segment;
    int angle_delta_y = 0;
    int angle_delta_uv = 0;
    (void)partition;

    memset(&info, 0, sizeof(info));
    info.coded = 1;
    info.bsize = (uint8_t)bsize;
    info.segment_id = 0;
    info.qindex = (int16_t)state->current_qindex;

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
    info.skip = (uint8_t)skip;
    info.segment_id = (uint8_t)segment;
    if (state->frame->segmentation.enabled)
        info.qindex = (int16_t)av1_get_qindex_for_segment(state, segment);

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
            goto intrabc_done;
        }
    }

    /* Intra mode. */
    {
        int above_ctx = above ? qwav1_intra_mode_context[above->mode] :
                                qwav1_intra_mode_context[DC_PRED];
        int left_ctx = left ? qwav1_intra_mode_context[left->mode] :
                             qwav1_intra_mode_context[DC_PRED];
        info.mode = (uint8_t)qwimage_range_read_symbol(
            &state->range, state->cdf.kf_y_mode_cdf[above_ctx][left_ctx],
            INTRA_MODES);
    }
    if (qwav1_use_angle_delta(bsize) && qwav1_is_directional_mode(info.mode)) {
        angle_delta_y = qwimage_range_read_symbol(
            &state->range,
            state->cdf.angle_delta_cdf[info.mode - V_PRED],
            2 * QWAV1_MAX_ANGLE_DELTA + 1) - QWAV1_MAX_ANGLE_DELTA;
    }
    info.angle_delta[PLANE_TYPE_Y] = (int8_t)angle_delta_y;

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
            map_y = (uint8_t *)malloc((size_t)w * h);
            if (!map_y) return 0;
            av1_decode_palette_tokens(state, &info, row, col, 0, map_y, w, h,
                                      state->bit_depth);
        }
        if (info.palette_size[1] && is_chroma_ref) {
            int w = qwav1_block_size_wide[bsize] >> state->seq->subsampling_x;
            int h = qwav1_block_size_high[bsize] >> state->seq->subsampling_y;
            map_uv = (uint8_t *)malloc((size_t)w * h);
            if (!map_uv) {
                free(map_y);
                return 0;
            }
            av1_decode_palette_tokens(state, &info, row, col, 1, map_uv, w, h,
                                      state->bit_depth);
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
    av1_set_txfm_context(state, row, col, bsize, info.tx_size, skip);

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
    if (!qwimage_av1_parse_still(data, size, &seq, &frame)) return 0;
    if (frame.frame_width <= 0 || frame.frame_height <= 0 ||
        frame.tiles.cols * frame.tiles.rows != frame.tile_count ||
        frame.tile_count != 1) {
        return 0;
    }
    memset(&state, 0, sizeof(state));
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
    tile_count = 1;
    for (int tile = 0; tile < tile_count; ++tile) {
        {
            const uint8_t *tp = frame.tile_ptr[tile];
            size_t tsz = frame.tile_size[tile];
            qwimage_range_init(&state.range, tp, tsz);
        }
        state.range.allow_update_cdf = !frame.disable_cdf_update;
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
    qwav1_loop_filter(&state);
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
    }
    qwav1_cdef_apply(&state);
    av1_lr_apply(&state);
    *out_image = state.image;
    memset(&state.image, 0, sizeof(state.image));
    av1_free_state(&state);
    return 1;
}

