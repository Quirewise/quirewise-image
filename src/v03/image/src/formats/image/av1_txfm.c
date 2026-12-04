/* AV1 inverse transforms (first-party implementation from the AV1
 * specification, section 7.13).
 *
 * Implemented here: the generic 1D inverse DCT process (sizes 4..64), the
 * identity transforms, and the 2D inverse transform process with the
 * row/column shift and clamp rules.  ADST and FLIPADST follow in later
 * rounds; the lossless 4x4 WHT lives in av1_transform.c.
 */
#include "av1_internal.h"
#include "av1_txfm_tables.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef QWAV1_TRACE
#include <stdio.h>
#endif

#define QWAV1_TXFMR_MAX 4096

enum {
    QWAV1_1D_DCT,
    QWAV1_1D_ADST,
    QWAV1_1D_IDENTITY
};

static int av1_clip3(int low, int high, int value)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static int av1_round2(int64_t value, int bits)
{
    if (bits <= 0) return value;
    return (int)((value + ((int64_t)1 << (bits - 1))) >> bits);
}

static int av1_brev(int num_bits, int value)
{
    int result = 0;
    for (int i = 0; i < num_bits; ++i)
        result += ((value >> i) & 1) << (num_bits - 1 - i);
    return result;
}

static int av1_cos128(int angle)
{
    int a = angle & 255;
    if (a <= 64) return qwav1_cos128[a];
    if (a <= 128) return -qwav1_cos128[128 - a];
    if (a <= 192) return -qwav1_cos128[a - 128];
    return qwav1_cos128[256 - a];
}

static int av1_sin128(int angle)
{
    return av1_cos128(angle - 64);
}

static void av1_butterfly(int *t, int a, int b, int angle, int flip, int r)
{
    int low = -(1 << (r - 1));
    int high = (1 << (r - 1)) - 1;
    int x = t[a] * av1_cos128(angle) - t[b] * av1_sin128(angle);
    int y = t[a] * av1_sin128(angle) + t[b] * av1_cos128(angle);
    x = av1_clip3(low, high, av1_round2(x, 12));
    y = av1_clip3(low, high, av1_round2(y, 12));
    if (flip) {
        t[b] = x;
        t[a] = y;
    } else {
        t[a] = x;
        t[b] = y;
    }
}

static void av1_hadamard(int *t, int a, int b, int flip, int r)
{
    int low = -(1 << (r - 1));
    int high = (1 << (r - 1)) - 1;
    int x, y;
    if (flip) {
        int tmp = a;
        a = b;
        b = tmp;
    }
    x = t[a];
    y = t[b];
    t[a] = av1_clip3(low, high, x + y);
    t[b] = av1_clip3(low, high, x - y);
}

static void av1_inv_dct_permute(int *t, int n)
{
    int copy[64];
    int len = 1 << n;
    memcpy(copy, t, (size_t)len * sizeof(int));
    for (int i = 0; i < len; ++i) t[i] = copy[av1_brev(n, i)];
}

