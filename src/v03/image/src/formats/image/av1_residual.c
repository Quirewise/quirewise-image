/* AV1 residual and palette reading: loop-restoration coefficients,
 * partition/tx syntax, transform coefficients and palette tokens. */

#include "av1_internal.h"
#include "av1_scan_tables.h"
#include "av1_txb_tables.h"
#include "av1_qm_tables.h"
#include "av1_mv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "av1_tile_private.h"

/* ------------------------------------------------------------------ */
/* Loop restoration: coefficient signalling (SGRPROJ / Wiener).        */
/* ------------------------------------------------------------------ */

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

QW_AV1_LOCAL void av1_read_lr_units(QwAv1DecoderState *st, int row, int col,
                              int bsize)
{
    int sb = st->seq->use_128x128_superblock ? BLOCK_128X128 : BLOCK_64X64;
    int sb_w, sb_h;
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


QW_AV1_LOCAL int av1_read_partition(QwAv1DecoderState *state, int row, int col,
                              int has_rows, int has_cols, int bsize)
{
    int ctx = av1_partition_context(state, row, col, bsize);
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

QW_AV1_LOCAL void av1_set_txfm_context(QwAv1DecoderState *state, int row, int col,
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

QW_AV1_LOCAL int av1_read_tx_size(QwAv1DecoderState *state, int row, int col,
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

QW_AV1_LOCAL int av1_get_qindex_for_segment(const QwAv1DecoderState *state,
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

QW_AV1_LOCAL int av1_read_coeffs_txb(QwAv1DecoderState *state, int plane,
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
    if (all_zero) {
        *out_cul_level = 0;
        state->eob = 0;
        state->tx_type = DCT_DCT;
        return !state->range.error;
    }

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

QW_AV1_LOCAL void av1_set_entropy_contexts(QwAv1DecoderState *state, int plane,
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

QW_AV1_LOCAL void av1_reset_entropy_context(QwAv1DecoderState *state, int row,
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

QW_AV1_LOCAL void av1_read_palette_colors_y(QwAv1DecoderState *state, int row,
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

QW_AV1_LOCAL void av1_read_palette_colors_uv(QwAv1DecoderState *state, int row,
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
    if (hash < 0 || hash > 8 || lookup[hash] < 0) return 0;
    return lookup[hash];
}

QW_AV1_LOCAL void av1_decode_palette_tokens(QwAv1DecoderState *state,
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
            if (r < 0 || r >= h || j < 0 || j >= w) continue;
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

QW_AV1_LOCAL void av1_palette_predict(QwAv1DecoderState *state, QwAv1BlockInfo *info,
                                int row, int col, int bsize,
                                const uint8_t *map_y, int stride_y,
                                const uint8_t *map_uv, int stride_uv)
{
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
        for (int i = 0; i < h; ++i) {
            for (int j = 0; j < w; ++j) {
                int idx = map[i * stride + j];
                int cidx = (plane == 0) ? idx : (plane == 1 ? 8 + idx
                                                           : 16 + idx);
                if (x0 + j >= p->width || y0 + i >= p->height || cidx < 0 ||
                    cidx >= 24)
                    continue;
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
