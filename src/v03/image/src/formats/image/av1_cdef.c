/* AV1 CDEF (constrained directional enhancement filter), spec section 7.15. */
#include "av1_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The direction search below is verified bit-exactly against libaom's
 * cdef_find_dir_c; the filter application still differs on some blocks, so it
 * stays disabled until the remaining mismatch is resolved. */
#define QWAV1_ENABLE_CDEF 1

static const int cdef_directions[8][2][2] = {
    { { -1, 1 }, { -2, 2 } }, { { 0, 1 }, { -1, 2 } },
    { { 0, 1 }, { 0, 2 } },   { { 0, 1 }, { 1, 2 } },
    { { 1, 1 }, { 2, 2 } },   { { 1, 0 }, { 2, 1 } },
    { { 1, 0 }, { 2, 0 } },   { { 1, 0 }, { 2, -1 } }
};
static const int cdef_pri_taps[2][2] = { { 4, 2 }, { 3, 3 } };
static const int cdef_sec_taps[2][2] = { { 2, 1 }, { 2, 1 } };
static const int cdef_uv_dir[2][2][8] = {
    { { 0, 1, 2, 3, 4, 5, 6, 7 }, { 1, 2, 2, 2, 3, 4, 6, 0 } },
    { { 7, 0, 2, 4, 5, 6, 6, 6 }, { 0, 1, 2, 3, 4, 5, 6, 7 } }
};
static const int cdef_div_table[9] = { 0, 840, 420, 280, 210,
                                       168, 140, 120, 105 };

static int cdef_clip3(int low, int high, int value)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static int cdef_abs(int value)
{
    return value < 0 ? -value : value;
}

static int cdef_floor_log2(unsigned value)
{
    int log2 = 0;
    while (value > 1) {
        value >>= 1;
        ++log2;
    }
    return log2;
}

void qwav1_cdef_direction(const uint16_t *data, int stride, int bd,
                          int *y_dir, int *variance)
{
    int partial[8][15];
    int cost[8];
    int best_cost = 0;
    int best_dir = 0;
    int shift = bd - 8;
    memset(partial, 0, sizeof(partial));
    memset(cost, 0, sizeof(cost));
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) {
            int x = (data[(size_t)i * stride + j] >> shift) - 128;
            partial[0][i + j] += x;
            partial[1][i + j / 2] += x;
            partial[2][i] += x;
            partial[3][3 + i - j / 2] += x;
            partial[4][7 + i - j] += x;
            partial[5][3 - i / 2 + j] += x;
            partial[6][j] += x;
            partial[7][i / 2 + j] += x;
        }
    }
    for (int i = 0; i < 8; ++i) {
        cost[2] += partial[2][i] * partial[2][i];
        cost[6] += partial[6][i] * partial[6][i];
    }
    cost[2] *= cdef_div_table[8];
    cost[6] *= cdef_div_table[8];
    for (int i = 0; i < 7; ++i) {
        cost[0] += (partial[0][i] * partial[0][i] +
                    partial[0][14 - i] * partial[0][14 - i]) *
                   cdef_div_table[i + 1];
        cost[4] += (partial[4][i] * partial[4][i] +
                    partial[4][14 - i] * partial[4][14 - i]) *
                   cdef_div_table[i + 1];
    }
    cost[0] += partial[0][7] * partial[0][7] * cdef_div_table[8];
    cost[4] += partial[4][7] * partial[4][7] * cdef_div_table[8];
    for (int i = 1; i < 8; i += 2) {
        for (int j = 0; j < 5; ++j)
            cost[i] += partial[i][3 + j] * partial[i][3 + j];
        cost[i] *= cdef_div_table[8];
        for (int j = 0; j < 3; ++j)
            cost[i] += (partial[i][j] * partial[i][j] +
                        partial[i][10 - j] * partial[i][10 - j]) *
                       cdef_div_table[2 * j + 2];
    }
    for (int i = 0; i < 8; ++i) {
        if (cost[i] > best_cost) {
            best_cost = cost[i];
            best_dir = i;
        }
    }
    *y_dir = best_dir;
    *variance = (best_cost - cost[(best_dir + 4) & 7]) >> 10;
}

