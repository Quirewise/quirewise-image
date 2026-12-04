/* AV1 deblocking loop filter (specification section 7.14).
 *
 * The filter runs over every 4x4 boundary of every plane, first vertically
 * (pass 0) and then horizontally (pass 1), with the adaptive strength,
 * filter-size, mask and narrow/wide filter processes of the specification.
 */
#include "av1_internal.h"

#include <string.h>

#define QWAV1_MI_SIZE 4

static int lf_clip3(int low, int high, int value)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static int lf_abs(int value)
{
    return value < 0 ? -value : value;
}

static int lf_round2(int value, int bits)
{
    if (bits <= 0) return value;
    return (value + (1 << (bits - 1))) >> bits;
}

static int lf_tx_at(const QwAv1DecoderState *state, int plane, int row,
                    int col)
{
    int value;
    if (row < 0 || col < 0 || row >= state->mi_rows ||
        col >= state->mi_cols)
        return TX_4X4;
    value = state->lf_tx[plane][(size_t)row * (size_t)state->mi_stride + col];
    return value ? value : TX_4X4;
}

static QwAv1BlockInfo *lf_mi_at(QwAv1DecoderState *state, int row, int col)
{
    if (row < 0 || col < 0 || row >= state->mi_rows ||
        col >= state->mi_cols)
        return NULL;
    return &state->mi[(size_t)row * (size_t)state->mi_stride + col];
}

/* Adaptive filter strength selection (7.14.5) + derived limits (7.14.4). */
static void lf_strength(QwAv1DecoderState *state, int plane, int pass, int row,
                        int col, int *lvl_out, int *limit_out,
                        int *blimit_out, int *thresh_out)
{
    const QwAv1FrameHeader *fh = state->frame;
    QwAv1BlockInfo *info = lf_mi_at(state, row, col);
    int i = plane == 0 ? pass : plane + 1;
    int lvl = fh->loop_filter_level[i];
    int shift;
    int limit;
    if (info && fh->loop_filter_delta_enabled) {
        int n_shift;
        lvl = lf_clip3(0, 63, lvl);
        n_shift = lvl >> 5;
        lvl = lf_clip3(0, 63,
                       lvl + (fh->loop_filter_ref_deltas[0]
                              << n_shift));
    }
    if (fh->loop_filter_sharpness > 4) shift = 2;
    else if (fh->loop_filter_sharpness > 0) shift = 1;
    else shift = 0;
    if (fh->loop_filter_sharpness > 0)
        limit = lf_clip3(1, 9 - fh->loop_filter_sharpness, lvl >> shift);
    else {
        limit = lvl >> shift;
        if (limit < 1) limit = 1;
    }
    *lvl_out = lvl;
    *limit_out = limit;
    *blimit_out = 2 * (lvl + 2) + limit;
    *thresh_out = lvl >> 4;
}

static int lf_get(const QwAv1Plane *plane, int x, int y)
{
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= plane->width) x = plane->width - 1;
    if (y >= plane->height) y = plane->height - 1;
    return plane->data[(size_t)y * plane->stride + x];
}

static void lf_put(QwAv1Plane *plane, int x, int y, int value)
{
    int max_value = 255;
    if (x < 0 || y < 0 || x >= plane->width || y >= plane->height) return;
    if (value < 0) value = 0;
    if (value > max_value) value = max_value;
    plane->data[(size_t)y * plane->stride + x] = (uint16_t)value;
}

