#include "hevc_recon.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "hevc_idct_matrix.h"

typedef struct {
    uint16_t pos;
    int16_t val;
} QwReconCoeff;

typedef struct {
    int16_t x, y;
    uint8_t log2;
    uint8_t cidx;
    uint8_t qp;
    uint32_t coeff_off;
    uint16_t n;
} QwReconTu;

typedef struct {
    int16_t x, y;
    uint8_t log2;
    uint8_t part;
    uint8_t npb;
    uint8_t modes[4];
    uint8_t cmode;
    uint32_t tu_off;
    uint16_t ntu;
} QwReconCu;

struct QwHevcRecon {
    int w, h;
    QwReconCu *cus;
    size_t ncu, cap_cu;
    QwReconTu *tus;
    size_t ntu, cap_tu;
    QwReconCoeff *co;
    size_t nco, cap_co;
    int cur_cu;
    uint8_t *y;
    uint8_t *cb;
    uint8_t *cr;
    int cw, ch;
    uint8_t *cdec; /* chroma decoded flags, cw/4 x ch/4 */
    int cup_off_cb, cup_off_cr; /* chroma qp offsets */
    int db_cup_off_cb, db_cup_off_cr; /* picture-level chroma offsets (deblock) */
    uint8_t *dec; /* per-4x4-cell decoded flag */
    int dw, dh;
    int strong_smoothing;
};

static int grow(void **p, size_t *cap, size_t need, size_t elem)
{
    if (need <= *cap) return 1;
    {
        size_t ncap = *cap ? *cap * 2 : 256;
        void *np;
        while (ncap < need) ncap *= 2;
        np = realloc(*p, ncap * elem);
        if (!np) return 0;
        *p = np;
        *cap = ncap;
    }
    return 1;
}

void qwhevc_recon_set_flags(QwHevcRecon *r, int strong_smoothing)
{
    if (r) r->strong_smoothing = strong_smoothing;
}

void qwhevc_recon_set_chroma_qp(QwHevcRecon *r, int cb_off, int cr_off)
{
    if (r) {
        r->cup_off_cb = cb_off;
        r->cup_off_cr = cr_off;
    }
}

void qwhevc_recon_set_db_chroma_qp(QwHevcRecon *r, int cb_off, int cr_off)
{
    if (r) {
        r->db_cup_off_cb = cb_off;
        r->db_cup_off_cr = cr_off;
    }
}

QwHevcRecon *qwhevc_recon_create(int width, int height)
{
    QwHevcRecon *r = (QwHevcRecon *)calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->w = width;
    r->h = height;
    r->y = (uint8_t *)calloc((size_t)width * height, 1);
    r->dw = (width + 3) / 4;
    r->dh = (height + 3) / 4;
    r->dec = (uint8_t *)calloc((size_t)r->dw * r->dh, 1);
    r->cw = (width + 1) / 2;
    r->ch = (height + 1) / 2;
    r->cb = (uint8_t *)calloc((size_t)r->cw * r->ch, 1);
    r->cr = (uint8_t *)calloc((size_t)r->cw * r->ch, 1);
    r->cdec = (uint8_t *)calloc((size_t)((r->cw + 3) / 4) * ((r->ch + 3) / 4), 1);
    if (!r->y || !r->dec || !r->cb || !r->cr || !r->cdec) {
        free(r->y);
        free(r->dec);
        free(r);
        return NULL;
    }
    return r;
}

void qwhevc_recon_destroy(QwHevcRecon *r)
{
    if (!r) return;
    free(r->cus);
    free(r->tus);
    free(r->co);
    free(r->cb);
    free(r->cr);
    free(r->cdec);
    free(r->y);
    free(r->dec);
    free(r);
}

void qwhevc_recon_cu(QwHevcRecon *r, int x, int y, int log2_size, int part_mode,
                     const int *luma_modes, int num_pb, int chroma_mode)
{
    QwReconCu *cu;
    if (!grow((void **)&r->cus, &r->cap_cu, r->ncu + 1, sizeof(*r->cus))) return;
    cu = &r->cus[r->ncu];
    memset(cu, 0, sizeof(*cu));
    cu->x = (int16_t)x;
    cu->y = (int16_t)y;
    cu->log2 = (uint8_t)log2_size;
    cu->part = (uint8_t)part_mode;
    cu->npb = (uint8_t)num_pb;
    cu->cmode = (uint8_t)chroma_mode;
    cu->tu_off = (uint32_t)r->ntu;
    if (luma_modes)
        {
        int k;
        int cnt = num_pb <= 4 ? num_pb : 4;
        for (k = 0; k < cnt; ++k) cu->modes[k] = (uint8_t)luma_modes[k];
    }
    r->cur_cu = (int)r->ncu;
    r->ncu++;
}

void qwhevc_recon_tu_int(QwHevcRecon *r, int x0, int y0, int log2_size, int c_idx, int qp,
                         const int16_t *values, const int *positions, int n);

void qwhevc_recon_tu(QwHevcRecon *r, int x0, int y0, int log2_size, int c_idx, int qp,
                     const int16_t *values, const uint16_t *positions, int n)
{
    QwReconTu *tu;
    int i;
    if (r->cur_cu < 0) return;
    if (!grow((void **)&r->tus, &r->cap_tu, r->ntu + 1, sizeof(*r->tus))) return;
    if (!grow((void **)&r->co, &r->cap_co, r->nco + (size_t)n, sizeof(*r->co))) return;
    tu = &r->tus[r->ntu];
    tu->x = (int16_t)x0;
    tu->y = (int16_t)y0;
    tu->log2 = (uint8_t)log2_size;
    tu->cidx = (uint8_t)c_idx;
    tu->qp = (uint8_t)(qp < 0 ? 0 : (qp > 51 ? 51 : qp));
    tu->coeff_off = (uint32_t)r->nco;
    tu->n = (uint16_t)n;
    for (i = 0; i < n; ++i) {
        r->co[r->nco].pos = positions[i];
        r->co[r->nco].val = values[positions[i]];
        r->nco++;
    }
    r->tus[r->ntu] = *tu;
    r->ntu++;
    r->cus[r->cur_cu].ntu++;
}