static void cdef_direction(QwAv1DecoderState *state, int r, int c, int *y_dir,
                           int *variance)
{
    QwAv1Plane *p = &state->image.planes[0];
    int x0 = c * 4;
    int y0 = r * 4;
    qwav1_cdef_direction(p->data + (size_t)y0 * p->stride + x0, p->stride,
                         state->bit_depth, y_dir, variance);
}

static int cdef_constrain(int diff, int threshold, int damping)
{
    int damping_adj, sign, value;
    if (!threshold) return 0;
    damping_adj = damping - cdef_floor_log2((unsigned)threshold);
    if (damping_adj < 0) damping_adj = 0;
    sign = diff < 0 ? -1 : 1;
    value = threshold - (cdef_abs(diff) >> damping_adj);
    if (value < 0) value = 0;
    if (value > cdef_abs(diff)) value = cdef_abs(diff);
    return sign * value;
}

static int cdef_get_at(QwAv1DecoderState *state, int plane, int x0, int y0,
                       int i, int j, int dir, int k, int sign, int sub_x,
                       int sub_y, int *available)
{
    int d = dir & 7;
    int x = x0 + j + sign * cdef_directions[d][k][1];
    int y = y0 + i + sign * cdef_directions[d][k][0];
    QwAv1Plane *p = &state->image.planes[plane];
    (void)sub_x;
    (void)sub_y;
    if (x < 0 || y < 0 || x >= p->width || y >= p->height) {
        *available = 0;
        return 0;
    }
    *available = 1;
    return p->data[(size_t)y * p->stride + x];
}

static void cdef_filter_block(QwAv1DecoderState *state, int plane, int r,
                              int c, int pri_str, int sec_str, int damping,
                              int dir, int clip_enabled, QwAv1Plane *out)
{
    int sub_x = plane ? state->seq->subsampling_x : 0;
    int sub_y = plane ? state->seq->subsampling_y : 0;
    int x0 = (c * 4) >> sub_x;
    int y0 = (r * 4) >> sub_y;
    int w = 8 >> sub_x;
    int h = 8 >> sub_y;
    int coeff_shift = state->bit_depth - 8;
    QwAv1Plane *in = &state->image.planes[plane];
    int pri_idx = (pri_str >> coeff_shift) & 1;

    for (int i = 0; i < h; ++i) {
        for (int j = 0; j < w; ++j) {
            int sum = 0;
            int x = in->data[(size_t)(y0 + i) * in->stride + x0 + j];
            int max_v = x;
            int min_v = x;
            for (int k = 0; k < 2; ++k) {
                for (int sign = -1; sign <= 1; sign += 2) {
                    int avail;
                    int p = cdef_get_at(state, plane, x0, y0, i, j, dir, k,
                                        sign, sub_x, sub_y, &avail);
                    if (avail) {
                        sum += cdef_pri_taps[pri_idx][k] *
                               cdef_constrain(p - x, pri_str, damping);
                        if (p > max_v) max_v = p;
                        if (p < min_v) min_v = p;
                    }
                    for (int dir_off = -2; dir_off <= 2; dir_off += 4) {
                        int s = cdef_get_at(state, plane, x0, y0, i, j,
                                            dir + dir_off, k, sign, sub_x,
                                            sub_y, &avail);
                        if (avail) {
                            int cval = cdef_constrain(s - x, sec_str, damping);
                            sum += cdef_sec_taps[pri_idx][k] * cval;

                            if (s > max_v) max_v = s;
                            if (s < min_v) min_v = s;
                        }
                    }
                }
            }
            {
                int value = x + ((8 + sum - (sum < 0)) >> 4);
                if (clip_enabled)
                    value = cdef_clip3(min_v, max_v, value);
                if (value < 0) value = 0;
                if (value > ((1 << state->bit_depth) - 1))
                    value = (1 << state->bit_depth) - 1;
                out->data[(size_t)(y0 + i) * out->stride + x0 + j] =
                    (uint16_t)value;
            }
        }
    }
}

