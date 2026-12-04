#include "jxl_decoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void qwjxl_reader_init(QwJxlBitReader *br, const uint8_t *data, size_t size)
{
    memset(br, 0, sizeof(*br));
    br->data = data;
    br->size = data ? size : 0;
}

static void jxl_refill(QwJxlBitReader *br)
{
    while (br->bits <= 56 && br->byte_pos < br->size) {
        br->buf |= (uint64_t)br->data[br->byte_pos++] << br->bits;
        br->bits += 8;
    }
}

uint64_t qwjxl_read_bits64(QwJxlBitReader *br, unsigned n)
{
    uint64_t mask;
    uint64_t value;
    if (n == 0) return 0;
    if (n > 64) {
        br->error = 1;
        return 0;
    }
    if (br->bits < n) jxl_refill(br);
    if (br->bits < n) {
        br->error = 1;
        n = br->bits;
    }
    mask = (n == 64) ? UINT64_MAX : ((UINT64_C(1) << n) - 1);
    value = br->buf & mask;
    br->buf >>= n;
    br->bits -= n;
    return value;
}

void qwjxl_align_byte(QwJxlBitReader *br)
{
    unsigned rem;
    if (!br) return;
    rem = (unsigned)(qwjxl_bits_read(br) & 7u);
    if (rem) (void)qwjxl_read_bits(br, 8u - rem);
}

uint32_t qwjxl_read_bits(QwJxlBitReader *br, unsigned n)
{
    return (uint32_t)qwjxl_read_bits64(br, n);
}

uint32_t qwjxl_peek_bits(QwJxlBitReader *br, unsigned n)
{
    if (n == 0) return 0;
    if (n > 32) n = 32;
    if (br->bits < n) jxl_refill(br);
    if (br->bits < n) br->error = 1;
    return (uint32_t)(br->buf & ((UINT64_C(1) << n) - 1));
}

size_t qwjxl_bits_read(const QwJxlBitReader *br)
{
    return br->byte_pos * 8 - br->bits;
}

int qwjxl_read_signature(QwJxlBitReader *br)
{
    uint32_t sig1;
    uint32_t sig2;
    if (!br) return 0;
    sig1 = qwjxl_read_bits(br, 8);
    sig2 = qwjxl_read_bits(br, 8);
    if (br->error || sig1 != 0xffu || sig2 != 0x0au) {
        br->error = 1;
        return 0;
    }
    return 1;
}

static uint32_t jxl_large_size(QwJxlBitReader *br)
{
    static const uint32_t bits[4] = { 9, 13, 18, 30 };
    return 1 + (uint32_t)qwjxl_read_bits64(br, bits[qwjxl_read_bits(br, 2) & 3]);
}

int qwjxl_read_size(QwJxlBitReader *br, QwJxlSize *size)
{
    static const uint32_t num[7] = { 1, 12, 4, 3, 16, 5, 2 };
    static const uint32_t den[7] = { 1, 10, 3, 2, 9, 4, 1 };
    uint32_t ysize;
    uint32_t ratio;
    uint32_t xsize;
    if (!br || !size) return 0;
    memset(size, 0, sizeof(*size));
    size->small = (int)qwjxl_read_bits(br, 1);
    if (size->small) {
        ysize = (qwjxl_read_bits(br, 5) + 1) * 8;
    } else {
        ysize = jxl_large_size(br);
    }
    ratio = qwjxl_read_bits(br, 3);
    size->ratio = (int)ratio;
    if (ratio != 0) {
        xsize = (uint32_t)(((uint64_t)ysize * num[ratio - 1]) / den[ratio - 1]);
    } else if (size->small) {
        xsize = (qwjxl_read_bits(br, 5) + 1) * 8;
    } else {
        xsize = jxl_large_size(br);
    }
    if (br->error) return 0;
    size->xsize = xsize;
    size->ysize = ysize;
    return 1;
}
static uint32_t jxl_u32_select(QwJxlBitReader *br, const int kind[4],
                               const uint32_t n[4], const uint32_t off[4],
                               const uint32_t val[4])
{
    unsigned sel = qwjxl_read_bits(br, 2);
    switch (kind[sel]) {
    case 0: return val[sel];
    case 1: return qwjxl_read_bits(br, n[sel]) + off[sel];
    default: return qwjxl_read_bits(br, n[sel]) + off[sel];
    }
}



