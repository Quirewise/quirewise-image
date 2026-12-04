/* AV1 intra prediction (first-party implementation).
 *
 * Implements the normative intra prediction processes of the AV1 specification
 * (section 7.11.2): DC, V, H, directional (with angle deltas, edge filter
 * disabled in the currently verified streams), smooth, smooth-v/h and paeth.
 * Filter-intra, CFL and palette are added in later rounds.
 */
#include "av1_internal.h"

#include <stdio.h>
#include <stdlib.h>

#include "av1_pred_tables.h"

#include <string.h>
#ifdef QWAV1_TRACE
#include <stdio.h>
#endif

#define QWAV1_MAX_PRED_EDGE (2 * QWAV1_MAX_TX_SIZE + 2)

static const int qwav1_mode_to_angle[INTRA_MODES] = {
    0, 90, 180, 45, 135, 113, 157, 203, 67
};

static int av1_clip_pixel(int value, int max_value)
{
    if (value < 0) return 0;
    if (value > max_value) return max_value;
    return value;
}

static int av1_round2(int value, int bits)
{
    return (value + (1 << (bits - 1))) >> bits;
}

static int av1_pixel(const QwAv1Plane *p, int x, int y)
{
    return p->data[(size_t)y * p->stride + x];
}

#define QWAV1_ENABLE_EDGE_FILTER 1

#if QWAV1_ENABLE_EDGE_FILTER
static int av1_edge_strength(int bs0, int bs1, int delta, int type)
{
    int d = delta < 0 ? -delta : delta;
    int blk = bs0 + bs1;
    if (type == 0) {
        if (blk <= 8) return d >= 56;
        if (blk <= 16) return d >= 40;
        if (blk <= 24) return (d >= 8) + (d >= 16) + (d >= 32);
        if (blk <= 32) return (d >= 1) + (d >= 4) + (d >= 32);
        return (d >= 1) * 3;
    }
    if (blk <= 8) return (d >= 40) + (d >= 64);
    if (blk <= 16) return (d >= 20) + (d >= 48);
    if (blk <= 24) return (d >= 4) * 3;
    return (d >= 1) * 3;
}

static void av1_filter_edge(int *p, int size, int strength)
{
    static const int kernel[3][5] = {
        { 0, 4, 8, 4, 0 }, { 0, 5, 6, 5, 0 }, { 2, 4, 4, 4, 2 }
    };
    int edge[QWAV1_MAX_PRED_EDGE + 4];
    int filt = strength - 1;
    if (strength < 1 || strength > 3 || size > QWAV1_MAX_PRED_EDGE) return;
    memcpy(edge, p, (size_t)size * sizeof(int));
    for (int i = 1; i < size; ++i) {
        int sum = 0;
        for (int j = 0; j < 5; ++j) {
            int k = i - 2 + j;
            if (k < 0) k = 0;
            if (k > size - 1) k = size - 1;
            sum += edge[k] * kernel[filt][j];
        }
        p[i] = (sum + 8) >> 4;
    }
}

static void av1_upsample_edge(int *buf, int numPx, int maxv)
{
    int dup[QWAV1_MAX_PRED_EDGE + 5];
    dup[0] = buf[-1];
    for (int i = -1; i < numPx; ++i) dup[i + 2] = buf[i];
    dup[numPx + 2] = buf[numPx - 1];
    buf[-2] = dup[0];
    for (int i = 0; i < numPx; ++i) {
        int sv = -dup[i] + 9 * dup[i + 1] + 9 * dup[i + 2] - dup[i + 3];
        int v = (sv + 8) >> 4;
        if (v < 0) v = 0;
        if (v > maxv) v = maxv;
        buf[2 * i - 1] = v;
        buf[2 * i] = dup[i + 2];
    }
}

static int av1_use_edge_upsample(int bs0, int bs1, int delta, int type)
{
    int d = delta < 0 ? -delta : delta;
    int blk = bs0 + bs1;
    if (d == 0 || d >= 40) return 0;
    return type ? (blk <= 8) : (blk <= 16);
}
#endif