/* Filter mask, narrow filter and wide filter (7.14.6). */
static void lf_sample(QwAv1DecoderState *state, int plane, int x, int y,
                      int limit, int blimit, int thresh, int dx, int dy,
                      int filter_size)
{
    QwAv1Plane *p = &state->image.planes[plane];
    int bd = state->bit_depth;
    int offset = 0x80 << (bd - 8);
    int limit_bd = limit << (bd - 8);
    int blimit_bd = blimit << (bd - 8);
    int thresh_bd = thresh << (bd - 8);
    int q0 = lf_get(p, x, y);
    int q1 = lf_get(p, x + dx, y + dy);
    int q2 = lf_get(p, x + dx * 2, y + dy * 2);
    int q3 = lf_get(p, x + dx * 3, y + dy * 3);
    int q4 = lf_get(p, x + dx * 4, y + dy * 4);
    int q5 = lf_get(p, x + dx * 5, y + dy * 5);
    int q6 = lf_get(p, x + dx * 6, y + dy * 6);
    int p0 = lf_get(p, x - dx, y - dy);
    int p1 = lf_get(p, x - dx * 2, y - dy * 2);
    int p2 = lf_get(p, x - dx * 3, y - dy * 3);
    int p3 = lf_get(p, x - dx * 4, y - dy * 4);
    int p4 = lf_get(p, x - dx * 5, y - dy * 5);
    int p5 = lf_get(p, x - dx * 6, y - dy * 6);
    int p6 = lf_get(p, x - dx * 7, y - dy * 7);
    int hev, filter_len, mask, flat = 1, flat2 = 1;
    int filter_mask;
    if (lf_abs(p1 - p0) > thresh_bd || lf_abs(q1 - q0) > thresh_bd)
        hev = 1;
    else
        hev = 0;
    if (filter_size == 4) filter_len = 4;
    else if (plane != 0) filter_len = 6;
    else if (filter_size == 8) filter_len = 8;
    else filter_len = 16;
    mask = 0;
    if (lf_abs(p1 - p0) > limit_bd) mask = 1;
    if (lf_abs(q1 - q0) > limit_bd) mask = 1;
    if (lf_abs(p0 - q0) * 2 + lf_abs(p1 - q1) / 2 > blimit_bd) mask = 1;
    if (filter_len >= 6) {
        if (lf_abs(p2 - p1) > limit_bd) mask = 1;
        if (lf_abs(q2 - q1) > limit_bd) mask = 1;
    }
    if (filter_len >= 8) {
        if (lf_abs(p3 - p2) > limit_bd) mask = 1;
        if (lf_abs(q3 - q2) > limit_bd) mask = 1;
    }
    filter_mask = mask == 0;
    if (!filter_mask) return;
    if (filter_size >= 8) {
        int threshold = 1 << (bd - 8);
        flat = 1;
        if (lf_abs(p1 - p0) > threshold) flat = 0;
        if (lf_abs(q1 - q0) > threshold) flat = 0;
        if (lf_abs(p2 - p0) > threshold) flat = 0;
        if (lf_abs(q2 - q0) > threshold) flat = 0;
        if (filter_len >= 8) {
            if (lf_abs(p3 - p0) > threshold) flat = 0;
            if (lf_abs(q3 - q0) > threshold) flat = 0;
        }
    }
    if (filter_size >= 16) {
        int threshold = 1 << (bd - 8);
        flat2 = 1;
        if (lf_abs(p6 - p0) > threshold) flat2 = 0;
        if (lf_abs(q6 - q0) > threshold) flat2 = 0;
        if (lf_abs(p5 - p0) > threshold) flat2 = 0;
        if (lf_abs(q5 - q0) > threshold) flat2 = 0;
        if (lf_abs(p4 - p0) > threshold) flat2 = 0;
        if (lf_abs(q4 - q0) > threshold) flat2 = 0;
    }
    if (filter_size == 4 || !flat) {
        /* Narrow filter (7.14.6.3). */
        int lo = -(1 << (bd - 1));
        int hi = (1 << (bd - 1)) - 1;
        int ps1 = p1 - offset, ps0 = p0 - offset;
        int qs0 = q0 - offset, qs1 = q1 - offset;
        int filter = hev ? lf_clip3(lo, hi, ps1 - qs1) : 0;
        int filter1, filter2;
        filter = lf_clip3(lo, hi, filter + 3 * (qs0 - ps0));
        filter1 = lf_clip3(lo, hi, filter + 4) >> 3;
        filter2 = lf_clip3(lo, hi, filter + 3) >> 3;
        lf_put(p, x, y, lf_clip3(lo, hi, qs0 - filter1) + offset);
        lf_put(p, x - dx, y - dy, lf_clip3(lo, hi, ps0 + filter2) + offset);
        if (!hev) {
            int f = lf_round2(filter1, 1);
            lf_put(p, x + dx, y + dy, lf_clip3(lo, hi, qs1 - f) + offset);
            lf_put(p, x - dx * 2, y - dy * 2,
                   lf_clip3(lo, hi, ps1 + f) + offset);
        }
    } else if (filter_size == 8 || !flat2) {
        /* Wide filter with log2Size = 3. */
        int n = plane == 0 ? 3 : 2;
        int n2 = plane == 0 ? 0 : 1;
        int f[6];
        for (int i = -n; i < n; ++i) {
            int t = 0;
            for (int j = -n; j <= n; ++j) {
                int pp = lf_clip3(-(n + 1), n, i + j);
                int tap = lf_abs(j) <= n2 ? 2 : 1;
                t += lf_get(p, x + pp * dx, y + pp * dy) * tap;
            }
            f[i + n] = lf_round2(t, 3);
        }
        for (int i = -n; i < n; ++i)
            lf_put(p, x + i * dx, y + i * dy, f[i + n]);
    } else {
        /* Wide filter with log2Size = 4 (luma 16-tap). */
        int n = 6;
        int n2 = 1;
        int f[12];
        for (int i = -n; i < n; ++i) {
            int t = 0;
            for (int j = -n; j <= n; ++j) {
                int pp = lf_clip3(-(n + 1), n, i + j);
                int tap = lf_abs(j) <= n2 ? 2 : 1;
                t += lf_get(p, x + pp * dx, y + pp * dy) * tap;
            }
            f[i + n] = lf_round2(t, 4);
        }
        for (int i = -n; i < n; ++i)
            lf_put(p, x + i * dx, y + i * dy, f[i + n]);
    }
}

