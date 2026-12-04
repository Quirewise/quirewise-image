/* AV1 inverse transforms (first-party implementation).
 *
 * Currently implemented: the 4x4 reversible Walsh-Hadamard transform used by
 * AV1 lossless coding (normative process, spec 7.13.1.1 / libaom
 * av1_highbd_iwht4x4_{16,1}_add).  DCT/ADST/identity follow in later rounds.
 */
#include "av1_internal.h"

#include <string.h>
#include <stdio.h>

#define QWAV1_UNIT_QUANT_SHIFT 2

static int av1_clip_pixel(int value, int max_value)
{
    if (value < 0) return 0;
    if (value > max_value) return max_value;
    return value;
}

/* 4x4 inverse WHT with general coefficient support. */
static void av1_iwht4x4_16_add(uint16_t *dst, int stride,
                               const int32_t *coeffs, int bit_depth)
{
    const int max_value = (1 << bit_depth) - 1;
    int32_t tmp[16];
    int i;
#ifdef QWAV1_TRACE
    {
        static int full_dbg;
        if (full_dbg < 40) {
            ++full_dbg;
            fprintf(stderr, "iwht full %d:", full_dbg - 1);
            for (int q = 0; q < 16; ++q) fprintf(stderr, " %d", coeffs[q]);
            fprintf(stderr, "\n");
        }
    }
#endif
    for (i = 0; i < 4; ++i) {
        int32_t a = coeffs[4 * 0 + i] >> QWAV1_UNIT_QUANT_SHIFT;
        int32_t c = coeffs[4 * 1 + i] >> QWAV1_UNIT_QUANT_SHIFT;
        int32_t d = coeffs[4 * 2 + i] >> QWAV1_UNIT_QUANT_SHIFT;
        int32_t b = coeffs[4 * 3 + i] >> QWAV1_UNIT_QUANT_SHIFT;
        int32_t e;
        a += c;
        d -= b;
        e = (a - d) >> 1;
        b = e - b;
        c = e - c;
        a -= b;
        d += c;
        tmp[4 * 0 + i] = a;
        tmp[4 * 1 + i] = b;
        tmp[4 * 2 + i] = c;
        tmp[4 * 3 + i] = d;
    }
    for (i = 0; i < 4; ++i) {
        int row = i;
        int32_t a = tmp[4 * row + 0];        int32_t c = tmp[4 * row + 1];
        int32_t d = tmp[4 * row + 2];
        int32_t b = tmp[4 * row + 3];
        int32_t e;
        a += c;
        d -= b;
        e = (a - d) >> 1;
        b = e - b;
        c = e - c;
        a -= b;
        d += c;
#ifdef QWAV1_TRACE
        if (i == 0)
            fprintf(stderr, "iwht tmp0 %d %d %d %d dst0=%u a=%d\n", tmp[0],
                    tmp[4], tmp[8], tmp[12], dst[0], a);
#endif
        dst[stride * 0 + row] = (uint16_t)av1_clip_pixel(dst[stride * 0 + row] + a,
                                                         max_value);
        dst[stride * 1 + row] = (uint16_t)av1_clip_pixel(dst[stride * 1 + row] + b,
                                                         max_value);
        dst[stride * 2 + row] = (uint16_t)av1_clip_pixel(dst[stride * 2 + row] + c,
                                                         max_value);
        dst[stride * 3 + row] = (uint16_t)av1_clip_pixel(dst[stride * 3 + row] + d,
                                                         max_value);
    }
}

/* 4x4 inverse WHT when only the DC coefficient is present. */
static void av1_iwht4x4_1_add(uint16_t *dst, int stride, const int32_t *coeffs,
                              int bit_depth)
{
    const int max_value = (1 << bit_depth) - 1;
    int32_t a = coeffs[0] >> QWAV1_UNIT_QUANT_SHIFT;
    int32_t e = a >> 1;
    int32_t tmp[4];
    a -= e;
    tmp[0] = a;
    tmp[1] = tmp[2] = tmp[3] = e;
    for (int i = 0; i < 4; ++i) {
        int32_t value = tmp[i];
        int32_t ev = value >> 1;
        int32_t av = value - ev;
        dst[stride * 0 + i] = (uint16_t)av1_clip_pixel(dst[stride * 0 + i] + av,
                                                       max_value);
        dst[stride * 1 + i] = (uint16_t)av1_clip_pixel(dst[stride * 1 + i] + ev,
                                                       max_value);
        dst[stride * 2 + i] = (uint16_t)av1_clip_pixel(dst[stride * 2 + i] + ev,
                                                       max_value);
        dst[stride * 3 + i] = (uint16_t)av1_clip_pixel(dst[stride * 3 + i] + ev,
                                                       max_value);
    }
}

void qwav1_inverse_transform_add(QwAv1DecoderState *state, int plane, int x,
                                 int y, int tx_size, int tx_type)
{
    QwAv1Plane *p;
    int lossless;
    if (!state || plane < 0 || plane >= 3) return;
    lossless = state->seg_lossless[0] || state->frame->coded_lossless;
    if (!lossless) {
        qwav1_inverse_transform_add_2d(state, plane, x, y, tx_size, tx_type);
        return;
    }
    if (tx_size != TX_4X4) return;
    p = &state->image.planes[plane];
    if (!p->data || x < 0 || y < 0 || x >= p->width || y >= p->height)
        return;
#ifdef QWAV1_TRACE
    {
        static int dbg;
        if (dbg < 200) {
            ++dbg;
            fprintf(stderr,
                    "av1x: plane=%d x=%d y=%d eob=%d c0=%d before=%u\n", plane,
                    x, y, state->eob, state->coeffs[0],
                    p->data[(size_t)y * p->stride + x]);
        }
    }
#endif
    if (x + 4 <= p->width + QWAV1_PLANE_PAD &&
        y + 4 <= p->height + QWAV1_PLANE_PAD) {
        if (state->eob <= 0) {
            /* No residual for this transform block. */
        } else if (state->eob == 1) {
            av1_iwht4x4_1_add(p->data + (size_t)y * p->stride + x, p->stride,
                              state->coeffs, state->bit_depth);
        } else {
            av1_iwht4x4_16_add(p->data + (size_t)y * p->stride + x, p->stride,
                               state->coeffs, state->bit_depth);
        }
    } else if (state->eob > 0) {
        /* Partially visible transform block: apply the residual on a local
         * copy and write back only the pixels that lie inside the plane. */
        uint16_t tmp[16];
        int tw = x + 4 <= p->width ? 4 : p->width - x;
        int th = y + 4 <= p->height ? 4 : p->height - y;
        int r, c;
        memset(tmp, 0, sizeof(tmp));
        for (r = 0; r < th; ++r)
            for (c = 0; c < tw; ++c)
                tmp[r * 4 + c] =
                    p->data[(size_t)(y + r) * p->stride + (x + c)];
        if (state->eob == 1)
            av1_iwht4x4_1_add(tmp, 4, state->coeffs, state->bit_depth);
        else
            av1_iwht4x4_16_add(tmp, 4, state->coeffs, state->bit_depth);
        for (r = 0; r < th; ++r)
            for (c = 0; c < tw; ++c)
                p->data[(size_t)(y + r) * p->stride + (x + c)] = tmp[r * 4 + c];
    }
}