/* Inverse DCT process, spec 7.13.2.3. */
static void av1_inv_dct(int *t, int n, int r)
{
    av1_inv_dct_permute(t, n);
    if (n == 6) {
        for (int i = 0; i < 16; ++i)
            av1_butterfly(t, 32 + i, 63 - i, 63 - 4 * av1_brev(4, i), 0, r);
    }
    if (n >= 5) {
        for (int i = 0; i < 8; ++i)
            av1_butterfly(t, 16 + i, 31 - i,
                          6 + (av1_brev(3, 7 - i) << 3), 0, r);
    }
    if (n == 6) {
        for (int i = 0; i < 16; ++i)
            av1_hadamard(t, 32 + i * 2, 33 + i * 2, i & 1, r);
    }
    if (n >= 4) {
        for (int i = 0; i < 4; ++i)
            av1_butterfly(t, 8 + i, 15 - i,
                          12 + (av1_brev(2, 3 - i) << 4), 0, r);
    }
    if (n >= 5) {
        for (int i = 0; i < 8; ++i)
            av1_hadamard(t, 16 + 2 * i, 17 + 2 * i, i & 1, r);
    }
    if (n == 6) {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 2; ++j)
                av1_butterfly(t, 62 - i * 4 - j, 33 + i * 4 + j,
                              60 - 16 * av1_brev(2, i) + 64 * j, 1, r);
    }
    if (n >= 3) {
        for (int i = 0; i < 2; ++i)
            av1_butterfly(t, 4 + i, 7 - i, 56 - 32 * i, 0, r);
    }
    if (n >= 4) {
        for (int i = 0; i < 4; ++i)
            av1_hadamard(t, 8 + 2 * i, 9 + 2 * i, i & 1, r);
    }
    if (n >= 5) {
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j)
                av1_butterfly(t, 30 - 4 * i - j, 17 + 4 * i + j,
                              24 + (j << 6) + ((1 - i) << 5), 1, r);
    }
    if (n == 6) {
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 2; ++j)
                av1_hadamard(t, 32 + i * 4 + j, 35 + i * 4 - j, i & 1, r);
    }
    for (int i = 0; i < 2; ++i)
        av1_butterfly(t, 2 * i, 2 * i + 1, 32 + 16 * i, 1 - i, r);
    if (n >= 3) {
        for (int i = 0; i < 2; ++i)
            av1_hadamard(t, 4 + 2 * i, 5 + 2 * i, i, r);
    }
    if (n >= 4) {
        for (int i = 0; i < 2; ++i)
            av1_butterfly(t, 14 - i, 9 + i, 48 + 64 * i, 1, r);
    }
    if (n >= 5) {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 2; ++j)
                av1_hadamard(t, 16 + 4 * i + j, 19 + 4 * i - j, i & 1, r);
    }
    if (n == 6) {
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 4; ++j)
                av1_butterfly(t, 61 - i * 8 - j, 34 + i * 8 + j,
                              56 - i * 32 + (j >> 1) * 64, 1, r);
    }
    for (int i = 0; i < 2; ++i) av1_hadamard(t, i, 3 - i, 0, r);
    if (n >= 3) av1_butterfly(t, 6, 5, 32, 1, r);
    if (n >= 4) {
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j)
                av1_hadamard(t, 8 + 4 * i + j, 11 + 4 * i - j, i, r);
    }
    if (n >= 5) {
        for (int i = 0; i < 4; ++i)
            av1_butterfly(t, 29 - i, 18 + i, 48 + (i >> 1) * 64, 1, r);
    }
    if (n == 6) {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                av1_hadamard(t, 32 + 8 * i + j, 39 + 8 * i - j, i & 1, r);
    }
    if (n >= 3) {
        for (int i = 0; i < 4; ++i) av1_hadamard(t, i, 7 - i, 0, r);
    }
    if (n >= 4) {
        for (int i = 0; i < 2; ++i)
            av1_butterfly(t, 13 - i, 10 + i, 32, 1, r);
    }
    if (n >= 5) {
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 4; ++j)
                av1_hadamard(t, 16 + i * 8 + j, 23 + i * 8 - j, i, r);
    }
    if (n == 6) {
        for (int i = 0; i < 8; ++i)
            av1_butterfly(t, 59 - i, 36 + i, i < 4 ? 48 : 112, 1, r);
    }
    if (n >= 4) {
        for (int i = 0; i < 8; ++i) av1_hadamard(t, i, 15 - i, 0, r);
    }
    if (n >= 5) {
        for (int i = 0; i < 4; ++i)
            av1_butterfly(t, 27 - i, 20 + i, 32, 1, r);
    }
    if (n == 6) {
        for (int i = 0; i < 8; ++i) {
            av1_hadamard(t, 32 + i, 47 - i, 0, r);
            av1_hadamard(t, 48 + i, 63 - i, 1, r);
        }
    }
    if (n >= 5) {
        for (int i = 0; i < 16; ++i) av1_hadamard(t, i, 31 - i, 0, r);
    }
    if (n == 6) {
        for (int i = 0; i < 8; ++i)
            av1_butterfly(t, 55 - i, 40 + i, 32, 1, r);
    }
    if (n == 6) {
        for (int i = 0; i < 32; ++i) av1_hadamard(t, i, 63 - i, 0, r);
    }
}