static void lf_edge(QwAv1DecoderState *state, int plane, int pass, int row,
                    int col)
{
    int sub_x = plane ? state->seq->subsampling_x : 0;
    int sub_y = plane ? state->seq->subsampling_y : 0;
    int dx = pass == 0 ? 1 : 0;
    int dy = pass == 0 ? 0 : 1;
    int x = col * QWAV1_MI_SIZE;
    int y = row * QWAV1_MI_SIZE;
    int xp, yp, prev_row, prev_col;
    int info_row = row | sub_y;
    int info_col = col | sub_x;
    QwAv1BlockInfo *info;
    QwAv1BlockInfo *prev_info;
    int tx_size, prev_tx_size, filter_size, base_size;
    int lvl, limit, blimit, thresh;
    int is_tx_edge, is_block_edge, apply_filter;
    if (x >= state->image.width || y >= state->image.height) return;
    if (pass == 0 && x == 0) return;
    if (pass == 1 && y == 0) return;
    xp = x >> sub_x;
    yp = y >> sub_y;
    prev_row = row - (dy << sub_y);
    prev_col = col - (dx << sub_x);
    info = lf_mi_at(state, info_row, info_col);
    prev_info = lf_mi_at(state, prev_row | sub_y, prev_col | sub_x);
    if (!info) return;
    tx_size = lf_tx_at(state, plane, info_row, info_col);
    prev_tx_size = lf_tx_at(state, plane, prev_row | sub_y,
                            prev_col | sub_x);
    if (pass == 0)
        is_tx_edge = (xp % qwav1_tx_size_wide[tx_size]) == 0;
    else
        is_tx_edge = (yp % qwav1_tx_size_high[tx_size]) == 0;
    {
        int plane_size = qwav1_get_plane_block_size(
            info->bsize, sub_x, sub_y);
        int bw = plane_size == BLOCK_INVALID ? 4
                                             : qwav1_block_size_wide[plane_size];
        int bh = plane_size == BLOCK_INVALID ? 4
                                             : qwav1_block_size_high[plane_size];
        if (pass == 0)
            is_block_edge = (xp % bw) == 0;
        else
            is_block_edge = (yp % bh) == 0;
    }
    apply_filter = is_tx_edge && (is_block_edge || !info->skip);
    if (pass == 0)
        base_size = qwav1_tx_size_wide[prev_tx_size] <
                            qwav1_tx_size_wide[tx_size]
                        ? qwav1_tx_size_wide[prev_tx_size]
                        : qwav1_tx_size_wide[tx_size];
    else
        base_size = qwav1_tx_size_high[prev_tx_size] <
                            qwav1_tx_size_high[tx_size]
                        ? qwav1_tx_size_high[prev_tx_size]
                        : qwav1_tx_size_high[tx_size];
    filter_size = plane == 0 ? (base_size < 16 ? base_size : 16)
                             : (base_size < 8 ? base_size : 8);
    lf_strength(state, plane, pass, info_row, info_col, &lvl, &limit, &blimit,
                &thresh);
    if (lvl == 0) {
        lf_strength(state, plane, pass, prev_row | sub_y, prev_col | sub_x,
                    &lvl, &limit, &blimit, &thresh);
    }
    (void)prev_info;
    for (int i = 0; i < QWAV1_MI_SIZE; ++i) {
        if (apply_filter && lvl > 0)
            lf_sample(state, plane, xp + dy * i, yp + dx * i, limit, blimit,
                      thresh, dx, dy, filter_size);
    }
}

void qwav1_loop_filter(QwAv1DecoderState *state)
{
    int num_planes = state->image.num_planes;
    if (!state || state->frame->coded_lossless) return;
    if (!state->frame->loop_filter_level[0] &&
        !state->frame->loop_filter_level[1])
        return;
    for (int plane = 0; plane < num_planes && plane < 3; ++plane) {
        int sub_x = plane ? state->seq->subsampling_x : 0;
        int sub_y = plane ? state->seq->subsampling_y : 0;
        int row_step = plane ? (1 << sub_y) : 1;
        int col_step = plane ? (1 << sub_x) : 1;
        if (plane > 0 && state->frame->loop_filter_level[1 + plane] == 0)
            continue;
        for (int pass = 0; pass < 2; ++pass) {
            for (int row = 0; row < state->mi_rows; row += row_step)
                for (int col = 0; col < state->mi_cols; col += col_step)
                    lf_edge(state, plane, pass, row, col);
        }
    }
}