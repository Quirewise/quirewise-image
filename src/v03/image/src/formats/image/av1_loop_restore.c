/* AV1 loop-restoration application: Wiener and SGR projection over
 * decoded tiles. */

#include "av1_internal.h"
#include "av1_scan_tables.h"
#include "av1_txb_tables.h"
#include "av1_qm_tables.h"
#include "av1_mv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "av1_tile_private.h"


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

QW_AV1_LOCAL void av1_lr_apply(QwAv1DecoderState *state)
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