static void av1_inv_adst_permute_in(int *t, int n)
{
    int copy[16];
    int len = 1 << n;
    memcpy(copy, t, (size_t)len * sizeof(int));
    for (int i = 0; i < len; ++i) {
        int idx = (i & 1) ? i - 1 : len - i - 1;
        t[i] = copy[idx];
    }
}

static void av1_inv_adst_permute_out(int *t, int n)
{
    int copy[16];
    int len = 1 << n;
    memcpy(copy, t, (size_t)len * sizeof(int));
    for (int i = 0; i < len; ++i) {
        int a = (i >> 3) & 1;
        int b = ((i >> 2) & 1) ^ a;
        int c = ((i >> 1) & 1) ^ ((i >> 2) & 1);
        int d = (i & 1) ^ ((i >> 1) & 1);
        int idx = ((d << 3) | (c << 2) | (b << 1) | a) >> (4 - n);
        t[i] = (i & 1) ? -copy[idx] : copy[idx];
    }
}

static void av1_inv_adst4(int *t, int r)
{
    const int s1 = 1321, s2 = 2482, s3 = 3344, s4 = 3803;
    int64_t s0 = (int64_t)s1 * t[0];
    int64_t s1v = (int64_t)s2 * t[0];
    int64_t s2v = (int64_t)s3 * t[1];
    int64_t s3v = (int64_t)s4 * t[2];
    int64_t s4v = (int64_t)s1 * t[2];
    int64_t s5 = (int64_t)s2 * t[3];
    int64_t s6 = (int64_t)s4 * t[3];
    int64_t a7 = (int64_t)t[0] - t[2];
    int64_t b7 = a7 + t[3];
    int64_t x0, x1, x2, x3;
    s0 += s3v;
    s1v -= s4v;
    s3v = s2v;
    s2v = (int64_t)s3 * b7;
    s0 += s5;
    s1v -= s6;
    x0 = s0 + s3v;
    x1 = s1v + s3v;
    x2 = s2v;
    x3 = s0 + s1v;
    x3 -= s3v;
    t[0] = av1_round2(x0, 12);
    t[1] = av1_round2(x1, 12);
    t[2] = av1_round2(x2, 12);
    t[3] = av1_round2(x3, 12);
    (void)r;
}

static void av1_inv_adst8(int *t, int r)
{
    av1_inv_adst_permute_in(t, 3);
    for (int i = 0; i < 4; ++i) av1_butterfly(t, 2 * i, 2 * i + 1, 60 - 16 * i, 1, r);
    for (int i = 0; i < 4; ++i) av1_hadamard(t, i, 4 + i, 0, r);
    for (int i = 0; i < 2; ++i) av1_butterfly(t, 4 + 3 * i, 5 + i, 48 - 32 * i, 1, r);
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) av1_hadamard(t, 4 * j + i, 2 + 4 * j + i, 0, r);
    for (int i = 0; i < 2; ++i) av1_butterfly(t, 2 + 4 * i, 3 + 4 * i, 32, 1, r);
    av1_inv_adst_permute_out(t, 3);
}

static void av1_inv_adst16(int *t, int r)
{
    av1_inv_adst_permute_in(t, 4);
    for (int i = 0; i < 8; ++i) av1_butterfly(t, 2 * i, 2 * i + 1, 62 - 8 * i, 1, r);
    for (int i = 0; i < 8; ++i) av1_hadamard(t, i, 8 + i, 0, r);
    for (int i = 0; i < 2; ++i) {
        av1_butterfly(t, 8 + 2 * i, 9 + 2 * i, 56 - 32 * i, 1, r);
        av1_butterfly(t, 13 + 2 * i, 12 + 2 * i, 8 + 32 * i, 1, r);
    }
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 4; ++i) av1_hadamard(t, 8 * j + i, 4 + 8 * j + i, 0, r);
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i)
            av1_butterfly(t, 4 + 8 * j + 3 * i, 5 + 8 * j + i, 48 - 32 * i, 1, r);
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 2; ++i) av1_hadamard(t, 4 * j + i, 2 + 4 * j + i, 0, r);
    for (int i = 0; i < 4; ++i) av1_butterfly(t, 2 + 4 * i, 3 + 4 * i, 32, 1, r);
    av1_inv_adst_permute_out(t, 4);
}