static int jxl_read_bitdepth(QwJxlBitReader *br, QwJxlImageMetadata *md)
{
    static const int ik[4] = { 0, 0, 0, 1 };
    static const uint32_t in[4] = { 0, 0, 0, 6 };
    static const uint32_t io[4] = { 0, 0, 0, 1 };
    static const uint32_t iv[4] = { 8, 10, 12, 0 };
    static const int fk[4] = { 0, 0, 0, 1 };
    static const uint32_t fn[4] = { 0, 0, 0, 6 };
    static const uint32_t fo[4] = { 0, 0, 0, 1 };
    static const uint32_t fv[4] = { 32, 16, 24, 0 };
    md->floating_point = (int)qwjxl_read_bits(br, 1);
    if (md->floating_point) {
        md->bit_depth = (int)jxl_u32_select(br, fk, fn, fo, fv);
        md->exponent_bits = (int)qwjxl_read_bits(br, 4) + 1;
    } else {
        md->bit_depth = (int)jxl_u32_select(br, ik, in, io, iv);
        md->exponent_bits = 0;
    }
    return !br->error;
}

static uint64_t jxl_read_u64(QwJxlBitReader *br)
{
    unsigned sel = qwjxl_read_bits(br, 2);
    uint64_t result;
    unsigned shift;
    if (sel == 0) return 0;
    if (sel == 1) return 1 + qwjxl_read_bits(br, 4);
    if (sel == 2) return 17 + qwjxl_read_bits(br, 8);
    result = qwjxl_read_bits(br, 12);
    shift = 12;
    while (qwjxl_read_bits(br, 1)) {
        if (shift >= 60) {
            result |= (uint64_t)qwjxl_read_bits(br, 4) << shift;
            break;
        }
        result |= (uint64_t)qwjxl_read_bits(br, 8) << shift;
        shift += 8;
    }
    return result;
}

static int jxl_read_animation(QwJxlBitReader *br)
{
    static const int nk[4] = { 0, 0, 1, 1 };
    static const uint32_t nn[4] = { 0, 0, 10, 30 };
    static const uint32_t noff[4] = { 0, 0, 1, 1 };
    static const uint32_t nv[4] = { 100, 1000, 0, 0 };
    static const int dk[4] = { 0, 0, 1, 1 };
    static const uint32_t dn[4] = { 0, 0, 8, 10 };
    static const uint32_t doff[4] = { 0, 0, 1, 1 };
    static const uint32_t dv[4] = { 1, 1001, 0, 0 };
    static const int lk[4] = { 0, 1, 1, 1 };
    static const uint32_t ln[4] = { 0, 3, 16, 32 };
    static const uint32_t lo[4] = { 0, 0, 0, 0 };
    static const uint32_t lv[4] = { 0, 0, 0, 0 };
    (void)jxl_u32_select(br, nk, nn, noff, nv);
    (void)jxl_u32_select(br, dk, dn, doff, dv);
    (void)jxl_u32_select(br, lk, ln, lo, lv);
    (void)qwjxl_read_bits(br, 1);
    return !br->error;
}

static int jxl_read_color_encoding(QwJxlBitReader *br, QwJxlImageMetadata *md)
{
    md->color_all_default = 0;
    md->want_icc = (int)qwjxl_read_bits(br, 1);
    if (md->want_icc) {
        md->color_space = 0;
        return !br->error;
    }
    md->color_space = (int)qwjxl_read_bits(br, 2);
    if (md->want_icc) return !br->error;
    if (md->color_space == 2) {
        if (qwjxl_read_bits(br, 1) == 0) (void)qwjxl_read_bits(br, 24);
        if (qwjxl_read_bits(br, 1) == 0) (void)qwjxl_read_bits(br, 3);
        (void)qwjxl_read_bits(br, 2);
        return !br->error;
    }
    if (qwjxl_read_bits(br, 1) == 0) (void)qwjxl_read_bits(br, 2);
    if (md->color_space != 1) {
        if (qwjxl_read_bits(br, 1) == 0) (void)qwjxl_read_bits(br, 2);
    }
    if (qwjxl_read_bits(br, 1) == 0) {
        int have_gamma = (int)qwjxl_read_bits(br, 1);
        if (have_gamma)
            (void)qwjxl_read_bits(br, 24);
        else
            (void)qwjxl_read_bits(br, 3);
    }
    (void)qwjxl_read_bits(br, 2);
    return !br->error;
}