static int av1_log2_size(int size)
{
    int log2 = 0;
    while ((1 << log2) < size) ++log2;
    return log2;
}

static void av1_apply_cfl(QwAv1DecoderState *state, int plane, int x, int y,
                          int w, int h, int alpha)
{
    QwAv1Plane *dst = &state->image.planes[plane];
    QwAv1Plane *luma = &state->image.planes[0];
    int ssx = state->seq->subsampling_x;
    int ssy = state->seq->subsampling_y;
    int lw = 1 << ssx;
    int lh = 1 << ssy;
    int l[32 * 32];
    int sum = 0;
    int avg;
    int max_value = (1 << state->bit_depth) - 1;
    if (w * h > 32 * 32) return;
    for (int i = 0; i < h; ++i) {
        int ly = (y + i) << ssy;
        if (ly > luma->height - lh) ly = luma->height - lh;
        for (int j = 0; j < w; ++j) {
            int lx = (x + j) << ssx;
            int t = 0;
            int v;
            if (lx > luma->width - lw) lx = luma->width - lw;
            for (int dy = 0; dy < lh; ++dy)
                for (int dx = 0; dx < lw; ++dx)
                    t += luma->data[(size_t)(ly + dy) * luma->stride + lx + dx];
            v = t << (3 - ssx - ssy);
            l[i * w + j] = v;
            sum += v;
        }
    }
    avg = (sum + (1 << (av1_log2_size(w) + av1_log2_size(h) - 1))) >>
          (av1_log2_size(w) + av1_log2_size(h));
    if (getenv("OURCFL2") && plane == 1 && x == 0 && y == 4) {
        fprintf(stderr, "OURCFL2 alpha=%d dc0=%d ac:", alpha,
                dst->data[(size_t)y * dst->stride + x]);
        for (int q = 0; q < 16; ++q) fprintf(stderr, " %d", l[q]);
        fprintf(stderr, " avg=%d\n", avg);
    }
    if (getenv("OURCFL") && plane == 1 && x == 8 && y == 8)
        fprintf(stderr,
                "OURCFL p=%d x=%d y=%d w=%d h=%d alpha=%d avg=%d l0=%d l1=%d "
                "dc0=%d\n",
                plane, x, y, w, h, alpha, avg, l[0], l[1],
                dst->data[(size_t)y * dst->stride + x]);
    for (int i = 0; i < h; ++i) {
        for (int j = 0; j < w; ++j) {
            int dc = dst->data[(size_t)(y + i) * dst->stride + x + j];
            int diff = alpha * (l[i * w + j] - avg);
            int scaled;
            int value;
            if (diff < 0) scaled = -((-diff + 32) >> 6);
            else scaled = (diff + 32) >> 6;
            value = dc + scaled;
            if (value < 0) value = 0;
            if (value > max_value) value = max_value;
            dst->data[(size_t)(y + i) * dst->stride + x + j] =
                (uint16_t)value;
        }
    }
}