/* ---------------- inverse transform ---------------- */

static const int8_t qw_dst4[4][4] = {
    { 29, 55, 74, 84 },
    { 74, 74, 0, -74 },
    { 84, -29, -74, 55 },
    { 55, -84, 74, -29 }
};

static void idct_1d(const int32_t *src, int32_t *dst, int n, int use_dst)
{
    int k, i;
    int32_t out[32];
    for (k = 0; k < n; ++k) {
        int32_t sum = 0;
        for (i = 0; i < n; ++i) {
            int coef = use_dst ? (int)qw_dst4[i][k] : (int)qw_idct32[i * (32 / n)][k];
            sum += coef * src[i];
        }
        out[k] = sum;
    }
    for (k = 0; k < n; ++k) dst[k] = out[k];
}

static void idct_block(const int32_t *coeff, int log2_size, int use_dst, int16_t *res)
{
    int n = 1 << log2_size;
    int32_t tmp[32 * 32];
    int32_t buf[32];
    int x, y, k;
    for (x = 0; x < n; ++x) {
        for (k = 0; k < n; ++k) buf[k] = coeff[k * n + x];
        idct_1d(buf, buf, n, use_dst);
        for (k = 0; k < n; ++k) tmp[k * n + x] = (buf[k] + 64) >> 7;
    }
    for (y = 0; y < n; ++y) {
        for (k = 0; k < n; ++k) buf[k] = tmp[y * n + k];
        idct_1d(buf, buf, n, use_dst);
        for (k = 0; k < n; ++k) {
            int32_t v = (buf[k] + 2048) >> 12;
            if (v < -32768) v = -32768;
            if (v > 32767) v = 32767;
            res[y * n + k] = (int16_t)v;
        }
    }
}

static int qw_dq_dbg;

static void dequant(const QwReconCoeff *c, int n, int qp, int log2_size, int32_t *coeff)
{
    static const int32_t scale[6] = { 40, 45, 51, 57, 64, 72 };
    int i;
    int per = qp / 6;
    int rem = qp % 6;
    int transform_shift = 15 - 8 - log2_size;
    int right_shift = 6 - (transform_shift + per);
    for (i = 0; i < n; ++i) {
        int64_t v = (int64_t)c[i].val * scale[rem];
        if (right_shift > 0) {
            int64_t off = (int64_t)1 << (right_shift - 1);
            v = (v + off) >> right_shift;
        } else if (right_shift < 0) {
            v <<= -right_shift;
        }
        if (qw_dq_dbg && i < 4)
            fprintf(stderr, "DQDBG i=%d lev=%d vpre=%lld rs=%d\n", i, c[i].val,
                    (long long)v, right_shift);
        if (v < -32768) v = -32768;
        if (v > 32767) v = 32767;
        coeff[c[i].pos] = (int32_t)v;
    }
}

static void tu_residual(const QwReconTu *tu, const QwReconCoeff *co, int log2_size,
                        int16_t *out)
{
    int32_t coeff[32 * 32];
    int n = 1 << log2_size;
    memset(coeff, 0, sizeof(int32_t) * (size_t)n * (size_t)n);
    qw_dq_dbg = (tu->x == 160 && tu->y == 28);
    dequant(co, tu->n, tu->qp, log2_size, coeff);
    qw_dq_dbg = 0;
    if (getenv("QW_TU0DBG") && tu->x == 0 && tu->y == 0) {
        int q;
        int mx = 0;
        for (q = 0; q < 16; ++q) { int av = coeff[q] < 0 ? -coeff[q] : coeff[q]; if (av > mx) mx = av; }
        fprintf(stderr, "DBG dqmax=%d dq0=%d dq1=%d\n", mx, coeff[0], coeff[1]);
    }
    idct_block(coeff, log2_size, (tu->cidx == 0 && log2_size == 2), out);
    if (getenv("QW_TU0DBG") && tu->x == 0 && tu->y == 0) {
        int q;
        fprintf(stderr, "DBG tu0 n=%d qp=%d pos0=%d val0=%d res0=%d\n", tu->n, tu->qp,
                tu->n ? co[0].pos : -1, tu->n ? co[0].val : 0, out[0]);
        for (q = 0; q < 16; ++q) fprintf(stderr, "DBG res[%d]=%d\n", q, out[q]);
        for (q = 0; q < tu->n && q < 4; ++q)
            fprintf(stderr, "DBG tu0 co[%d]=%d@%d\n", q, co[q].val, co[q].pos);
    }
}

/* ---------------- intra prediction (luma) ---------------- */

static const int qw_angle[33] = {
    32, 26, 21, 17, 13, 9, 5, 2, 0, -2, -5, -9, -13, -17, -21, -26, -32,
    -26, -21, -17, -13, -9, -5, -2, 0, 2, 5, 9, 13, 17, 21, 26, 32
};

static const int qw_inv_angle[15] = {
    -4096, -1638, -910, -630, -482, -390, -315, -256,
    -315, -390, -482, -630, -910, -1638, -4096
};