int qwjxl_read_image_metadata(QwJxlBitReader *br, QwJxlImageMetadata *md)
{
    static const int ek[4] = { 0, 0, 1, 1 };
    static const uint32_t en[4] = { 0, 0, 4, 12 };
    static const uint32_t eo[4] = { 0, 0, 2, 1 };
    static const uint32_t ev[4] = { 0, 1, 0, 0 };
    if (!br || !md) return 0;
    (void)jxl_read_u64;
    memset(md, 0, sizeof(*md));
    md->all_default = (int)qwjxl_read_bits(br, 1);
    if (md->all_default) {
        md->bit_depth = 8;
        md->modular_16bit_sufficient = 1;
        md->xyb_encoded = 1;
        md->color_all_default = 1;
    } else {
        md->extra_fields = (int)qwjxl_read_bits(br, 1);
        if (md->extra_fields) {
            md->orientation = (int)qwjxl_read_bits(br, 3) + 1;
            if (qwjxl_read_bits(br, 1)) {
                QwJxlSize sz;
                if (!qwjxl_read_size(br, &sz)) {
                    if (getenv("JXLDBG")) fprintf(stderr, "MDBG preview size\n");
                    return 0;
                }
            }
            if (qwjxl_read_bits(br, 1)) {
                if (getenv("JXLDBG")) fprintf(stderr, "MDBG preview\n");
                return 0;
            }
            if (qwjxl_read_bits(br, 1)) {
                if (!jxl_read_animation(br)) {
                    if (getenv("JXLDBG")) fprintf(stderr, "MDBG anim\n");
                    return 0;
                }
            }
        }
        if (!jxl_read_bitdepth(br, md)) {
            if (getenv("JXLDBG")) fprintf(stderr, "MDBG depth\n");
            return 0;
        }
        md->modular_16bit_sufficient = (int)qwjxl_read_bits(br, 1);
        md->extra_channels = (int)jxl_u32_select(br, ek, en, eo, ev);
        if (md->extra_channels > 0) {
            if (getenv("JXLDBG")) fprintf(stderr, "MDBG ec=%d\n", md->extra_channels);
            return 0;
        }
        md->xyb_encoded = (int)qwjxl_read_bits(br, 1);
        if (!jxl_read_color_encoding(br, md)) {
            if (getenv("JXLDBG")) fprintf(stderr, "MDBG color\n");
            return 0;
        }
        if (md->extra_fields) {
            if (!qwjxl_read_bits(br, 1)) {
                if (getenv("JXLDBG")) fprintf(stderr, "MDBG tone\n");
                return 0;
            }
        }
    }
    /* Extensions: U64 bitmask at the end of ImageMetadata. */
    (void)jxl_read_u64(br);
    /* CustomTransformData is always present; its all_default bit is a
     * single bit for the common lossless RGB case. */
    {
        int ad = (int)qwjxl_read_bits(br, 1);
        if (ad == 0) {
            if (md->xyb_encoded) {
                if (getenv("JXLDBG")) fprintf(stderr, "MDBG opsin pos=%zu\n",
                                             qwjxl_bits_read(br));
                return 0; /* opsin matrix unsupported */
            }
            {
                int mask = (int)qwjxl_read_bits(br, 3);
                static const int weight_counts[3] = { 15, 55, 210 };
                int b;
                for (b = 0; b < 3; ++b) {
                    if (mask & (1 << b)) {
                        int n = weight_counts[b];
                        while (n-- > 0) (void)qwjxl_read_bits(br, 16);
                    }
                }
                if (getenv("JXLDBG"))
                    fprintf(stderr, "MDBG weightskip mask=%d pos=%zu\n", mask,
                            qwjxl_bits_read(br));
            }
        }
        if (getenv("JXLDBG")) fprintf(stderr, "MDBG tail ok pos=%zu\n",
                                     qwjxl_bits_read(br));
    }
    qwjxl_align_byte(br);
    return 1;
}