static void av1_inv_adst(int *t, int n, int r)
{
    if (n == 2) av1_inv_adst4(t, r);
    else if (n == 3) av1_inv_adst8(t, r);
    else av1_inv_adst16(t, r);
}

static void av1_inv_identity(int *t, int n)
{
    int len = 1 << n;
    if (n == 2) {
        for (int i = 0; i < len; ++i)
            t[i] = av1_round2((int64_t)t[i] * 5793, 12);
    } else if (n == 3) {
        for (int i = 0; i < len; ++i) t[i] = t[i] * 2;
    } else if (n == 4) {
        for (int i = 0; i < len; ++i)
            t[i] = av1_round2((int64_t)t[i] * 11586, 12);
    } else {
        for (int i = 0; i < len; ++i) t[i] = t[i] * 4;
    }
}

static void av1_inv_txfm_1d(int *t, int n, int type, int r)
{
    if (type == QWAV1_1D_DCT)
        av1_inv_dct(t, n, r);
    else if (type == QWAV1_1D_IDENTITY)
        av1_inv_identity(t, n);
    else
        av1_inv_adst(t, n, r);
}

static const int qwav1_tx_row_shift[QWAV1_TX_SIZES_ALL] = {
    0, 1, 2, 2, 2, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2
};

static int av1_tx_log2(int size)
{
    int log2 = 0;
    while ((1 << log2) < size) ++log2;
    return log2;
}

/* Row (horizontal) 1D type for a given 2D tx type, spec 7.13.3. */
static int av1_row_type(int tx_type)
{
    switch (tx_type) {
    case DCT_DCT:
    case ADST_DCT:
    case FLIPADST_DCT:
    case H_DCT:
        return QWAV1_1D_DCT;
    case DCT_ADST:
    case ADST_ADST:
    case DCT_FLIPADST:
    case FLIPADST_FLIPADST:
    case ADST_FLIPADST:
    case FLIPADST_ADST:
    case H_ADST:
    case H_FLIPADST:
        return QWAV1_1D_ADST;
    default:
        return QWAV1_1D_IDENTITY;
    }
}

static int av1_col_type(int tx_type)
{
    switch (tx_type) {
    case DCT_DCT:
    case DCT_ADST:
    case DCT_FLIPADST:
    case V_DCT:
        return QWAV1_1D_DCT;
    case ADST_DCT:
    case ADST_ADST:
    case FLIPADST_DCT:
    case FLIPADST_FLIPADST:
    case ADST_FLIPADST:
    case FLIPADST_ADST:
    case V_ADST:
    case V_FLIPADST:
        return QWAV1_1D_ADST;
    default:
        return QWAV1_1D_IDENTITY;
    }
}

/* 2D inverse transform process, spec 7.13.3. */
static void av1_inv_txfm_2d(const int32_t *dequant, int w, int h, int tx_size,
                            int tx_type, int bit_depth, int32_t *residual)
{
    int t[64];
    int log2w = av1_tx_log2(w);
    int log2h = av1_tx_log2(h);
    int row_shift = qwav1_tx_row_shift[tx_size];
    int col_shift = 4;
    int row_range = bit_depth + 8;
    int col_range = bit_depth + 6 > 16 ? bit_depth + 6 : 16;
    int row_type = av1_row_type(tx_type);
    int col_type = av1_col_type(tx_type);
    int rect_scale = (log2w > log2h ? log2w - log2h : log2h - log2w) == 1;
    for (int i = 0; i < h; ++i) {
        for (int j = 0; j < w; ++j)
            t[j] = (i < 32 && j < 32) ? dequant[j * h + i] : 0;
        if (rect_scale) {
            for (int j = 0; j < w; ++j)
                t[j] = av1_round2((int64_t)t[j] * 2896, 12);
        }
        av1_inv_txfm_1d(t, log2w, row_type, row_range);
        for (int j = 0; j < w; ++j)
            residual[i * w + j] = av1_round2(t[j], row_shift);
    }
    for (int i = 0; i < h; ++i) {
        for (int j = 0; j < w; ++j) {
            int low = -(1 << (col_range - 1));
            int high = (1 << (col_range - 1)) - 1;
            residual[i * w + j] = av1_clip3(low, high, residual[i * w + j]);
        }
    }
    for (int j = 0; j < w; ++j) {
        for (int i = 0; i < h; ++i) t[i] = residual[i * w + j];
        av1_inv_txfm_1d(t, log2h, col_type, col_range);
        for (int i = 0; i < h; ++i) residual[i * w + j] = t[i];
    }
    for (int i = 0; i < h; ++i)
        for (int j = 0; j < w; ++j)
            residual[i * w + j] = av1_round2(residual[i * w + j], col_shift);
    if ((0x4150 >> tx_type) & 1) {
        for (int i = 0; i < h / 2; ++i) {
            for (int j = 0; j < w; ++j) {
                int tmp = residual[i * w + j];
                residual[i * w + j] = residual[(h - 1 - i) * w + j];
                residual[(h - 1 - i) * w + j] = tmp;
            }
        }
    }
    if ((0x80E0 >> tx_type) & 1) {
        for (int i = 0; i < h; ++i) {
            for (int j = 0; j < w / 2; ++j) {
                int tmp = residual[i * w + j];
                residual[i * w + j] = residual[i * w + (w - 1 - j)];
                residual[i * w + (w - 1 - j)] = tmp;
            }
        }
    }
}