void qwav1_predict_intra_block(QwAv1DecoderState *state, int plane, int x,
                               int y, int w, int h, int mode, int angle_delta,
                               int use_filter_intra, int filter_intra_mode,
                               int cfl_alpha, int cfl_dc, int have_above_right,
                               int have_below_left, int filter_type)
{
    QwAv1Plane *p;
    int is_cfl;
    (void)filter_type;
    if (mode == UV_CFL_PRED && plane > 0) {
        is_cfl = 1;
        mode = DC_PRED;
    } else {
        is_cfl = 0;
    }
    int above_buf[2 * QWAV1_MAX_PRED_EDGE + 8];
    int left_buf[2 * QWAV1_MAX_PRED_EDGE + 8];
    int *above = above_buf + 2;
    int *left = left_buf + 2;
    int upsample_above = 0;
    int upsample_left = 0;
    int base_above;
    int base_left;
    int base_center;
    int have_above;
    int have_left;
    int max_x;
    int max_y;
    (void)use_filter_intra;
    (void)filter_intra_mode;
    if (!state || !state->image.planes[plane].data) return;
    p = &state->image.planes[plane];
    if (w <= 0 || h <= 0 || w > QWAV1_MAX_TX_SIZE || h > QWAV1_MAX_TX_SIZE)
        return;
    if (x < 0 || y < 0 || x >= p->width || y >= p->height) return;
    if (x + w > p->width + QWAV1_PLANE_PAD ||
        y + h > p->height + QWAV1_PLANE_PAD)
        return;
    if (is_cfl && cfl_dc >= 0) {
        for (int i = 0; i < h; ++i)
            for (int j = 0; j < w; ++j)
                p->data[(size_t)(y + i) * p->stride + x + j] =
                    (uint16_t)cfl_dc;
        av1_apply_cfl(state, plane, x, y, w, h, cfl_alpha);
        return;
    }
    base_above = (1 << (state->bit_depth - 1)) - 1;
    base_left = (1 << (state->bit_depth - 1)) + 1;
    base_center = 1 << (state->bit_depth - 1);
    max_x = p->width - 1;
    max_y = p->height - 1;
    have_above = y > 0;
    have_left = x > 0;

    if (have_above && have_left)
        above[-1] = left[-1] = av1_pixel(p, x - 1, y - 1);
    else if (have_above)
        above[-1] = left[-1] = av1_pixel(p, x, y - 1);
    else if (have_left)
        above[-1] = left[-1] = av1_pixel(p, x - 1, y);
    else
        above[-1] = left[-1] = base_center;

    {
        int above_limit = x + (have_above_right ? 2 * w : w) - 1;
        int left_limit = y + (have_below_left ? 2 * h : h) - 1;
        if (above_limit > max_x) above_limit = max_x;
        if (left_limit > max_y) left_limit = max_y;
        for (int k = 0; k < w + h + 1; ++k) {
            if (have_above) {
                int sx = x + k;
                if (sx > above_limit) sx = above_limit;
                above[k] = av1_pixel(p, sx, y - 1);
            } else if (have_left) {
                above[k] = av1_pixel(p, x - 1, y);
            } else {
                above[k] = base_above;
            }
            if (have_left) {
                int sy = y + k;
                if (sy > left_limit) sy = left_limit;
                left[k] = av1_pixel(p, x - 1, sy);
            } else if (have_above) {
                left[k] = av1_pixel(p, x, y - 1);
            } else {
                left[k] = base_left;
            }
        }
    }

    (void)filter_type;
#if QWAV1_ENABLE_EDGE_FILTER
    if (state->seq->enable_intra_edge_filter &&
        (mode == V_PRED || mode == H_PRED || mode == D45_PRED ||
         mode == D67_PRED || mode == D113_PRED || mode == D135_PRED ||
         mode == D157_PRED || mode == D203_PRED)) {
        int angle = qwav1_mode_to_angle[mode] + angle_delta * 3;
        if (angle < 0) angle += 360;
        if (angle >= 360) angle -= 360;
        if (angle != 90 && angle != 180) {
            int need_right = angle < 90;
            int need_bottom = angle > 180;
            int maxv = (1 << state->bit_depth) - 1;
            if (have_above && have_left && angle > 90 && angle < 180 &&
                w + h >= 24) {
                int sv = left[0] * 5 + above[-1] * 6 + above[0] * 5;
                sv = (sv + 8) >> 4;
                above[-1] = sv;
                left[-1] = sv;
            }
            if (have_above) {
                int strength =
                    av1_edge_strength(w, h, angle - 90, filter_type);
                if (strength) {
                    int n = w;
                    if (x + n - 1 > max_x) n = max_x - x + 1;
                    av1_filter_edge(above - 1,
                                    n + (need_right ? h : 0) + 1, strength);
                }
            }
            if (have_left) {
                int strength =
                    av1_edge_strength(h, w, angle - 180, filter_type);
                if (strength) {
                    int n = h;
                    if (y + n - 1 > max_y) n = max_y - y + 1;
                    av1_filter_edge(left - 1,
                                    n + (need_bottom ? w : 0) + 1, strength);
                }
            }
            upsample_above =
                av1_use_edge_upsample(w, h, angle - 90, filter_type);
            upsample_left =
                av1_use_edge_upsample(w, h, angle - 180, filter_type);
            if (upsample_above)
                av1_upsample_edge(above, w + (need_right ? h : 0), maxv);
            if (upsample_left)
                av1_upsample_edge(left, h + (need_bottom ? w : 0), maxv);
        }
    }
#endif

    if (use_filter_intra && plane == 0) {
        int w4 = w >> 2;
        int h2 = h >> 1;
        for (int i2 = 0; i2 < h2; ++i2) {
            for (int j4 = 0; j4 < w4; ++j4) {
                int nb[7];
                for (int i = 0; i < 7; ++i) {
                    if (i < 5) {
                        if (i2 == 0)
                            nb[i] = above[(j4 << 2) + i - 1];
                        else if (j4 == 0 && i == 0)
                            nb[i] = left[(i2 << 1) - 1];
                        else
                            nb[i] = p->data[(size_t)(y + ((i2 << 1) - 1)) *
                                               p->stride +
                                           x + (j4 << 2) + i - 1];
                    } else {
                        if (j4 == 0)
                            nb[i] = left[(i2 << 1) + i - 5];
                        else
                            nb[i] = p->data[(size_t)(y + (i2 << 1) + i - 5) *
                                               p->stride +
                                           x + (j4 << 2) - 1];
                    }
                }
                for (int i1 = 0; i1 < 2; ++i1) {
                    for (int j1 = 0; j1 < 4; ++j1) {
                        int pr = 0;
                        int value;
                        for (int i = 0; i < 7; ++i)
                            pr += qwav1_filter_intra_taps[filter_intra_mode]
                                                         [(i1 << 2) + j1][i] *
                                  nb[i];
                        if (pr < 0)
                            value = -(((-pr) + (1 << 3)) >> 4);
                        else
                            value = (pr + (1 << 3)) >> 4;
                        p->data[(size_t)(y + (i2 << 1) + i1) * p->stride + x +
                                (j4 << 2) + j1] =
                            (uint16_t)av1_clip_pixel(value,
                                                     (1 << state->bit_depth) - 1);
                    }
                }
            }
        }
#ifdef QWAV1_TRACE
        if (x == 24 && y == 0 && plane == 0) {
            fprintf(stderr, "OURFI mode=%d:", filter_intra_mode);
            for (int q = 0; q < 8; ++q)
                fprintf(stderr, " %u",
                        p->data[(size_t)y * p->stride + x + q]);
            fprintf(stderr, "\n");
        }
#endif
        return;
    }

    if (mode == DC_PRED) {
        int sum = 0;
        if (getenv("DCDBG") && plane == 1 && x == 0 && y == 4)
            fprintf(stderr, "DCDBG x=%d y=%d w=%d h=%d aa=%d al=%d left0..7="
                    "%d %d %d %d %d %d %d %d\n", x, y, w, h, have_above,
                    have_left, left[0], left[1], left[2], left[3], left[4],
                    left[5], left[6], left[7]);
        if (have_above && have_left) {
            for (int k = 0; k < w; ++k) sum += above[k];
            for (int k = 0; k < h; ++k) sum += left[k];
            sum += (w + h) >> 1;
            sum /= (w + h);
#ifdef QWAV1_TRACE
            if (x == 24 && y == 0 && plane == 0)
                fprintf(stderr,
                        "DC12,8 above=%d,%d,%d,%d left=%d,%d,%d,%d sum=%d\n",
                        above[0], above[1], above[2], above[3], left[0],
                        left[1], left[2], left[3], sum);
#endif
        } else if (have_left) {
            for (int k = 0; k < h; ++k) sum += left[k];
            sum = av1_clip_pixel((sum + (h >> 1)) >> av1_log2_size(h),
                                 (1 << state->bit_depth) - 1);
        } else if (have_above) {
            for (int k = 0; k < w; ++k) sum += above[k];
            sum = av1_clip_pixel((sum + (w >> 1)) >> av1_log2_size(w),
                                 (1 << state->bit_depth) - 1);
        } else {
            sum = 1 << (state->bit_depth - 1);
        }
        for (int i = 0; i < h; ++i)
            for (int j = 0; j < w; ++j)
                p->data[(size_t)(y + i) * p->stride + x + j] = (uint16_t)sum;
        if (is_cfl) av1_apply_cfl(state, plane, x, y, w, h, cfl_alpha);
        return;
    }

    if (mode == V_PRED && angle_delta == 0) {
        for (int i = 0; i < h; ++i)
            for (int j = 0; j < w; ++j)
                p->data[(size_t)(y + i) * p->stride + x + j] =
                    (uint16_t)above[j];
        return;
    }

    if (mode == H_PRED && angle_delta == 0) {
        for (int i = 0; i < h; ++i)
            for (int j = 0; j < w; ++j)
                p->data[(size_t)(y + i) * p->stride + x + j] =
                    (uint16_t)left[i];
        return;
    }

    if (mode == SMOOTH_PRED || mode == SMOOTH_V_PRED ||
        mode == SMOOTH_H_PRED) {
        if (getenv("OURSMP") && plane == 1 && x == 4 && y == 4) {
            fprintf(stderr, "OURSMP above:%d %d %d %d left:%d %d %d %d "
                    "aa=%d al=%d\n", above[0], above[1], above[2], above[3],
                    left[0], left[1], left[2], left[3], have_above,
                    have_left);
        }
        int log2w = av1_log2_size(w);
        int log2h = av1_log2_size(h);
        const uint16_t *wx = qwav1_sm_weights[log2w - 2];
        const uint16_t *wy = qwav1_sm_weights[log2h - 2];
        for (int i = 0; i < h; ++i) {
            for (int j = 0; j < w; ++j) {
                int pred;
                if (mode == SMOOTH_PRED)
                    pred = av1_round2(wy[i] * above[j] +
                                          (256 - wy[i]) * left[h - 1] +
                                          wx[j] * left[i] +
                                          (256 - wx[j]) * above[w - 1],
                                      9);
                else if (mode == SMOOTH_V_PRED)
                    pred = av1_round2(wy[i] * above[j] +
                                          (256 - wy[i]) * left[h - 1],
                                      8);
                else
                    pred = av1_round2(wx[j] * left[i] +
                                          (256 - wx[j]) * above[w - 1],
                                      8);
                p->data[(size_t)(y + i) * p->stride + x + j] =
                    (uint16_t)av1_clip_pixel(pred,
                                             (1 << state->bit_depth) - 1);
            }
        }
        return;
    }

    if (getenv("OURD45") && plane == 0 && x == 0 && y == 4) {
        fprintf(stderr, "OURD45 above:%d %d %d %d %d %d %d %d left:%d %d %d "
                "%d %d %d %d %d\n", above[0], above[1], above[2], above[3],
                above[4], above[5], above[6], above[7], left[0], left[1],
                left[2], left[3], left[4], left[5], left[6], left[7]);
    }
    if (mode == PAETH_PRED) {
        for (int i = 0; i < h; ++i) {
            for (int j = 0; j < w; ++j) {
#ifdef QWAV1_TRACE
                if (x == 24 && y == 0 && plane == 0 && i == 0 && j < 2)
                    fprintf(stderr, "PAETHDBG above0=%d left0=%d am1=%d\n",
                            above[j], left[i], above[-1]);
#endif
                int base_v = above[j] + left[i] - above[-1];
                int p_left = base_v > left[i] ? base_v - left[i]
                                              : left[i] - base_v;
                int p_top = base_v > above[j] ? base_v - above[j]
                                              : above[j] - base_v;
                int p_top_left = base_v > above[-1] ? base_v - above[-1]
                                                    : above[-1] - base_v;
                int pred;
                if (p_left <= p_top && p_left <= p_top_left)
                    pred = left[i];
                else if (p_top <= p_top_left)
                    pred = above[j];
                else
                    pred = above[-1];
                p->data[(size_t)(y + i) * p->stride + x + j] =
                    (uint16_t)pred;
            }
        }
        return;
    }

    /* Directional prediction. */
    {
        int angle = qwav1_mode_to_angle[mode] + angle_delta * 3;
#ifdef QWAV1_TRACE
        if (x == 16 && y == 8 && plane == 0 && w == 8 && h == 8)
            fprintf(stderr, "RAW5=%d RAW0=%d ANG=%d\n", above[5], above[0],
                    angle);
        if (x == 24 && y == 0 && plane == 0)
            fprintf(stderr, "PREDDBG mode=%d above=%d left0=%d left1=%d a-1=%d\n",
                    mode, above[0], left[0], left[1], above[-1]);
#endif
#ifdef QWAV1_TRACE
        if (x == 28 && y == 0 && plane == 0)
            fprintf(stderr, "EDGE left: %d %d %d %d angle=%d\n", left[0],
                    left[1], left[2], left[3], angle);
#endif
        if (angle < 0) angle += 360;
        if (angle >= 360) angle -= 360;
        if (angle < 90) {
            int dx = qwav1_dr_intra_derivative[angle];
            int max_base = (w + h - 1) << upsample_above;
            for (int i = 0; i < h; ++i) {
                for (int j = 0; j < w; ++j) {
                    int idx = (i + 1) * dx;
                    int b = (idx >> (6 - upsample_above)) +
                            (j << upsample_above);
                    int shift = ((idx << upsample_above) >> 1) & 31;
                    int pred;
                    if (b < max_base)
                        pred = av1_round2(above[b] * (32 - shift) +
                                              above[b + 1] * shift,
                                          5);
                    else
                        pred = above[max_base];
                    p->data[(size_t)(y + i) * p->stride + x + j] =
                        (uint16_t)pred;
                }
            }
        } else if (angle < 180) {
            int dx = qwav1_dr_intra_derivative[180 - angle];
            int dy = qwav1_dr_intra_derivative[angle - 90];
            for (int i = 0; i < h; ++i) {
                for (int j = 0; j < w; ++j) {
                    int idx = (j << 6) - (i + 1) * dx;
                    int b = idx >> (6 - upsample_above);
                    int pred;
                    if (b >= -(1 << upsample_above)) {
                        int shift = ((idx << upsample_above) >> 1) & 31;
                        pred = av1_round2(above[b] * (32 - shift) +
                                              above[b + 1] * shift,
                                          5);
                    } else {
                        int idx2 = (i << 6) - (j + 1) * dy;
                        int b2 = idx2 >> (6 - upsample_left);
                        int shift = ((idx2 << upsample_left) >> 1) & 31;
                        pred = av1_round2(left[b2] * (32 - shift) +
                                              left[b2 + 1] * shift,
                                          5);
                    }
                    p->data[(size_t)(y + i) * p->stride + x + j] =
                        (uint16_t)pred;
                }
            }
        } else {
            int dy = qwav1_dr_intra_derivative[270 - angle];
            for (int i = 0; i < h; ++i) {
                for (int j = 0; j < w; ++j) {
                    int idx = (j + 1) * dy;
                    int b = (idx >> (6 - upsample_left)) + (i << upsample_left);
                    int shift = ((idx << upsample_left) >> 1) & 31;
                    int pred = av1_round2(left[b] * (32 - shift) +
                                              left[b + 1] * shift,
                                          5);
                    p->data[(size_t)(y + i) * p->stride + x + j] =
                        (uint16_t)pred;
                }
            }
        }
#ifdef QWAV1_TRACE
        if (plane == 0 && w == 8 && h == 8 && angle > 0 && angle < 90) {
            static int ourp_dbg;
            if (ourp_dbg < 3) {
                ++ourp_dbg;
                fprintf(stderr, "OURP p=%d:", angle);
                for (int q = 0; q < 8; ++q)
                    fprintf(stderr, " %u",
                            p->data[(size_t)y * p->stride + x + q]);
                fprintf(stderr, "\n");
                fprintf(stderr, "OURARR:");
                for (int q = -1; q < 17; ++q)
                    fprintf(stderr, " %d", above[q]);
                fprintf(stderr, "\n");
            }
        }
#endif
    }
}