static int qw_clip_pixel(int v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

static void qw_mark_cell(uint8_t *grid, int gw, int gh, int x, int y, int size)
{
    int yy, xx;
    for (yy = y; yy < y + size; yy += 4)
        for (xx = x; xx < x + size; xx += 4) {
            int cx = xx >> 2, cy = yy >> 2;
            if (cx < gw && cy < gh) grid[cy * gw + cx] = 1;
        }
}

static int qw_cell_decoded(const uint8_t *grid, int gw, int gh, int x, int y)
{
    if (x < 0 || y < 0) return 0;
    if ((x >> 2) >= gw || (y >> 2) >= gh) return 0;
    return grid[(y >> 2) * gw + (x >> 2)] != 0;
}

static void predict_luma(uint8_t *pic, int stride, int w, int h, int x, int y, int n,
                         int mode, const uint8_t *grid, int gw, int gh, int strong, int is_luma)
{
    (void)is_luma;
    int border_mem[257]; /* index 0 = top-left, >=1 top row, <=-1 left column */
    int avail_mem[257];
    int *border = border_mem + 128;
    int *avail = avail_mem + 128;
    int i, yy, xx;
    int avail_a = y > 0 && qw_cell_decoded(grid, gw, gh, x, y - 1);
    int avail_l = x > 0 && qw_cell_decoded(grid, gw, gh, x - 1, y);
    (void)0;
    int first_value = -1;
    int n_avail = 0;
    int log2n = (n == 4) ? 2 : (n == 8 ? 3 : (n == 16 ? 4 : 5));
    int bd = 8;

    for (i = -2 * n; i <= 2 * n; ++i) {
        border[i] = 0;
        avail[i] = 0;
    }
    /* left column */
    if (avail_l) {
        /* fill bottom-to-top so that firstValue is the bottom-most left sample */
        for (i = 2 * n; i >= 1; --i) {
            if (y + i - 1 >= h) continue;
            if (!qw_cell_decoded(grid, gw, gh, x - 1, y + i - 1)) continue;
            border[-i] = pic[(y + i - 1) * stride + x - 1];
            avail[-i] = 1;
            n_avail++;
            if (first_value < 0) first_value = border[-i];
        }
    }
    /* top-left */
    if (avail_a && avail_l) {
        border[0] = pic[(y - 1) * stride + x - 1];
        avail[0] = 1;
        n_avail++;
        if (first_value < 0) first_value = border[0];
    }
    /* top row */
    if (avail_a) {
        for (i = 1; i <= 2 * n; ++i) {
            if (x + i - 1 >= w) continue;
            if (!qw_cell_decoded(grid, gw, gh, x + i - 1, y - 1)) continue;
            border[i] = pic[(y - 1) * stride + x + i - 1];
            avail[i] = 1;
            n_avail++;
            if (first_value < 0) first_value = border[i];
        }
    }
    if (n_avail == 0) {
        for (i = -2 * n; i <= 2 * n; ++i) border[i] = 1 << (bd - 1);
    } else {
        if (!avail[-2 * n]) border[-2 * n] = first_value;
        for (i = -2 * n + 1; i <= 2 * n; ++i)
            if (!avail[i]) border[i] = border[i - 1];
    }

    if (getenv("QW_CB") && is_luma == 0 && x == 28 && y == 0) {
        int q;
        fprintf(stderr, "CB bord:");
        for (q = -4; q <= 4; ++q) fprintf(stderr, " %d", border[q]);
        fprintf(stderr, " av:");
        for (q = -4; q <= 4; ++q) fprintf(stderr, "%d", avail[q]);
        fprintf(stderr, "\n");
    }

    /* reference sample smoothing */
    if (mode != 1 && n != 4) {
        int min_dist = (mode > 26 ? mode - 26 : 26 - mode);
        int d2 = (mode > 10 ? mode - 10 : 10 - mode);
        int filter = 0;
        if (d2 < min_dist) min_dist = d2;
        if (n == 8) filter = min_dist > 7;
        else if (n == 16) filter = min_dist > 1;
        else if (n == 32) filter = min_dist > 0;
        if (filter && is_luma) {
            int pf_mem[257];
            int *pf = pf_mem + 128;
            int bi = 0;
            if (strong && n == 32) {
                int dd1 = border[0] + border[64] - 2 * border[32];
                int dd2 = border[0] + border[-64] - 2 * border[-32];
                if (dd1 < 0) dd1 = -dd1;
                if (dd2 < 0) dd2 = -dd2;
                if (dd1 < (1 << (bd - 5)) && dd2 < (1 << (bd - 5))) bi = 1;
            }
            if (bi) {
                pf[-64] = border[-64];
                pf[64] = border[64];
                pf[0] = border[0];
                for (i = 1; i <= 63; ++i) {
                    pf[-i] = border[0] + ((i * (border[-64] - border[0]) + 32) >> 6);
                    pf[i] = border[0] + ((i * (border[64] - border[0]) + 32) >> 6);
                }
            } else {
                pf[-2 * n] = border[-2 * n];
                pf[2 * n] = border[2 * n];
                for (i = -(2 * n - 1); i <= 2 * n - 1; ++i)
                    pf[i] = (border[i + 1] + 2 * border[i] + border[i - 1] + 2) >> 2;
            }
            for (i = -2 * n; i <= 2 * n; ++i) border[i] = pf[i];
        }
    }

    if (mode == 0) { /* planar */
        for (yy = 0; yy < n; ++yy)
            for (xx = 0; xx < n; ++xx) {
                int v = (n - 1 - xx) * border[-1 - yy] + (xx + 1) * border[n + 1] +
                        (n - 1 - yy) * border[xx + 1] + (yy + 1) * border[-1 - n];
                v = (v + n) >> (log2n + 1);
                pic[(y + yy) * stride + x + xx] = (uint8_t)qw_clip_pixel(v);
            }
    } else if (mode == 1) { /* DC */
        int sum = 0;
        int v;
        for (i = 0; i < n; ++i) sum += border[i + 1] + border[-1 - i];
        sum += n;
        v = sum >> (log2n + 1);
        if (is_luma && n < 32) {
            border[0] = border[0];
            pic[y * stride + x] = (uint8_t)qw_clip_pixel((border[-1] + 2 * v + border[1] + 2) >> 2);
            for (xx = 1; xx < n; ++xx)
                pic[y * stride + x + xx] = (uint8_t)qw_clip_pixel((border[xx + 1] + 3 * v + 2) >> 2);
            for (yy = 1; yy < n; ++yy)
                pic[(y + yy) * stride + x] = (uint8_t)qw_clip_pixel((border[-yy - 1] + 3 * v + 2) >> 2);
            for (yy = 1; yy < n; ++yy)
                for (xx = 1; xx < n; ++xx) pic[(y + yy) * stride + x + xx] = (uint8_t)v;
        } else {
            for (yy = 0; yy < n; ++yy)
                for (xx = 0; xx < n; ++xx) pic[(y + yy) * stride + x + xx] = (uint8_t)v;
        }
    } else { /* angular */
        int angle = qw_angle[mode - 2];
        int ref_mem[257];
        int *ref = ref_mem + 128;
        int inv;
        if (mode >= 18) {
            for (i = 0; i <= n; ++i) ref[i] = border[i];
            if (angle < 0) {
                inv = qw_inv_angle[mode - 11];
                if (((n * angle) >> 5) < -1)
                    for (i = (n * angle) >> 5; i <= -1; ++i)
                        ref[i] = border[-((i * inv + 128) >> 8)];
            } else {
                for (i = n + 1; i <= 2 * n; ++i) ref[i] = border[i];
            }
            for (yy = 0; yy < n; ++yy)
                for (xx = 0; xx < n; ++xx) {
                    int i_idx = ((yy + 1) * angle) >> 5;
                    int i_fact = ((yy + 1) * angle) & 31;
                    int v;
                    if (i_fact)
                        v = ((32 - i_fact) * ref[xx + i_idx + 1] + i_fact * ref[xx + i_idx + 2] + 16) >> 5;
                    else
                        v = ref[xx + i_idx + 1];
                    pic[(y + yy) * stride + x + xx] = (uint8_t)qw_clip_pixel(v);
                }
            if (is_luma && mode == 26 && n < 32) {
                for (yy = 0; yy < n; ++yy) {
                    int v = border[1] + ((border[-1 - yy] - border[0]) >> 1);
                    pic[(y + yy) * stride + x] = (uint8_t)qw_clip_pixel(v);
                }
            }
        } else {
            for (i = 0; i <= n; ++i) ref[i] = border[-i];
            if (angle < 0) {
                inv = qw_inv_angle[mode - 11];
                if (((n * angle) >> 5) < -1)
                    for (i = (n * angle) >> 5; i <= -1; ++i)
                        ref[i] = border[((i * inv + 128) >> 8)];
            } else {
                for (i = n + 1; i <= 2 * n; ++i) ref[i] = border[-i];
            }
            for (yy = 0; yy < n; ++yy)
                for (xx = 0; xx < n; ++xx) {
                    int i_idx = ((xx + 1) * angle) >> 5;
                    int i_fact = ((xx + 1) * angle) & 31;
                    int v;
                    if (i_fact)
                        v = ((32 - i_fact) * ref[yy + i_idx + 1] + i_fact * ref[yy + i_idx + 2] + 16) >> 5;
                    else
                        v = ref[yy + i_idx + 1];
                    pic[(y + yy) * stride + x + xx] = (uint8_t)qw_clip_pixel(v);
                }
            if (is_luma && mode == 10 && n < 32) {
                for (xx = 0; xx < n; ++xx) {
                    int v = border[-1] + ((border[1 + xx] - border[0]) >> 1);
                    pic[y * stride + x + xx] = (uint8_t)qw_clip_pixel(v);
                }
            }
        }
    }
    if (getenv("QW_PDBG") && ((y == 0 && (x == 64 || x == 128 || x == 152 || x == 596 || (x >= 8 && x <= 32))) || (y == 64 && x == 0) || (y == 128 && (x == 0 || x == 16 || x == 24 || x == 28 || x == 32)) || (x == 192 && (y == 0 || y == 4)) || (x == 160 && y == 28) || (x == 288 && y == 128))) {
        fprintf(stderr, "PDBG x=%d y=%d n=%d mode=%d row0=", x, y, n, mode);
        for (i = 0; i < n; ++i) fprintf(stderr, "%s%d", i ? "," : "", pic[y * stride + x + i]);
        fprintf(stderr, "\n");
    }
}



/* ---------------- reconstruction ---------------- */


/* --------------------------------------------------------------------- *
 * HEVC deblocking filter (intra-only content, 8-bit, 4:2:0).
 * Only 8x8-grid edges are filtered, as in the HEVC spec (8.7.2.4).
 * --------------------------------------------------------------------- */

static const uint8_t qw_db_beta[52] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 7, 8,
    9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20, 22, 24, 26, 28, 30, 32, 34, 36,
    38, 40, 42, 44, 46, 48, 50, 52, 54, 56, 58, 60, 62, 64
};