void qwav1_inverse_transform_add_2d(QwAv1DecoderState *state, int plane, int x,
                                    int y, int tx_size, int tx_type)
{
    QwAv1Plane *p;
    int32_t residual[QWAV1_TXFMR_MAX];
    int w = qwav1_tx_size_wide[tx_size];
    int h = qwav1_tx_size_high[tx_size];
    int max_value;
    if (!state || plane < 0 || plane >= 3) return;
    if (w <= 0 || h <= 0 || w * h > QWAV1_TXFMR_MAX) return;
    p = &state->image.planes[plane];
    if (!p->data || x < 0 || y < 0 || x + w > p->width || y + h > p->height)
        return;
    if (state->eob <= 0) return;
    memset(residual, 0, sizeof(residual));
    if (getenv("OURADST") && plane == 0 && x == 0 && y == 0) {
        fprintf(stderr, "OURADST in:");
        for (int q = 0; q < 16; ++q)
            fprintf(stderr, " %d", (int)state->coeffs[q]);
        fprintf(stderr, "\n");
    }
    av1_inv_txfm_2d(state->coeffs, w, h, tx_size, tx_type, state->bit_depth,
                    residual);
    if (getenv("OURADST") && plane == 0 && x == 0 && y == 0) {
        fprintf(stderr, "OURADST res:");
        for (int q = 0; q < 16; ++q) fprintf(stderr, " %d", residual[q]);
        fprintf(stderr, "\n");
    }
    if (getenv("TXVAL"))
    {
        fprintf(stderr, "TXVAL plane=%d x=%d y=%d tx=%d tt=%d eob=%d:", plane,
                x, y, tx_size, tx_type, state->eob);
        for (int q = 0; q < 16; ++q)
            fprintf(stderr, " %d", (int)state->coeffs[q]);
        fprintf(stderr, "\n");
    }
#ifdef QWAV1_TRACE
    if (plane == 1) {
        static int useq_dbg;
        if (useq_dbg < 40) {
            ++useq_dbg;
            fprintf(stderr, "USEQ %d txs=%d tt=%d eob=%d dq0=%d dq1=%d x=%d\n",
                    useq_dbg, tx_size, tx_type, state->eob, state->coeffs[0],
                    state->coeffs[1], x);
        }
    }
#endif
    if (getenv("TXVAL") && plane == 0 && x == 0 && y == 0)
        fprintf(stderr, "TXVAL res0=%d res1=%d\n", residual[0], residual[1]);
    max_value = (1 << state->bit_depth) - 1;
    for (int i = 0; i < h; ++i) {
        for (int j = 0; j < w; ++j) {
            int value = p->data[(size_t)(y + i) * p->stride + x + j] +
                        residual[i * w + j];
            p->data[(size_t)(y + i) * p->stride + x + j] =
                (uint16_t)av1_clip3(0, max_value, value);
        }
    }
}