int qwjxl_read_frame_header(QwJxlBitReader *br, const QwJxlImageMetadata *md,
                            QwJxlFrameHeader *fh)
{
    static const int ftk[4] = { 0, 0, 0, 0 };
    static const uint32_t ftn[4] = { 0, 0, 0, 0 };
    static const uint32_t fto[4] = { 0, 0, 0, 0 };
    static const uint32_t ftv[4] = { 0, 1, 2, 3 };
    static const int upk[4] = { 0, 0, 0, 0 };
    static const uint32_t upn[4] = { 0, 0, 0, 0 };
    static const uint32_t upo[4] = { 0, 0, 0, 0 };
    static const uint32_t upv[4] = { 1, 2, 4, 8 };
    static const int pk[4] = { 0, 0, 0, 1 };
    static const uint32_t pn[4] = { 0, 0, 0, 3 };
    static const uint32_t po[4] = { 0, 0, 0, 4 };
    static const uint32_t pv[4] = { 1, 2, 3, 0 };
    static const int bmk[4] = { 0, 0, 0, 1 };
    static const uint32_t bmn[4] = { 0, 0, 0, 2 };
    static const uint32_t bmo[4] = { 0, 0, 0, 3 };
    static const uint32_t bmv[4] = { 0, 1, 2, 0 };
    if (!br || !md || !fh) return 0;
    memset(fh, 0, sizeof(*fh));
    fh->all_default = (int)qwjxl_read_bits(br, 1);
    if (fh->all_default) {
        fh->frame_type = 0;
        fh->modular = 0;
        fh->upsampling = 1;
        fh->num_passes = 1;
        fh->is_last = 1;
        return !br->error;
    }
    fh->frame_type = (int)jxl_u32_select(br, ftk, ftn, fto, ftv);
    fh->modular = (int)qwjxl_read_bits(br, 1);
    fh->flags = jxl_read_u64(br);
    if (md->xyb_encoded) {
        fh->color_transform = 2;
    } else {
        fh->color_transform = qwjxl_read_bits(br, 1) ? 1 : 0;
    }
    if (fh->color_transform == 1 && (fh->flags & 0x20u) == 0) {
        /* YCbCr chroma subsampling: three 2-bit values. */
        (void)qwjxl_read_bits(br, 2);
        (void)qwjxl_read_bits(br, 2);
        (void)qwjxl_read_bits(br, 2);
    }
    if ((fh->flags & 0x20u) == 0)
        fh->upsampling = (int)jxl_u32_select(br, upk, upn, upo, upv);
    if (fh->modular) fh->group_size_shift = (int)qwjxl_read_bits(br, 2);
    {
        if (!fh->modular && fh->color_transform == 2) {
            (void)qwjxl_read_bits(br, 3);
            (void)qwjxl_read_bits(br, 3);
        }
    }
    if (fh->frame_type != 2) {
        fh->num_passes = (int)jxl_u32_select(br, pk, pn, po, pv);
        if (fh->num_passes != 1) {
            int nds = (int)jxl_u32_select(br, pk, pn, po, pv);
            for (int i = 0; i < fh->num_passes - 1; ++i)
                (void)qwjxl_read_bits(br, 2);
            for (int i = 0; i < nds; ++i) (void)qwjxl_read_bits(br, 2);
            for (int i = 0; i < nds; ++i) (void)qwjxl_read_bits(br, 2);
        }
    }
    if (fh->frame_type == 1) {
        fh->is_last = 0;
        return !br->error;
    }
    {
        int custom = (int)qwjxl_read_bits(br, 1);
        if (custom) return 0; /* custom size/origin unsupported for now */
    }
    if (fh->frame_type == 0 || fh->frame_type == 3) {
        (void)jxl_u32_select(br, bmk, bmn, bmo, bmv);
        fh->is_last = (int)qwjxl_read_bits(br, 1);
    }
    if (fh->is_last) {
        static const int nk[4] = { 0, 1, 1, 1 };
        static const uint32_t nn[4] = { 0, 4, 5, 10 };
        static const uint32_t no[4] = { 0, 0, 16, 48 };
        static const uint32_t nv[4] = { 0, 0, 0, 0 };
        uint32_t name_len = jxl_u32_select(br, nk, nn, no, nv);
        if (name_len > 1071) return 0;
        for (uint32_t i = 0; i < name_len; ++i) (void)qwjxl_read_bits(br, 8);
    }
    {
        int ad = (int)qwjxl_read_bits(br, 1);
        if (ad == 0) {
            fh->gab = (int)qwjxl_read_bits(br, 1);
            if (fh->gab) {
                int custom = (int)qwjxl_read_bits(br, 1);
                if (custom) return 0;
            }
            fh->epf_iters = (int)qwjxl_read_bits(br, 2);
            if (fh->epf_iters > 0) {
                if (!fh->modular) {
                    int sharp_custom = (int)qwjxl_read_bits(br, 1);
                    if (sharp_custom) return 0;
                }
                {
                    int weight_custom = (int)qwjxl_read_bits(br, 1);
                    if (weight_custom) return 0;
                }
                {
                    int sigma_custom = (int)qwjxl_read_bits(br, 1);
                    if (sigma_custom) return 0;
                }
                if (fh->modular) (void)qwjxl_read_bits(br, 16);
            }
            (void)jxl_read_u64(br);
        }
    }
    (void)jxl_read_u64(br);
    return !br->error;
}