static const uint8_t qw_db_tc[54] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
    1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4,
    5, 5, 6, 6, 7, 8, 9, 10, 11, 13, 14, 16, 18, 20, 22, 24
};

static long qw_db_stats_edges, qw_db_stats_strong, qw_db_stats_dep,
    qw_db_stats_deq;

static int qw_db_clip3(int lo, int hi, int v)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Chroma QP mapping table 8-22 for 4:2:0. */
static int qw_db_chroma_qp(int qp)
{
    static const int tab[22] = { 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
                                 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50 };
    if (qp < 30) return qp;
    if (qp < 52) return tab[qp - 30];
    return qp - 6;
}

static void qw_db_luma_edge(uint8_t *plane, int stride, int x, int y,
                            int vertical, int qp_p, int qp_q)
{
    int qP_L = (qp_p + qp_q + 1) >> 1;
    int beta = qw_db_beta[qw_db_clip3(0, 51, qP_L)];
    int tc = qw_db_tc[qw_db_clip3(0, 53, qP_L + 2)];
    int k, i;
    int p[4][4], q[4][4];
    int dp0, dp3, dq0, dq3, dp, dq, d;
    int dE, dEp, dEq;
    uint8_t *ptr = plane + (size_t)y * stride + x;
    if (beta == 0) return;
    for (k = 0; k < 4; ++k) {
        for (i = 0; i < 4; ++i) {
            if (vertical) {
                q[k][i] = ptr[i + (ptrdiff_t)k * stride];
                p[k][i] = ptr[-i - 1 + (ptrdiff_t)k * stride];
            } else {
                q[k][i] = ptr[k + (ptrdiff_t)i * stride];
                p[k][i] = ptr[k - (ptrdiff_t)(i + 1) * stride];
            }
        }
    }
    dp0 = abs(p[0][2] - 2 * p[0][1] + p[0][0]);
    dp3 = abs(p[3][2] - 2 * p[3][1] + p[3][0]);
    dq0 = abs(q[0][2] - 2 * q[0][1] + q[0][0]);
    dq3 = abs(q[3][2] - 2 * q[3][1] + q[3][0]);
    dp = dp0 + dp3;
    dq = dq0 + dq3;
    d = dp0 + dq0 + dp3 + dq3;
    if (d >= beta) return;
    {
        int dSam0 = (2 * (dp0 + dq0) < (beta >> 2) &&
                     abs(p[0][3] - p[0][0]) + abs(q[0][0] - q[0][3]) <
                         (beta >> 3) &&
                     abs(p[0][0] - q[0][0]) < ((5 * tc + 1) >> 1));
        int dSam3 = (2 * (dp3 + dq3) < (beta >> 2) &&
                     abs(p[3][3] - p[3][0]) + abs(q[3][0] - q[3][3]) <
                         (beta >> 3) &&
                     abs(p[3][0] - q[3][0]) < ((5 * tc + 1) >> 1));
        dE = (dSam0 && dSam3) ? 2 : 1;
    }
    dEp = (dp < ((beta + (beta >> 1)) >> 3)) ? 1 : 0;
    dEq = (dq < ((beta + (beta >> 1)) >> 3)) ? 1 : 0;
    if (getenv("QW_DBDEC") && dE != 0)
        fprintf(stderr, "REFDBDEC %d %d %d beta=%d tc=%d dE=%d dEp=%d dEq=%d\n",
                x, y, vertical ? 1 : 0, beta, tc, dE, dEp, dEq);
    for (k = 0; k < 4; ++k) {
        int p0, p1, p2, p3, q0, q1, q2, q3;
        if (vertical) {
            p0 = p[k][0]; p1 = p[k][1]; p2 = p[k][2]; p3 = p[k][3];
            q0 = q[k][0]; q1 = q[k][1]; q2 = q[k][2]; q3 = q[k][3];
        } else {
            p0 = p[k][0]; p1 = p[k][1]; p2 = p[k][2]; p3 = p[k][3];
            q0 = q[k][0]; q1 = q[k][1]; q2 = q[k][2]; q3 = q[k][3];
        }
        if (dE == 2) {
            int np0 = qw_db_clip3(p0 - 2 * tc, p0 + 2 * tc,
                                  (p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3);
            int np1 = qw_db_clip3(p1 - 2 * tc, p1 + 2 * tc,
                                  (p2 + p1 + p0 + q0 + 2) >> 2);
            int np2 = qw_db_clip3(p2 - 2 * tc, p2 + 2 * tc,
                                  (2 * p3 + 3 * p2 + p1 + p0 + q0 + 4) >> 3);
            int nq0 = qw_db_clip3(q0 - 2 * tc, q0 + 2 * tc,
                                  (p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3);
            int nq1 = qw_db_clip3(q1 - 2 * tc, q1 + 2 * tc,
                                  (p0 + q0 + q1 + q2 + 2) >> 2);
            int nq2 = qw_db_clip3(q2 - 2 * tc, q2 + 2 * tc,
                                  (p0 + q0 + q1 + 3 * q2 + 2 * q3 + 4) >> 3);
            qw_db_stats_edges++;
    if (dE == 2) qw_db_stats_strong++;
    if (dEp) qw_db_stats_dep++;
    if (dEq) qw_db_stats_deq++;
    if (vertical) {
                ptr[-1 + (ptrdiff_t)k * stride] = (uint8_t)np0;
                ptr[-2 + (ptrdiff_t)k * stride] = (uint8_t)np1;
                ptr[-3 + (ptrdiff_t)k * stride] = (uint8_t)np2;
                ptr[0 + (ptrdiff_t)k * stride] = (uint8_t)nq0;
                ptr[1 + (ptrdiff_t)k * stride] = (uint8_t)nq1;
                ptr[2 + (ptrdiff_t)k * stride] = (uint8_t)nq2;
            } else {
                ptr[k - 1 * stride] = (uint8_t)np0;
                ptr[k - 2 * stride] = (uint8_t)np1;
                ptr[k - 3 * stride] = (uint8_t)np2;
                ptr[k + 0 * stride] = (uint8_t)nq0;
                ptr[k + 1 * stride] = (uint8_t)nq1;
                ptr[k + 2 * stride] = (uint8_t)nq2;
            }
        } else {
            int delta = (9 * (q0 - p0) - 3 * (q1 - p1) + 8) >> 4;
            if (abs(delta) < tc * 10) {
                delta = qw_db_clip3(-tc, tc, delta);
                if (vertical) {
                    ptr[-1 + (ptrdiff_t)k * stride] = (uint8_t)(p0 + delta);
                    ptr[0 + (ptrdiff_t)k * stride] = (uint8_t)(q0 - delta);
                } else {
                    ptr[k - 1 * stride] = (uint8_t)(p0 + delta);
                    ptr[k + 0 * stride] = (uint8_t)(q0 - delta);
                }
                if (dEp) {
                    int dp2 = qw_db_clip3(-(tc >> 1), tc >> 1,
                                          (((p2 + p0 + 1) >> 1) - p1 + delta) >> 1);
                    if (vertical)
                        ptr[-2 + (ptrdiff_t)k * stride] = (uint8_t)(p1 + dp2);
                    else
                        ptr[k - 2 * stride] = (uint8_t)(p1 + dp2);
                }
                if (dEq) {
                    int dq2 = qw_db_clip3(-(tc >> 1), tc >> 1,
                                          (((q2 + q0 + 1) >> 1) - q1 - delta) >> 1);
                    if (vertical)
                        ptr[1 + (ptrdiff_t)k * stride] = (uint8_t)(q1 + dq2);
                    else
                        ptr[k + 1 * stride] = (uint8_t)(q1 + dq2);
                }
            }
        }
    }
}

static void qw_db_chroma_edge(uint8_t *plane, int stride, int x, int y,
                              int vertical, int qp_p, int qp_q, int qp_off)
{
    int qP_i = qw_db_clip3(0, 51, ((qp_p + qp_q + 1) >> 1) + qp_off);
    int qp_c = qw_db_chroma_qp(qP_i);
    int tc = qw_db_tc[qw_db_clip3(0, 53, qp_c + 2)];
    if (getenv("QW_CDEC") && tc > 0)
        fprintf(stderr, "REFCDEC %d %d %d %c qp=%d tc=%d\n", x, y,
                vertical ? 1 : 0, qp_off == 0 ? '?' : '?', qp_c + 2, tc);
    int k;
    uint8_t *ptr = plane + (size_t)y * stride + x;
    if (tc == 0) return;
    for (k = 0; k < 4; ++k) {
        int p0, p1, q0, q1, delta;
        if (vertical) {
            q0 = ptr[0 + (ptrdiff_t)k * stride];
            q1 = ptr[1 + (ptrdiff_t)k * stride];
            p0 = ptr[-1 + (ptrdiff_t)k * stride];
            p1 = ptr[-2 + (ptrdiff_t)k * stride];
        } else {
            q0 = ptr[k + 0 * stride];
            q1 = ptr[k + 1 * stride];
            p0 = ptr[k - 1 * stride];
            p1 = ptr[k - 2 * stride];
        }
        delta = qw_db_clip3(-tc, tc, ((((q0 - p0) * 4) + p1 - q1 + 4) >> 3));
        if (vertical) {
            ptr[-1 + (ptrdiff_t)k * stride] = (uint8_t)(p0 + delta);
            ptr[0 + (ptrdiff_t)k * stride] = (uint8_t)(q0 - delta);
        } else {
            ptr[k - 1 * stride] = (uint8_t)(p0 + delta);
            ptr[k + 0 * stride] = (uint8_t)(q0 - delta);
        }
    }
}

static void qw_db_apply(QwHevcRecon *r)
{
    int gw = (r->w + 7) >> 3;   /* 8x8 grid */
    int gh = (r->h + 7) >> 3;
    uint8_t *qp8;
    uint8_t *ev; /* edge at left of cell */
    uint8_t *eh; /* edge at top of cell */
    size_t i;
    int gx, gy;
    if (r->w <= 0 || r->h <= 0) return;
    qp8 = (uint8_t *)calloc((size_t)gw * (size_t)gh, 1);
    ev = (uint8_t *)calloc((size_t)gw * (size_t)gh, 1);
    eh = (uint8_t *)calloc((size_t)gw * (size_t)gh, 1);
    if (!qp8 || !ev || !eh) {
    free(qp8); free(ev); free(eh);
        return;
    }
    for (i = 0; i < r->ntu; ++i) {
        QwReconTu *tu = &r->tus[i];
        int size, x0, y0, x1, y1, cx, cy;
        if (tu->cidx != 0) continue;
        size = 1 << tu->log2;
        x0 = tu->x; y0 = tu->y;
        x1 = x0 + size; y1 = y0 + size;
        for (cy = y0 >> 3; cy <= (y1 - 1) >> 3; ++cy) {
            for (cx = x0 >> 3; cx <= (x1 - 1) >> 3; ++cx) {
                if (cx < gw && cy < gh) qp8[cy * gw + cx] = tu->qp;
            }
        }
        {
            /* Mark any TU boundary that lies on the 8x8 grid (HEVC filters
             * only 8-aligned edges, regardless of the transform size). */
            int xg = x0 >> 3, yg0 = y0 >> 3, yg1 = (y1 - 1) >> 3;
            int yg = y0 >> 3, xg1 = (x1 - 1) >> 3;
            if (x0 > 0 && (x0 & 7) == 0)
                for (cy = yg0; cy <= yg1; ++cy)
                    if (xg < gw && cy < gh) ev[cy * gw + xg] = 1;
            if (y0 > 0 && (y0 & 7) == 0)
                for (cx = xg; cx <= xg1; ++cx)
                    if (cx < gw && yg < gh) eh[yg * gw + cx] = 1;
        }
    }
    if (getenv("QWDUMPQP")) {
        FILE *f = fopen("ours_qp.bin", "wb");
        int hdr[2];
        hdr[0] = gw;
        hdr[1] = gh;
        if (f) {
            fwrite(hdr, sizeof(int), 2, f);
            for (gy = 0; gy < gh; ++gy)
                for (gx = 0; gx < gw; ++gx) fputc(qp8[gy * gw + gx], f);
            fclose(f);
        }
    }
    if (getenv("QWDUMPBS")) {
        int which;
        for (which = 0; which < 2; ++which) {
            const uint8_t *map = which ? eh : ev;
            FILE *f = fopen(which ? "ours_h.bin" : "ours_v.bin", "wb");
            int hdr[2];
            if (!f) continue;
            hdr[0] = gw;
            hdr[1] = gh;
            fwrite(hdr, sizeof(int), 2, f);
            for (gy = 0; gy < gh; ++gy)
                for (gx = 0; gx < gw; ++gx)
                    fputc(map[gy * gw + gx] ? 2 : 0, f);
            fclose(f);
        }
    }
    /* luma vertical edges, then horizontal edges.  Each filter call
     * processes a 4-line segment, so an 8x8 cell needs two calls. */
    for (gy = 0; gy < gh; ++gy) {
        for (gx = 1; gx < gw; ++gx) {
            int sub;
            if (!ev[gy * gw + gx]) continue;
            if (gx * 8 >= r->w) continue;
            for (sub = 0; sub < 8; sub += 4) {
                int yy = gy * 8 + sub;
                if (yy >= r->h) break;
                qw_db_luma_edge(r->y, r->w, gx * 8, yy, 1,
                                qp8[gy * gw + gx - 1], qp8[gy * gw + gx]);
            }
        }
    }
    if (!getenv("QW_NOH"))
    for (gy = 1; gy < gh; ++gy) {
        for (gx = 0; gx < gw; ++gx) {
            int sub;
            if (!eh[gy * gw + gx]) continue;
            if (gy * 8 >= r->h) continue;
            for (sub = 0; sub < 8; sub += 4) {
                int xx = gx * 8 + sub;
                if (xx >= r->w) break;
                qw_db_luma_edge(r->y, r->w, xx, gy * 8, 0,
                                qp8[(gy - 1) * gw + gx], qp8[gy * gw + gx]);
            }
        }
    }
    /* Chroma deblocking grid (4:2:0), matching libde265's loop strides:
     * vertical edges every 16 luma in x / 8 luma in y; horizontal edges
     * every 8 luma in x / 16 luma in y. Segments are 4 chroma lines. */
    {
        int cgw = (r->cw + 3) >> 2;
        int cgh = (r->ch + 3) >> 2;
        for (gy = 0; gy < cgh; ++gy) {
            for (gx = 2; gx < cgw; gx += 2) {
                int lx = gx * 8, ly = gy * 8;
                if ((lx >> 3) >= gw || (ly >> 3) >= gh) continue;
                if (!ev[(ly >> 3) * gw + (lx >> 3)]) continue;
                {
                    int qpp = qp8[(ly >> 3) * gw + (lx >> 3) - 1];
                    int qpq = qp8[(ly >> 3) * gw + (lx >> 3)];
                    qw_db_chroma_edge(r->cb, r->cw, gx * 4, gy * 4, 1, qpp, qpq,
                                      r->db_cup_off_cb);
                    qw_db_chroma_edge(r->cr, r->cw, gx * 4, gy * 4, 1, qpp, qpq,
                                      r->db_cup_off_cr);
                }
            }
        }
        for (gy = 2; gy < cgh; gy += 2) {
            for (gx = 0; gx < cgw; ++gx) {
                int lx = gx * 8, ly = gy * 8;
                if ((lx >> 3) >= gw || (ly >> 3) >= gh) continue;
                if (!eh[(ly >> 3) * gw + (lx >> 3)]) continue;
                {
                    int qpp = qp8[((ly >> 3) - 1) * gw + (lx >> 3)];
                    int qpq = qp8[(ly >> 3) * gw + (lx >> 3)];
                    qw_db_chroma_edge(r->cb, r->cw, gx * 4, gy * 4, 0, qpp, qpq,
                                      r->db_cup_off_cb);
                    qw_db_chroma_edge(r->cr, r->cw, gx * 4, gy * 4, 0, qpp, qpq,
                                      r->db_cup_off_cr);
                }
            }
        }
    }
    if (getenv("QW_DBSTATS"))
        fprintf(stderr, "DBSTATS edges=%ld strong=%ld dEp=%ld dEq=%ld\n",
                qw_db_stats_edges, qw_db_stats_strong, qw_db_stats_dep,
                qw_db_stats_deq);
    free(qp8); free(ev); free(eh);
}

int qwhevc_recon_finish(QwHevcRecon *r)
{
    size_t ci;
    {
        size_t t;
        int qmin = 99, qmax = -1, big = 0;
        for (t = 0; t < r->ntu; ++t) {
            int q = r->tus[t].qp;
            if (q < qmin) qmin = q;
            if (q > qmax) qmax = q;
            if (r->tus[t].n > 200) big++;
        }
        fprintf(stderr, "DBG qp %d..%d ntu=%zu bigtus=%d\n", qmin, qmax, r->ntu, big);
    }
    for (ci = 0; ci < r->ncu; ++ci) {
        QwReconCu *cu = &r->cus[ci];
        int size = 1 << cu->log2;
        int pbs = size / 2;
        size_t t;
        if (getenv("QW_CUID"))
            fprintf(stderr, "CUID %zu %d %d %d\n", ci, cu->x, cu->y, cu->part);
        for (t = 0; t < cu->ntu; ++t) {
            QwReconTu *tu = &r->tus[cu->tu_off + t];
            QwReconTu tucopy = *tu;
            int mode;
            int ts = 1 << tu->log2;
            int16_t res[32 * 32];
            int yy, xx;
            uint8_t *plane;
            int stride, pxx, pyy, scale;
            const uint8_t *grid;
            int gw, gh;
            if (tu->cidx == 0) {
                plane = r->y;
                stride = r->w;
                scale = 1;
                grid = r->dec;
                gw = r->dw;
                gh = r->dh;
            } else {
                int off = tu->cidx == 1 ? r->cup_off_cb : r->cup_off_cr;
                int qpi = tu->qp + off;
                int qpc;
                static const int tab8_22[13] = { 29, 30, 31, 32, 33, 33, 34, 34, 35, 35, 36, 36, 37 };
                if (qpi < -12) qpi = -12;
                if (qpi > 57) qpi = 57;
                if (qpi < 30) qpc = qpi;
                else if (qpi >= 43) qpc = qpi - 6;
                else qpc = tab8_22[qpi - 30];
                if (qpc < 0) qpc = 0;
                tucopy.qp = qpc;
                plane = tu->cidx == 1 ? r->cb : r->cr;
                stride = r->cw;
                scale = 2;
                grid = r->cdec;
                gw = (r->cw + 3) / 4;
                gh = (r->ch + 3) / 4;
                mode = cu->cmode;
            }
            if (tu->cidx == 0) {
                if (cu->part == 0) {
                    mode = cu->modes[0];
                } else {
                    int ix = (tu->x - cu->x) / (pbs ? pbs : 1);
                    int iy = (tu->y - cu->y) / (pbs ? pbs : 1);
                    int pb = ix + iy * 2;
                    if (pb < 0) pb = 0;
                    if (pb > 3) pb = 3;
                    mode = cu->modes[pb];
                }
            }
            pxx = tu->x / scale;
            pyy = tu->y / scale;
            predict_luma(plane, stride, stride, (tu->cidx == 0 ? r->h : r->ch),
                         pxx, pyy, ts, mode, grid, gw, gh, r->strong_smoothing,
                         tu->cidx == 0);
            if (getenv("QW_CDBG2") && tu->cidx != 0 && pxx == 28 && pyy == 0) {
                int q;
                fprintf(stderr, "CD2 x=%d y=%d mode=%d n=%d pred=", pxx, pyy, mode, tu->n);
                for (q = 0; q < 4; q++)
                    fprintf(stderr, "%s%d", q ? "," : "", plane[q % 4 >= 0 ? pyy * stride + pxx + q : 0]);
                fprintf(stderr, "\n");
            }
            if (getenv("QW_CDBG") && tu->cidx != 0 && pxx >= 80 && pxx <= 100 && pyy >= 30 && pyy <= 45)
                fprintf(stderr, "CDBG lumax=%d lumay=%d cidx=%d nT=%d mode=%d n=%d\n",
                        pxx * 2, pyy * 2, tu->cidx, ts, mode, tu->n);
            if (getenv("QW_CB2") && tu->cidx == 1 && pxx == 24 && pyy == 116) {
                int q;
                fprintf(stderr, "CB2 mode=%d cmode=%d part=%d m0=%d m1=%d m2=%d m3=%d pred:",
                        mode, cu->cmode, cu->part, cu->modes[0], cu->modes[1], cu->modes[2],
                        cu->modes[3]);
                for (q = 0; q < 8; q++) fprintf(stderr, " %d", plane[q < 4 ? pyy * stride + pxx + q
                                                                        : (pyy + 1) * stride + pxx + q - 4]);
                fprintf(stderr, "\n");
            }
            tu_residual(&tucopy, &r->co[tu->coeff_off], tu->log2, res);
            if (getenv("QW_CD3") && tu->cidx == 1 && pxx == 24 && pyy == 116)
                fprintf(stderr, "CD3 qp=%d n=%d ts=%d res=%d,%d,%d,%d,%d\n", tucopy.qp, tu->n, ts,
                        res[0], res[1], res[2], res[3], res[4]);
            if (getenv("QW_CDBG") && tu->cidx != 0 && pxx >= 80 && pxx <= 100 && pyy >= 30 && pyy <= 45)
                fprintf(stderr, "CDBG res0=%d mode=%d\n", res[0], mode);
            for (yy = 0; yy < ts; ++yy)
                for (xx = 0; xx < ts; ++xx) {
                    int qx = pxx + xx, qy = pyy + yy;
                    int v = plane[qy * stride + qx] + res[yy * ts + xx];
                    plane[qy * stride + qx] = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
                }
            qw_mark_cell((uint8_t *)grid, gw, gh, pxx, pyy, ts);
        }
    }
    qw_db_apply(r);
    if (getenv("QW_ENDDBG")) {
        int a, b;
        fprintf(stderr, "DBG end:");
        for (a = 0; a < 4; ++a)
            for (b = 0; b < 4; ++b) fprintf(stderr, " %d", r->y[a * r->w + b]);
        fprintf(stderr, "\n");
    }
    return 1;
}

const uint8_t *qwhevc_recon_plane(const QwHevcRecon *r, int component)
{
    return component == 0 ? r->y : component == 1 ? r->cb : component == 2 ? r->cr : NULL;
}

int qwhevc_recon_width(const QwHevcRecon *r, int component)
{
    return component == 0 ? r->w : (component == 1 || component == 2) ? r->cw : 0;
}

int qwhevc_recon_height(const QwHevcRecon *r, int component)
{
    return component == 0 ? r->h : (component == 1 || component == 2) ? r->ch : 0;
}

void qwhevc_recon_tu_int(QwHevcRecon *r, int x0, int y0, int log2_size, int c_idx, int qp,
                         const int16_t *values, const int *positions, int n)
{
    uint16_t tmp[1024];
    int i;
    if (n > 1024) n = 1024;
    for (i = 0; i < n; ++i) tmp[i] = (uint16_t)positions[i];
    qwhevc_recon_tu(r, x0, y0, log2_size, c_idx, qp, values, tmp, n);
}