void qwav1_cdef_apply(QwAv1DecoderState *state)
{
    const QwAv1FrameHeader *fh = state->frame;
    int num_planes = state->image.num_planes;
    QwAv1Image out;
#if !QWAV1_ENABLE_CDEF
    (void)fh;
    (void)num_planes;
    (void)out;
    (void)state;
    return;
#endif
    if (!state->seq->enable_cdef || fh->coded_lossless) return;
    if (!state->cdef_idx) return;
    memset(&out, 0, sizeof(out));
    out.width = state->image.width;
    out.height = state->image.height;
    out.bit_depth = state->image.bit_depth;
    out.num_planes = num_planes;
    out.subsampling_x = state->image.subsampling_x;
    out.subsampling_y = state->image.subsampling_y;
    for (int plane = 0; plane < num_planes; ++plane) {
        QwAv1Plane *src = &state->image.planes[plane];
        QwAv1Plane *dst = &out.planes[plane];
        dst->width = src->width;
        dst->height = src->height;
        dst->stride = src->width;
        dst->data = (uint16_t *)malloc((size_t)src->width * src->height *
                                       sizeof(uint16_t));
        if (!dst->data) {
            for (int k = 0; k < plane; ++k) free(out.planes[k].data);
            return;
        }
        for (int y = 0; y < src->height; ++y)
            memcpy(dst->data + (size_t)y * dst->stride,
                   src->data + (size_t)y * src->stride,
                   (size_t)src->width * sizeof(uint16_t));
    }
    for (int r = 0; r < state->mi_rows; r += 2) {
        for (int c = 0; c < state->mi_cols; c += 2) {
            int base_r = r & ~15;
            int base_c = c & ~15;
            int idx = state->cdef_idx[(size_t)base_r * state->mi_stride +
                                      base_c];
            int y_dir = 0;
            int variance = 0;
            int pri_y, sec_y, pri_uv, sec_uv;
            int skip;
            if (idx < 0) continue;
            skip = state->mi[(size_t)r * state->mi_stride + c].skip &&
                   state->mi[(size_t)(r + 1) * state->mi_stride + c].skip &&
                   state->mi[(size_t)r * state->mi_stride + c + 1].skip &&
                   state->mi[(size_t)(r + 1) * state->mi_stride + c + 1].skip;
            if (skip) continue;
            cdef_direction(state, r, c, &y_dir, &variance);
            pri_y = fh->cdef_y_strength[idx] & 0xf;
            sec_y = (fh->cdef_y_strength[idx] >> 4) & 7;
            pri_uv = fh->cdef_uv_strength[idx] & 0xf;
            sec_uv = (fh->cdef_uv_strength[idx] >> 4) & 7;
            {
                int var_str = (variance >> 6)
                                  ? cdef_floor_log2((unsigned)(variance >> 6))
                                  : 0;
                int pri_str;
                if (var_str > 12) var_str = 12;
                pri_str = pri_y << (state->bit_depth - 8);
                pri_str = variance ? (pri_str * (4 + var_str) + 8) >> 4 : 0;

                cdef_filter_block(
                    state, 0, r, c, pri_str,
                    sec_y << (state->bit_depth - 8),
                    fh->cdef_damping + (state->bit_depth - 8),
                    pri_y ? y_dir : 0, pri_str > 0 && sec_y > 0,
                    &out.planes[0]);
            }
            if (num_planes > 1) {
                int dir = (pri_uv == 0)
                              ? 0
                              : cdef_uv_dir[state->seq->subsampling_x]
                                           [state->seq->subsampling_y][y_dir];
                int damping = fh->cdef_damping + (state->bit_depth - 8) - 1;

                cdef_filter_block(
                    state, 1, r, c, pri_uv << (state->bit_depth - 8),
                    sec_uv << (state->bit_depth - 8), damping, dir,
                    pri_uv > 0 && sec_uv > 0, &out.planes[1]);
                cdef_filter_block(
                    state, 2, r, c, pri_uv << (state->bit_depth - 8),
                    sec_uv << (state->bit_depth - 8), damping, dir,
                    pri_uv > 0 && sec_uv > 0, &out.planes[2]);
            }
        }
    }
    for (int plane = 0; plane < num_planes; ++plane) {
        free(state->image.planes[plane].data);
        state->image.planes[plane] = out.planes[plane];
    }
}
