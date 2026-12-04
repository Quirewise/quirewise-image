#include "hevc_decode.h"
#include "hevc_recon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void qwhevc_decoder_init(QwHevcDecoder *dec, const QwHevcSps *sps,
                         const QwHevcPps *pps, const uint8_t *cabac_data,
                         size_t cabac_size, int slice_type, int slice_qp,
                         int sao_luma, int sao_chroma, int trace)
{
    size_t cells;
    memset(dec, 0, sizeof(*dec));
    dec->sps = sps;
    dec->pps = pps;
    dec->slice_type = slice_type;
    dec->slice_qp = slice_qp;
    dec->cu_qp = slice_qp;
    dec->last_qpy = slice_qp;
    dec->qg_pred = slice_qp;
    dec->qp_stride = (int)((sps->pic_width + 31) / 32);
    {
        int ctx = (int)((sps->pic_width + (1u << sps->log2_ctb_size) - 1) >>
                        sps->log2_ctb_size);
        int cty = (int)((sps->pic_height + (1u << sps->log2_ctb_size) - 1) >>
                        sps->log2_ctb_size);
        dec->sao_stride = ctx;
        dec->sao_map = (QwHevcSaoInfo *)calloc((size_t)ctx * (size_t)cty,
                                               sizeof(QwHevcSaoInfo));
    }
    {
        size_t qcells = (size_t)dec->qp_stride * ((sps->pic_height + 31) / 32);
        dec->qp_grid = (uint8_t *)calloc(qcells ? qcells : 1, 1);
        if (dec->qp_grid) memset(dec->qp_grid, (uint8_t)slice_qp, qcells);
    }
    {
        size_t ccells;
        dec->qpy_stride = (int)((sps->pic_width + 3) / 4);
        ccells = (size_t)dec->qpy_stride * ((sps->pic_height + 3) / 4);
        dec->qpy_cu = (uint8_t *)calloc(ccells ? ccells : 1, 1);
        if (dec->qpy_cu) memset(dec->qpy_cu, (uint8_t)slice_qp, ccells);
    }
    dec->sao_luma = sao_luma;
    dec->sao_chroma = sao_chroma;
    dec->trace = trace;
    qwhevc_cabac_init(&dec->cab, cabac_data, cabac_size);
    qwhevc_contexts_init(&dec->ctx, slice_type, slice_qp);
    dec->depth_stride = (int)((sps->pic_width + 7) / 8);
    cells = (size_t)dec->depth_stride * ((sps->pic_height + 7) / 8);
    dec->ct_depth = (uint8_t *)calloc(cells ? cells : 1, 1);
    dec->mode_stride = (int)((sps->pic_width + 3) / 4);
    dec->intra_mode = (uint8_t *)calloc((size_t)dec->mode_stride *
                                            ((sps->pic_height + 3) / 4) + 1, 1);
    dec->chroma_mode = (uint8_t *)calloc((size_t)dec->mode_stride *
                                             ((sps->pic_height + 3) / 4) + 1, 1);
}

void qwhevc_decoder_free(QwHevcDecoder *dec)
{
    if (!dec) return;
    free(dec->ct_depth);
    dec->ct_depth = NULL;
    free(dec->intra_mode);
    dec->intra_mode = NULL;
    free(dec->chroma_mode);
    dec->chroma_mode = NULL;
    free(dec->qp_grid);
    dec->qp_grid = NULL;
    free(dec->qpy_cu);
    dec->qpy_cu = NULL;
}

static int get_ct_depth(const QwHevcDecoder *dec, int x, int y)
{
    if (x < 0 || y < 0) return -1;
    if ((uint32_t)x >= dec->sps->pic_width || (uint32_t)y >= dec->sps->pic_height)
        return -1;
    return dec->ct_depth[(y >> 3) * dec->depth_stride + (x >> 3)];
}

static void set_ct_depth(QwHevcDecoder *dec, int x, int y, int log2_size, int depth)
{
    int size = 1 << log2_size;
    int cx, cy;
    for (cy = y; cy < y + size; cy += 8)
        for (cx = x; cx < x + size; cx += 8)
            if ((uint32_t)cx < dec->sps->pic_width && (uint32_t)cy < dec->sps->pic_height)
                dec->ct_depth[(cy >> 3) * dec->depth_stride + (cx >> 3)] = (uint8_t)depth;
}

static void syn(const char *name)
{
    if (getenv("QW_BSYN"))
        fprintf(stderr, "SYN %s @%ld\n", name, qwhevc_cabac_bin_count());
}

static int decode_last_sig_prefix(QwHevcDecoder *dec, int log2_size, int c_idx, uint8_t *ctx_base);

static int decode_fl_bypass(QwHevcCabac *cab, int n)
{
    return qwhevc_cabac_fl_bypass(cab, n);
}

static int decode_tu_bypass(QwHevcCabac *cab, int c_max)
{
    int v = 0;
    while (v < c_max && qwhevc_cabac_bypass(cab)) v++;
    return v;
}

static void decode_sao_component(QwHevcDecoder *dec, QwHevcSaoInfo *sao,
                                 int c_idx, int bit_depth, int type_override)
{
    int c_max = (1 << ((bit_depth < 10 ? bit_depth : 10) - 5)) - 1;
    int i;
    int type = type_override;
    if (type < 0) {
        syn("sao_type");
        qwhevc_cabac_set_tag("saot");
        type = qwhevc_cabac_bin(&dec->cab, &dec->ctx.sao_type);
        if (type) type = qwhevc_cabac_bypass(&dec->cab) ? 2 : 1;
    }
    sao->type_idx[c_idx] = (uint32_t)type;
    if (type == 0) return;
    {
        int abs_value[4];
        int sign[4];
        for (i = 0; i < 4; ++i) {
            syn("sao_off");
            qwhevc_cabac_set_tag("saoo");
            abs_value[i] = decode_tu_bypass(&dec->cab, c_max);
        }
        if (type == 1) {
            for (i = 0; i < 4; ++i) {
                if (abs_value[i]) {
                    syn("sao_sign");
                    qwhevc_cabac_set_tag("saos");
                    sign[i] = qwhevc_cabac_bypass(&dec->cab) ? -1 : 1;
                } else {
                    sign[i] = 0;
                }
            }
        } else {
            sign[0] = sign[1] = 1;
            sign[2] = sign[3] = -1;
        }
        for (i = 0; i < 4; ++i)
            sao->offset[c_idx][i] = sign[i] * abs_value[i];
    }
    if (type == 1) {
        syn("sao_band");
        qwhevc_cabac_set_tag("saob");
        sao->band_position[c_idx] = decode_fl_bypass(&dec->cab, 5);
    } else if (c_idx == 0 || c_idx == 1) {
        qwhevc_cabac_set_tag("saoc");
        sao->eo_class[c_idx] = decode_fl_bypass(&dec->cab, 2);
        if (c_idx == 1) sao->eo_class[2] = sao->eo_class[1];
    }
}

static void decode_sao(QwHevcDecoder *dec, int ctb_x, int ctb_y)
{
    QwHevcSaoInfo sao;
    int x = ctb_x << dec->sps->log2_ctb_size;
    int y = ctb_y << dec->sps->log2_ctb_size;
    int bit_depth = (int)dec->sps->bit_depth_luma;
    memset(&sao, 0, sizeof(sao));
    if (getenv("QW_CTU") && ctb_x < 4 && ctb_y < 128)
        fprintf(stderr, "QSAO x=%d y=%d binidx=%ld r=%u v=%u bn=%d pos=%zu\n", ctb_x, ctb_y,
                qwhevc_cabac_bin_count(), dec->cab.range, dec->cab.value,
                dec->cab.bits_needed, dec->cab.pos);
    if (!dec->sao_luma && !dec->sao_chroma) return;
    if (ctb_x > 0) {
        qwhevc_cabac_set_tag("saom");
        if (getenv("QW_RSYN")) fprintf(stderr, "QSM pre state=%d mps=%d r=%u v=%u bn=%d pos=%zu\n",
            dec->ctx.sao_merge >> 1, dec->ctx.sao_merge & 1,
            dec->cab.range, dec->cab.value, dec->cab.bits_needed, dec->cab.pos);
        sao.merge_left = qwhevc_cabac_bin(&dec->cab, &dec->ctx.sao_merge);
    }
    if (ctb_y > 0 && !sao.merge_left) {
        qwhevc_cabac_set_tag("saom");
        sao.merge_up = qwhevc_cabac_bin(&dec->cab, &dec->ctx.sao_merge);
    }
    if (!sao.merge_left && !sao.merge_up) {
        if (dec->sao_luma) decode_sao_component(dec, &sao, 0, bit_depth, -1);
        if (dec->sao_chroma) {
            decode_sao_component(dec, &sao, 1, bit_depth, -1);
            decode_sao_component(dec, &sao, 2, bit_depth, (int)sao.type_idx[1]);
        }
    }
    if (dec->sao_map && dec->sao_stride > 0) {
        int idx = ctb_y * dec->sao_stride + ctb_x;
        if (sao.merge_left && ctb_x > 0)
            sao = dec->sao_map[idx - 1];
        else if (sao.merge_up && ctb_y > 0)
            sao = dec->sao_map[idx - dec->sao_stride];
        if (idx >= 0) dec->sao_map[idx] = sao;
    }
    if (dec->trace && x < 128 && y < 128) {
        fprintf(stderr,
                "SAO m=%d/%d type=%d,%d,%d off=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d band=%d,%d,%d class=%d\n",
                sao.merge_left, sao.merge_up, sao.type_idx[0], sao.type_idx[1],
                sao.type_idx[2], sao.offset[0][0], sao.offset[0][1],
                sao.offset[0][2], sao.offset[0][3], sao.offset[1][0],
                sao.offset[1][1], sao.offset[1][2], sao.offset[1][3],
                sao.offset[2][0], sao.offset[2][1], sao.offset[2][2],
                sao.offset[2][3], sao.band_position[0], sao.band_position[1],
                sao.band_position[2], sao.eo_class[0]);
    }
}


static void store_intra_mode(QwHevcDecoder *dec, int x, int y, int size, int mode)
{
    int cx, cy;
    for (cy = y; cy < y + size; cy += 4)
        for (cx = x; cx < x + size; cx += 4)
            if (cx < (int)dec->sps->pic_width && cy < (int)dec->sps->pic_height)
                dec->intra_mode[(cy >> 2) * dec->mode_stride + (cx >> 2)] = (uint8_t)mode;
}

static int load_intra_mode(QwHevcDecoder *dec, int x, int y)
{
    if (x < 0 || y < 0 || x >= (int)dec->sps->pic_width ||
        y >= (int)dec->sps->pic_height)
        return 1;
    return dec->intra_mode[(y >> 2) * dec->mode_stride + (x >> 2)];
}

static void fill_candidates(QwHevcDecoder *dec, int x, int y, int cand[3])
{
    int a = 1;
    int b = 1;
    int ctb_top = (y >> dec->sps->log2_ctb_size) << dec->sps->log2_ctb_size;
    if (x > 0) a = load_intra_mode(dec, x - 1, y);
    if (y > 0 && y - 1 >= ctb_top) b = load_intra_mode(dec, x, y - 1);
    if (a == b) {
        if (a < 2) {
            cand[0] = 0;
            cand[1] = 1;
            cand[2] = 26;
        } else {
            cand[0] = a;
            cand[1] = 2 + ((a - 2 - 1 + 32) % 32);
            cand[2] = 2 + ((a - 2 + 1) % 32);
        }
    } else {
        cand[0] = a;
        cand[1] = b;
        if (a != 0 && b != 0)
            cand[2] = 0;
        else if (a != 1 && b != 1)
            cand[2] = 1;
        else
            cand[2] = 26;
    }
}

static int map_rem_mode(int rem, const int cand[3])
{
    int list[3] = { cand[0], cand[1], cand[2] };
    int mode = rem;
    int i;
    if (list[0] > list[1]) { int t = list[0]; list[0] = list[1]; list[1] = t; }
    if (list[0] > list[2]) { int t = list[0]; list[0] = list[2]; list[2] = t; }
    if (list[1] > list[2]) { int t = list[1]; list[1] = list[2]; list[2] = t; }
    for (i = 0; i <= 2; ++i)
        if (mode >= list[i]) mode++;
    return mode;
}

static int intra_scan_idx(int log2_size, int c_idx, int mode)
{
    if (log2_size == 2 || (log2_size == 3 && c_idx == 0)) {
        if (mode >= 6 && mode <= 14) return 2;
        if (mode >= 22 && mode <= 30) return 1;
    }
    return 0;
}



static const uint8_t qw_sig_ctx_4x4[16] = {
    0, 1, 4, 5,
    2, 3, 4, 5,
    6, 6, 8, 8,
    7, 7, 8, 99
};

static int decode_egk_bypass(QwHevcCabac *cab, int k)
{
    int count = 0;
    int value = 0;
    int i;
    while (qwhevc_cabac_bypass(cab)) {
        count++;
        if (count > 16) break;
    }
    (void)i;
    value = (int)qwhevc_cabac_fl_bypass(cab, count + k);
    return (int)((((uint32_t)1 << count) - 1) << k) + value;
}

static void decode_cu_qp_delta(QwHevcDecoder *dec)
{
    int abs_value = 0;
    int sign = 0;
    if (!dec->pps->cu_qp_delta_enabled || dec->cu_qp_delta_coded) return;
    syn("qp_abs");
    qwhevc_cabac_set_tag("qpd");
    if (qwhevc_cabac_bin(&dec->cab, &dec->ctx.cu_qp_delta_abs[0])) {
        int prefix = 1;
        int i;
        for (i = 0; i < 4; ++i) {
            if (!qwhevc_cabac_bin(&dec->cab, &dec->ctx.cu_qp_delta_abs[1])) break;
            prefix++;
        }
        if (prefix == 5) abs_value = decode_egk_bypass(&dec->cab, 0) + 5;
        else abs_value = prefix;
    }
    if (abs_value) {
        qwhevc_cabac_set_tag("qpd");
        sign = qwhevc_cabac_bypass(&dec->cab);
    }
    dec->cu_qp_delta_coded = 1;
    {
        int d = abs_value ? (sign ? -abs_value : abs_value) : 0;
        dec->cu_qp = (dec->qg_pred + d + 52) % 52;
        if (getenv("QW_FORCE10") && dec->qg_x == 288 && dec->qg_y == 128)
            dec->cu_qp = 10;
        if (getenv("QW_GWDBG") && dec->qg_y == 128)
            fprintf(stderr, "GWDBG delta x=%d d=%d qp=%d\n", dec->qg_x, d, dec->cu_qp);
        dec->last_qpy = dec->cu_qp;
        /* experiment: keep QG grid at its pre-delta predicted value,
           matching libde265/ffmpeg neighbor reads */
        if (getenv("QW_QPGRID_PRE") == NULL)
            if (dec->qp_grid)
                dec->qp_grid[(dec->qg_y / 32) * dec->qp_stride + dec->qg_x / 32] =
                    (uint8_t)dec->cu_qp;
    }
    if (dec->trace)
        fprintf(stderr, "QP abs=%d sign=%d\n", abs_value, sign);
}

static int decode_abs_remaining(QwHevcCabac *cab, int rice)
{
    unsigned prefix = 0;
    int value;
    while (qwhevc_cabac_bypass(cab)) {
        prefix++;
        if (prefix > 18) break;
    }
    if (prefix <= 3) {
        value = (int)((prefix << rice) + qwhevc_cabac_fl_bypass(cab, rice));
    } else {
        int n = (int)(prefix - 3 + rice);
        int codeword = qwhevc_cabac_fl_bypass(cab, n);
        value = (int)((((uint32_t)1 << (prefix - 3)) + 3 - 1) << rice) + codeword;
    }
    return value;
}

static uint8_t qw_sigctx[4][2][2][4][1024];
static int8_t qw_sbscan[4][3][64][2];
static int qw_tables_built;

static void qw_build_scan(int log2_size, int scan_idx, int8_t (*pos)[2])
{
    int i = 0, x = 0, y = 0;
    int n = 1 << log2_size;
    if (log2_size == 0) { pos[0][0] = 0; pos[0][1] = 0; return; }
    if (scan_idx == 1) {
        for (y = 0; y < n; ++y)
            for (x = 0; x < n; ++x) { pos[i][0] = (int8_t)x; pos[i][1] = (int8_t)y; i++; }
    } else if (scan_idx == 2) {
        for (x = 0; x < n; ++x)
            for (y = 0; y < n; ++y) { pos[i][0] = (int8_t)x; pos[i][1] = (int8_t)y; i++; }
    } else {
        x = 0; y = 0;
        do {
            while (y >= 0) {
                if (x < n && y < n) { pos[i][0] = (int8_t)x; pos[i][1] = (int8_t)y; i++; }
                y--; x++;
            }
            y = x; x = 0;
        } while (i < n * n);
    }
}

static int qw_sbscan_index(int sb_log2, int scan_idx, int x, int y)
{
    int i;
    int n = 1 << sb_log2;
    if (sb_log2 == 0) return 0;
    for (i = 0; i < n * n; ++i)
        if (qw_sbscan[sb_log2][scan_idx][i][0] == x &&
            qw_sbscan[sb_log2][scan_idx][i][1] == y)
            return i;
    return 0;
}

static void qw_build_tables(void)
{
    int log2_size, c, sc, prev, y, x;
    if (qw_tables_built) return;
    for (log2_size = 0; log2_size <= 3; ++log2_size)
        for (sc = 0; sc < 3; ++sc)
            qw_build_scan(log2_size, sc, qw_sbscan[log2_size][sc]);
    for (log2_size = 2; log2_size <= 5; ++log2_size)
        for (c = 0; c < 2; ++c)
            for (sc = 0; sc < 2; ++sc)
                for (prev = 0; prev < 4; ++prev) {
                    int w = 1 << log2_size;
                    int sbw = w >> 2;
                    for (y = 0; y < w; ++y)
                        for (x = 0; x < w; ++x) {
                            int sig;
                            if (sbw == 1) {
                                sig = qw_sig_ctx_4x4[(y << 2) + x];
                            } else if (x + y == 0) {
                                sig = 0;
                            } else {
                                int xs = x >> 2;
                                int ys = y >> 2;
                                int xp = x & 3;
                                int yp = y & 3;
                                switch (prev) {
                                case 0: sig = (xp + yp >= 3) ? 0 : (xp + yp > 0) ? 1 : 2; break;
                                case 1: sig = (yp == 0) ? 2 : (yp == 1) ? 1 : 0; break;
                                case 2: sig = (xp == 0) ? 2 : (xp == 1) ? 1 : 0; break;
                                default: sig = 2; break;
                                }
                                if (c == 0) {
                                    if (xs + ys > 0) sig += 3;
                                    if (sbw == 2) sig += (sc == 0) ? 9 : 15;
                                    else sig += 21;
                                } else {
                                    if (sbw == 2) sig += 9;
                                    else sig += 12;
                                }
                            }
                            qw_sigctx[log2_size - 2][c][sc][prev][x + (y << log2_size)] =
                                (uint8_t)((c ? 27 : 0) + sig);
                        }
                }
    qw_tables_built = 1;
}

static void qw_record_empty_tu(QwHevcDecoder *dec, int x, int y, int log2, int cidx)
{
    int16_t dummy[1] = { 0 };
    int dpos[1] = { 0 };
    if (!dec->recon) return;
    qwhevc_recon_tu_int((struct QwHevcRecon *)dec->recon, x, y, log2, cidx, dec->cu_qp,
                        dummy, dpos, 0);
}

static void decode_residual(QwHevcDecoder *dec, int x0, int y0, int log2_size,
                            int c_idx, int mode)
{
    int enc_size = 1 << log2_size;
    int sb_log2 = log2_size - 2;
    int prefix_x;
    int prefix_y;
    int last_x;
    int last_y;
    int scan_idx;
    int last_scan_pos;
    int last_sub_block;
    int i;
    uint8_t csbf_neighbors[8][8];
    int16_t values[1024];
    int positions[1024];
    int total = 0;
    int c1 = 1;
    int qw_dbg = 0;
    int qw_nsign = 0;
    int qw_nesc = 0;
    memset(values, 0, sizeof(values));

    qw_build_tables();
    qw_dbg = getenv("QW_RTRACE") &&
             ((x0 == 256 && y0 == 48 && c_idx == 0) ||
              (x0 == 336 && y0 == 16 && c_idx == 1) ||
              (x0 == 568 && y0 == 32 && c_idx == 1));
    if (qw_dbg) fprintf(stderr, "QTU start bin=%ld r=%u v=%u bn=%d pos=%zu\n",
                        qwhevc_cabac_bin_count(), dec->cab.range, dec->cab.value,
                        dec->cab.bits_needed, dec->cab.pos);
    if (dec->pps->transform_skip_enabled &&
        log2_size <= (int)dec->pps->log2_max_transform_skip_size) {
        qwhevc_cabac_set_tag("tsk");
        (void)qwhevc_cabac_bin(&dec->cab, &dec->ctx.transform_skip[c_idx ? 1 : 0]);
    }
    syn("last_sig");
    qwhevc_cabac_set_tag("ls");
    if (getenv("QW_RSYN") && x0 == 256 && y0 == 48 && c_idx == 1)
        fprintf(stderr, "TUDBG start bin=%ld r=%u v=%u bn=%d pos=%zu\n",
                qwhevc_cabac_bin_count(), dec->cab.range, dec->cab.value,
                dec->cab.bits_needed, dec->cab.pos);
    prefix_x = decode_last_sig_prefix(dec, log2_size, c_idx, dec->ctx.last_sig_x);
    prefix_y = decode_last_sig_prefix(dec, log2_size, c_idx, dec->ctx.last_sig_y);
    if (prefix_x > 3) {
        int n = (prefix_x >> 1) - 1;
        last_x = ((2 + (prefix_x & 1)) << n) + qwhevc_cabac_fl_bypass(&dec->cab, n);
    } else last_x = prefix_x;
    if (prefix_y > 3) {
        int n = (prefix_y >> 1) - 1;
        last_y = ((2 + (prefix_y & 1)) << n) + qwhevc_cabac_fl_bypass(&dec->cab, n);
    } else last_y = prefix_y;

    scan_idx = intra_scan_idx(log2_size, c_idx, mode);
    if (qw_dbg)
        fprintf(stderr, "QSCAN2 x0=%d y0=%d log2=%d cIdx=%d mode=%d scan=%d\n", x0, y0,
                log2_size, c_idx, mode, scan_idx);
    if (scan_idx == 2) {
        int t = last_x; last_x = last_y; last_y = t;
    }
    if (getenv("QW_LS") && x0 < 1280 && y0 < 64)
        fprintf(stderr, "LS %d %d %d cIdx=%d lastX=%d lastY=%d\n", x0, y0, log2_size,
                c_idx, last_x, last_y);
    last_sub_block = qw_sbscan_index(sb_log2, scan_idx, last_x >> 2, last_y >> 2);
    last_scan_pos = 0;
    {
        int p;
        for (p = 0; p < 16; ++p)
            if (qw_sbscan[2][scan_idx][p][0] == (last_x & 3) &&
                qw_sbscan[2][scan_idx][p][1] == (last_y & 3))
                last_scan_pos = p;
    }
    memset(csbf_neighbors, 0, sizeof(csbf_neighbors));

    for (i = last_sub_block; i >= 0; --i) {
        int sx = qw_sbscan[sb_log2 > 0 ? sb_log2 : 0][scan_idx][i][0];
        int sy = qw_sbscan[sb_log2 > 0 ? sb_log2 : 0][scan_idx][i][1];
        int x_base;
        int y_base;
        int coded = 0;
        int infer_dc = 0;
        int n_coeff = 0;
        int val[16];
        int ps[16];
        int hmax[16];
        int sign[16];
        int last_coeff;
        int prev_csbf;
        const uint8_t *sig_map;
        int n;

        if (sb_log2 == 0) { sx = 0; sy = 0; }
        x_base = sx << 2;
        y_base = sy << 2;

        if (i < last_sub_block && i > 0) {
            int csbf_ctx;
            syn("csbf");
            qwhevc_cabac_set_tag("csbf");
            csbf_ctx = ((csbf_neighbors[sx][sy] & 1) | (csbf_neighbors[sx][sy] >> 1));
            if (c_idx) csbf_ctx += 2;
            coded = qwhevc_cabac_bin(&dec->cab, &dec->ctx.csbf[csbf_ctx]);
            infer_dc = 1;
        } else {
            coded = 1;
        }
        if (coded) {
            if (sx > 0) csbf_neighbors[sx - 1][sy] |= 1;
            if (sy > 0) csbf_neighbors[sx][sy - 1] |= 2;
        }
        if (!coded) continue;

        if (qw_dbg) fprintf(stderr, "QSB i=%d sx=%d sy=%d coded=%d last=%d bin=%ld\n",
                            i, sx, sy, coded,
                            (i == last_sub_block) ? last_scan_pos : 15,
                            qwhevc_cabac_bin_count());
        prev_csbf = csbf_neighbors[sx][sy];
        sig_map = qw_sigctx[log2_size - 2][c_idx ? 1 : 0][scan_idx ? 1 : 0][prev_csbf];

        last_coeff = (i == last_sub_block) ? last_scan_pos - 1 : 15;
        if (i == last_sub_block) {
            val[n_coeff] = 1;
            ps[n_coeff] = last_scan_pos;
            hmax[n_coeff] = 1;
            n_coeff++;
        }
        for (n = last_coeff; n > 0; --n) {
            int sub_x = qw_sbscan[2][scan_idx][n][0];
            int sub_y = qw_sbscan[2][scan_idx][n][1];
            int xc = x_base + sub_x;
            int yc = y_base + sub_y;
            int ctx = sig_map[xc + (yc << log2_size)];
            int sig;
            syn("sig");
            qwhevc_cabac_set_tag("sig");
            if (getenv("QW_SIGLOG"))
                fprintf(stderr, "QSL idx=%ld ctx=%d state=%d mps=%d\n",
                        qwhevc_cabac_bin_count(), ctx,
                        dec->ctx.sig_coeff[ctx] >> 1, dec->ctx.sig_coeff[ctx] & 1);
            sig = qwhevc_cabac_bin(&dec->cab, &dec->ctx.sig_coeff[ctx]);
            if (qw_dbg) fprintf(stderr, "QPOS n=%d x=%d y=%d ctx=%d bit=%d\n", n, xc, yc, ctx, sig);
            if (sig) {
                val[n_coeff] = 1;
                ps[n_coeff] = n;
                hmax[n_coeff] = 1;
                n_coeff++;
                infer_dc = 0;
            }
        }
        if (last_coeff >= 0) {
            if (!infer_dc) {
                int ctx = sig_map[x_base + (y_base << log2_size)];
                int sig;
                syn("sig_dc");
                qwhevc_cabac_set_tag("sig");
                if (getenv("QW_SIGLOG"))
                    fprintf(stderr, "QSL idx=%ld ctx=%d state=%d mps=%d\n",
                            qwhevc_cabac_bin_count(), ctx,
                            dec->ctx.sig_coeff[ctx] >> 1, dec->ctx.sig_coeff[ctx] & 1);
                sig = qwhevc_cabac_bin(&dec->cab, &dec->ctx.sig_coeff[ctx]);
                if (qw_dbg) fprintf(stderr, "QDC ctx=%d bit=%d\n", ctx, sig);
                if (sig) {
                    val[n_coeff] = 1;
                    ps[n_coeff] = 0;
                    hmax[n_coeff] = 1;
                    n_coeff++;
                }
            } else {
                val[n_coeff] = 1;
                ps[n_coeff] = 0;
                hmax[n_coeff] = 1;
                n_coeff++;
            }
        }
        if (n_coeff) {
            int ctx_set = (i == 0 || c_idx > 0) ? 0 : 2;
            int g1c = 1;
            int last_flag = 0;
            int new_last = -1;
            int n_g1 = n_coeff < 8 ? n_coeff : 8;
            int c;
            if (c1 == 0) ctx_set++;
            c1 = 1;
            for (c = 0; c < n_g1; ++c) {
                int gi;
                int bit;
                if (c == 0) g1c = 1;
                else if (g1c > 0) {
                    if (last_flag == 1) g1c = 0;
                    else g1c++;
                }
                if (g1c > 3) g1c = 3;
                gi = ctx_set * 4 + g1c + (c_idx ? 16 : 0);
                syn("g1");
                qwhevc_cabac_set_tag("g1");
                if (qw_dbg) fprintf(stderr, "QG1 pre ctx=%d g1c=%d state=%d mps=%d\n",
                                    gi, g1c, dec->ctx.greater1[gi] >> 1, dec->ctx.greater1[gi] & 1);
                if (getenv("QW_G1LOG"))
                    fprintf(stderr, "Q1 idx=%ld gi=%d g1c=%d\n",
                            qwhevc_cabac_bin_count(), gi, g1c);
                if (gi == 17 && getenv("QW_G17"))
                    fprintf(stderr, "QG17 pre idx=%ld g1c=%d state=%d mps=%d\n",
                            qwhevc_cabac_bin_count(), g1c,
                            dec->ctx.greater1[17] >> 1, dec->ctx.greater1[17] & 1);
                bit = qwhevc_cabac_bin(&dec->cab, &dec->ctx.greater1[gi]);
                if (gi == 17 && getenv("QW_G17"))
                    fprintf(stderr, "QG17 post bit=%d state=%d mps=%d\n", bit,
                            dec->ctx.greater1[17] >> 1, dec->ctx.greater1[17] & 1);
                if (qw_dbg) fprintf(stderr, "QG1 ctx=%d g1c=%d bit=%d\n", gi, g1c, bit);
                if (bit) {
                    val[c]++;
                    c1 = 0;
                    if (new_last == -1) new_last = c;
                } else {
                    hmax[c] = 0;
                }
                last_flag = bit;
            }
            if (new_last != -1) {
                int gi = ctx_set + (c_idx ? 4 : 0);
                int bit;
                syn("g2");
                qwhevc_cabac_set_tag("g2");
                bit = qwhevc_cabac_bin(&dec->cab, &dec->ctx.greater2[gi]);
                if (qw_dbg) fprintf(stderr, "QG2 ctx=%d bit=%d\n", gi, bit);
                val[new_last] += bit;
                hmax[new_last] = bit;
            }
            {
                int sign_hidden = 0;
                int sum_abs = 0;
                int rice = 0;
                if (dec->pps->sign_data_hiding_enabled && n_coeff > 1)
                    sign_hidden = (ps[0] - ps[n_coeff - 1] > 3);
                for (c = 0; c < n_coeff; ++c) {
                    if (c == n_coeff - 1 && sign_hidden) sign[c] = 0;
                    else {
                        qw_nsign++;
                        syn("sign");
                        qwhevc_cabac_set_tag("sign");
                        sign[c] = qwhevc_cabac_bypass(&dec->cab);
                    }
                }
                for (c = 0; c < n_coeff; ++c) {
                    int value = val[c];
                    int pos;
                    if (hmax[c]) {
                        int rem;
                        qw_nesc++;
                        rem = decode_abs_remaining(&dec->cab, rice);
                        if (qw_dbg) fprintf(stderr, "QREM c=%d base=%d rem=%d rice=%d\n",
                                            c, val[c], rem, rice);
                        value += rem;
                        if (value > (3 << rice) && rice < 4) rice++;
                    }
                    if (sign[c]) value = -value;
                    if (sign_hidden) {
                        sum_abs += value;
                        if (c == n_coeff - 1 && (sum_abs & 1)) value = -value;
                    }
                    pos = qw_sbscan[2][scan_idx][ps[c]][0] +
                          qw_sbscan[2][scan_idx][ps[c]][1] * 4;
                    pos = (x_base + (pos & 3)) + (y_base + (pos >> 2)) * enc_size;
                    if (pos < 1024) {
                        values[pos] = (int16_t)value;
                        if (total < 1024) positions[total++] = pos;
                    }
                }
            }
        }
    }
    if (getenv("QW_TSTAT") && x0 < 1280 && y0 < 64)
        fprintf(stderr, "TUC %d %d %d cIdx=%d n=%d sign=%d esc=%d\n", x0, y0,
                log2_size, c_idx, total, qw_nsign, qw_nesc);
    dec->num_coeffs = total;
    for (i = 0; i < total; ++i) dec->coeffs[i] = values[positions[i]];
    if (dec->recon)
        qwhevc_recon_tu_int((struct QwHevcRecon *)dec->recon, x0, y0, log2_size, c_idx,
                            dec->cu_qp, values, positions, total);
    if (dec->trace && x0 < 1280 && y0 < 854) {
        fprintf(stderr, "RC %d %d %d cIdx=%d n=%d vals=", x0, y0, log2_size, c_idx, total);
        for (i = 0; i < total; ++i)
            fprintf(stderr, "%s%d@%d", i ? "," : "", values[positions[i]], positions[i]);
        fprintf(stderr, "\n");
    }
}
static void decode_transform_tree(QwHevcDecoder *dec, int x0, int y0,
                                  int x_base, int y_base, int blk_idx,
                                  int log2_size, int trafo_depth, int max_depth,
                                  int intra_split, int parent_cb, int parent_cr);

static void qw_store_cu_qp(QwHevcDecoder *dec, int x, int y, int size)
{
    int bx, by;
    if (!dec->qpy_cu) return;
    for (by = y; by < y + size && by < (int)dec->sps->pic_height; by += 4)
        for (bx = x; bx < x + size && bx < (int)dec->sps->pic_width; bx += 4)
            dec->qpy_cu[(by / 4) * dec->qpy_stride + bx / 4] = (uint8_t)dec->cu_qp;
}

static void decode_cu(QwHevcDecoder *dec, int x, int y, int log2_size)
{
    int size = 1 << log2_size;
    dec->cur_cu_log2 = log2_size;
    qw_store_cu_qp(dec, x, y, size);
    int part_mode = 0;
    int pb_offset;
    int num_pb;
    int pb;
    int i, j;
    int local_modes[4] = { 0, 0, 0, 0 };
    if (dec->pps->transquant_bypass_enabled)
        (void)qwhevc_cabac_bin(&dec->cab, &dec->ctx.transquant_bypass);
    if (log2_size == (int)dec->sps->log2_min_cb_size) {
        syn("part");
        int bit = qwhevc_cabac_bin(&dec->cab, &dec->ctx.part_mode);
        part_mode = bit ? 0 : 3; /* 0 = 2Nx2N, 3 = NxN */
    }
    if (part_mode == 0 && dec->sps->pcm_enabled &&
        log2_size >= (int)dec->sps->log2_min_ipcm_cb_size &&
        log2_size <= (int)dec->sps->log2_max_ipcm_cb_size) {
        syn("pcm");
        qwhevc_cabac_set_tag("pcm");
        if (qwhevc_cabac_term(&dec->cab)) {
            dec->cab.error = 1;
            return;
        }
    }
    pb_offset = part_mode == 3 ? size / 2 : size;
    num_pb = part_mode == 3 ? 4 : 1;
    pb = 0;
    {
        int prev_flags[4] = { 0, 0, 0, 0 };
        int n_pb_actual = 0;
        for (j = 0; j < size; j += pb_offset) {
            for (i = 0; i < size; i += pb_offset) {
                syn("prev");
                prev_flags[n_pb_actual++] =
                    qwhevc_cabac_bin(&dec->cab, &dec->ctx.prev_intra);
            }
        }
        pb = 0;
        for (j = 0; j < size; j += pb_offset) {
            for (i = 0; i < size; i += pb_offset) {
                int prev = prev_flags[pb];
                int mpm = -1;
                int rem = -1;
                if (prev) {
                    syn("mpm");
                    mpm = decode_tu_bypass(&dec->cab, 2);
                } else {
                    syn("rem");
                    rem = decode_fl_bypass(&dec->cab, 5);
                }
                {
                    int cand[3];
                    int mode;
                    fill_candidates(dec, x + i, y + j, cand);
                    if (prev)
                        mode = cand[mpm >= 0 ? mpm : 0];
                    else
                        mode = map_rem_mode(rem, cand);
                    store_intra_mode(dec, x + i, y + j, pb_offset, mode);
                    if (pb < 4) local_modes[pb] = mode;
                }
                if (dec->trace && x < 512 && y < 64)
                    fprintf(stderr, "PB %d %d prev=%d mpm=%d rem=%d\n", x + i,
                            y + j, prev, mpm, rem);
                pb++;
            }
        }
    }
    if (dec->sps->chroma_format_idc != 0) {
        int prefix;
        int mode;
        int luma_mode;
        int cmode;
        syn("chroma");
        if (getenv("QW_RSYN"))
            fprintf(stderr, "QCHROMA pre r=%u v=%u bn=%d state=%d mps=%d\n",
                    dec->cab.range, dec->cab.value, dec->cab.bits_needed,
                    dec->ctx.intra_chroma >> 1, dec->ctx.intra_chroma & 1);
        prefix = qwhevc_cabac_bin(&dec->cab, &dec->ctx.intra_chroma);
        if (getenv("QW_RSYN"))
            fprintf(stderr, "QCHROMA prefix=%d\n", prefix);
        mode = prefix ? decode_fl_bypass(&dec->cab, 2) : 4;
        luma_mode = load_intra_mode(dec, x, y);
        switch (mode) {
        case 0: cmode = (luma_mode == 0) ? 34 : 0; break;
        case 1: cmode = (luma_mode == 26) ? 34 : 26; break;
        case 2: cmode = (luma_mode == 10) ? 34 : 10; break;
        case 3: cmode = (luma_mode == 1) ? 34 : 1; break;
        default: cmode = luma_mode; break;
        }
        {
            int qy, qx;
            for (qy = y; qy < y + size && qy < (int)dec->sps->pic_height; qy += 4)
                for (qx = x; qx < x + size && qx < (int)dec->sps->pic_width; qx += 4)
                    dec->chroma_mode[(qy >> 2) * dec->mode_stride + (qx >> 2)] = (uint8_t)cmode;
        }
        if (dec->trace && x < 128 && y < 64)
            fprintf(stderr, "CH %d %d mode=%d cmode=%d\n", x, y, mode, cmode);
    }
    if (dec->recon)
        qwhevc_recon_cu((QwHevcRecon *)dec->recon, x, y, log2_size, part_mode, local_modes,
                        num_pb, dec->chroma_mode[(y >> 2) * dec->mode_stride + (x >> 2)]);
    if (dec->trace && x < 1280 && y < 64)
        fprintf(stderr, "CU %d %d %d part=%d luma=%d chroma=%d bin=%ld\n", x, y, log2_size,
                part_mode, load_intra_mode(dec, x, y),
                dec->chroma_mode[(y >> 2) * dec->mode_stride + (x >> 2)],
                qwhevc_cabac_bin_count());
    decode_transform_tree(dec, x, y, x, y, 0, log2_size, 0,
                          (int)dec->sps->max_transform_hierarchy_depth_intra +
                              (part_mode == 3 ? 1 : 0),
                          part_mode == 3, 1, 1);
    (void)num_pb;
}



static int decode_last_sig_prefix(QwHevcDecoder *dec, int log2_size, int c_idx,
                                  uint8_t *ctx_base)
{
    int c_max = (log2_size << 1) - 1;
    int ctx_offset;
    int ctx_shift;
    int bin_idx;
    int value = c_max;
    if (c_idx == 0) {
        ctx_offset = 3 * (log2_size - 2) + ((log2_size - 1) >> 2);
        ctx_shift = (log2_size + 1) >> 2;
    } else {
        ctx_offset = 15;
        ctx_shift = log2_size - 2;
    }
    for (bin_idx = 0; bin_idx < c_max; ++bin_idx) {
        int bit;
        syn("last_sig");
        qwhevc_cabac_set_tag("ls");
        if (getenv("QW_RSYN"))
            fprintf(stderr, "QLS pre off=%d inc=%d state=%d mps=%d\n", ctx_offset,
                    bin_idx >> ctx_shift,
                    ctx_base[ctx_offset + (bin_idx >> ctx_shift)] >> 1,
                    ctx_base[ctx_offset + (bin_idx >> ctx_shift)] & 1);
        bit = qwhevc_cabac_bin(&dec->cab,
                               &ctx_base[ctx_offset + (bin_idx >> ctx_shift)]);
        if (getenv("QW_RSYN"))
            fprintf(stderr, "QLS off=%d inc=%d bit=%d\n", ctx_offset,
                    bin_idx >> ctx_shift, bit);
        if (!bit) {
            value = bin_idx;
            break;
        }
    }
    return value;
}


static void decode_transform_tree(QwHevcDecoder *dec, int x0, int y0,
                                  int x_base, int y_base, int blk_idx,
                                  int log2_size, int trafo_depth, int max_depth,
                                  int intra_split, int parent_cb, int parent_cr)
{
    int split = 0;
    int cbf_cb = -1;
    int cbf_cr = -1;
    int cbf_luma = 1;
    int chroma = (int)dec->sps->chroma_format_idc;
    if (log2_size <= (int)dec->sps->log2_max_tb_size &&
        log2_size > (int)dec->sps->log2_min_tb_size &&
        trafo_depth < max_depth && !(intra_split && trafo_depth == 0)) {
        syn("split_tx");
        split = qwhevc_cabac_bin(&dec->cab, &dec->ctx.split_tx[5 - log2_size]);
    } else {
        split = (log2_size > (int)dec->sps->log2_max_tb_size ||
                 (intra_split && trafo_depth == 0)) ? 1 : 0;
    }
    if ((log2_size > 2 && chroma != 0) || chroma == 3) {
        if (parent_cb) {
            syn("cbf_cb");
            qwhevc_cabac_set_tag("cbc");
            cbf_cb = qwhevc_cabac_bin(&dec->cab, &dec->ctx.cbf_chroma[trafo_depth & 3]);
        }
        if (parent_cr) {
            syn("cbf_cr");
            qwhevc_cabac_set_tag("cbc");
            cbf_cr = qwhevc_cabac_bin(&dec->cab, &dec->ctx.cbf_chroma[trafo_depth & 3]);
        }
    }
    if (cbf_cb < 0) cbf_cb = (trafo_depth > 0 && log2_size == 2) ? parent_cb : 0;
    if (cbf_cr < 0) cbf_cr = (trafo_depth > 0 && log2_size == 2) ? parent_cr : 0;
    if (split) {
        int half = 1 << (log2_size - 1);
        decode_transform_tree(dec, x0, y0, x0, y0, 0, log2_size - 1, trafo_depth + 1, max_depth, intra_split, cbf_cb, cbf_cr);
        decode_transform_tree(dec, x0 + half, y0, x0, y0, 1, log2_size - 1, trafo_depth + 1, max_depth, intra_split, cbf_cb, cbf_cr);
        decode_transform_tree(dec, x0, y0 + half, x0, y0, 2, log2_size - 1, trafo_depth + 1, max_depth, intra_split, cbf_cb, cbf_cr);
        decode_transform_tree(dec, x0 + half, y0 + half, x0, y0, 3, log2_size - 1, trafo_depth + 1, max_depth, intra_split, cbf_cb, cbf_cr);
    } else {
        /* All TUs here are intra (HEVC: PredMode==INTRA always codes cbf_luma). */
        if (1) {
            syn("cbf_luma");
            qwhevc_cabac_set_tag("cbl");
            cbf_luma = qwhevc_cabac_bin(&dec->cab, &dec->ctx.cbf_luma[trafo_depth == 0 ? 1 : 0]);
        }
        if (dec->trace && x0 < 128 && y0 < 64)
            fprintf(stderr, "TT %d %d %d split=%d cb=%d cr=%d luma=%d bin=%ld\n", x0, y0,
                    log2_size, split, cbf_cb, cbf_cr, cbf_luma,
                    qwhevc_cabac_bin_count());
        if (getenv("QW_QPD_LUMA_ONLY") ? cbf_luma : (cbf_luma || cbf_cb || cbf_cr)) {
            int qw_first = dec->cu_qp_delta_coded == 0;
            decode_cu_qp_delta(dec);
            (void)qw_first;
            if (dec->qpy_cu) {
                int bx, by;
                int ts = 1 << (dec->cur_cu_log2 ? dec->cur_cu_log2 : log2_size);
                int cux = x0 & ~(ts - 1), cuy = y0 & ~(ts - 1);
                for (by = cuy; by < cuy + ts && by < (int)dec->sps->pic_height; by += 4)
                    for (bx = cux; bx < cux + ts && bx < (int)dec->sps->pic_width; bx += 4)
                        dec->qpy_cu[(by / 4) * dec->qpy_stride + bx / 4] = (uint8_t)dec->cu_qp;
            }
        }
        if (cbf_luma)
            decode_residual(dec, x0, y0, log2_size, 0, load_intra_mode(dec, x0, y0));
        else if (dec->recon) {
            int16_t dummy[1] = { 0 };
            int dpos[1] = { 0 };
            qwhevc_recon_tu_int((struct QwHevcRecon *)dec->recon, x0, y0, log2_size, 0,
                                dec->cu_qp, dummy, dpos, 0);
        }
        if (log2_size > 2 || dec->sps->chroma_format_idc == 3) {
            int cmode = 14;
            int lumac = x0;
            int lumay = y0;
            if (lumac < (int)dec->sps->pic_width && lumay < (int)dec->sps->pic_height)
                cmode = dec->chroma_mode[(lumay >> 2) * dec->mode_stride + (lumac >> 2)];
            if (cbf_cb)
                decode_residual(dec, lumac, lumay, log2_size - 1, 1, cmode);
            else
                qw_record_empty_tu(dec, lumac, lumay, log2_size - 1, 1);
            if (cbf_cr)
                decode_residual(dec, lumac, lumay, log2_size - 1, 2, cmode);
            else
                qw_record_empty_tu(dec, lumac, lumay, log2_size - 1, 2);
        } else if (blk_idx == 3) {
            int cmode = 14;
            int lumac = x_base;
            int lumay = y_base;
            if (lumac < (int)dec->sps->pic_width && lumay < (int)dec->sps->pic_height)
                cmode = dec->chroma_mode[(lumay >> 2) * dec->mode_stride + (lumac >> 2)];
            if (cbf_cb) decode_residual(dec, lumac, lumay, log2_size, 1, cmode);
            else qw_record_empty_tu(dec, lumac, lumay, log2_size, 1);
            if (cbf_cr) decode_residual(dec, lumac, lumay, log2_size, 2, cmode);
            else qw_record_empty_tu(dec, lumac, lumay, log2_size, 2);
        }
    }
}

static void decode_quadtree(QwHevcDecoder *dec, int x, int y, int log2_size,
                            int depth)
{
    int size = 1 << log2_size;
    int split = 0;
    int split_ctx = -1;
    int qw_cond_l = 0;
    int qw_cond_a = 0;
    if (log2_size == (int)(dec->sps->log2_ctb_size -
                           dec->pps->diff_cu_qp_delta_depth)) {
        int qg_mask = size - 1;
        int qgx = x & ~qg_mask;
        int qgy = y & ~qg_mask;
        int ctb_mask = (1 << dec->sps->log2_ctb_size) - 1;
        int first_row, pred, qa, qb;
        dec->cu_qp_delta_coded = 0;
        dec->qg_x = qgx;
        dec->qg_y = qgy;
        first_row = (qgx == 0) && ((qgy & ctb_mask) == 0);
        pred = (first_row && dec->pps->entropy_coding_sync_enabled) ? dec->slice_qp
                                                                   : dec->last_qpy;
        qa = pred;
        qb = pred;
        if (0 && dec->qpy_cu) {
            int bx, by;
            int qv = pred % 52;
            for (by = qgy; by < qgy + (1 << log2_size) && by < (int)dec->sps->pic_height; by += 4)
                for (bx = qgx; bx < qgx + (1 << log2_size) && bx < (int)dec->sps->pic_width; bx += 4)
                    dec->qpy_cu[(by / 4) * dec->qpy_stride + bx / 4] = (uint8_t)qv;
        }
        if (dec->qpy_cu && qgx >= 4) {
            if (((qgx - 4) >> dec->sps->log2_ctb_size) == (qgx >> dec->sps->log2_ctb_size))
                qa = dec->qpy_cu[(qgy / 4) * dec->qpy_stride + (qgx - 4) / 4];
        }
        if (dec->qpy_cu && qgy >= 4) {
            if (((qgy - 4) >> dec->sps->log2_ctb_size) == (qgy >> dec->sps->log2_ctb_size))
                qb = dec->qpy_cu[((qgy - 4) / 4) * dec->qpy_stride + qgx / 4];
        }

        dec->qg_pred = (qa + qb + 1) >> 1;
        if (getenv("QW_GWDBG") && qgy == 128)
            fprintf(stderr, "GWDBG entry x=%d pred=%d last=%d\n", qgx, dec->qg_pred, dec->last_qpy);
        if (getenv("QW_QGDBG") && qgy == 128)
            fprintf(stderr, "QGDBG x=%d y=%d first=%d last=%d qa=%d qb=%d pred=%d diff=%d wpp=%d\n",
                    qgx, qgy, first_row, dec->last_qpy, qa, qb, dec->qg_pred,
                    (int)dec->pps->diff_cu_qp_delta_depth,
                    (int)dec->pps->entropy_coding_sync_enabled);
        dec->cu_qp = dec->qg_pred % 52;
        if (dec->qp_grid)
            dec->qp_grid[(qgy / 32) * dec->qp_stride + qgx / 32] = (uint8_t)dec->cu_qp;
        dec->last_qpy = dec->cu_qp;
    }
    if (x + size <= (int)dec->sps->pic_width &&
        y + size <= (int)dec->sps->pic_height &&
        log2_size > (int)dec->sps->log2_min_cb_size) {
        int cond_l = 0;
        int cond_a = 0;
        int avail_l = x > 0;
        int avail_a = y > 0;
        if (avail_l && get_ct_depth(dec, x - 1, y) > depth) cond_l = 1;
        if (avail_a && get_ct_depth(dec, x, y - 1) > depth) cond_a = 1;
        qw_cond_l = cond_l;
        qw_cond_a = cond_a;
        split_ctx = cond_l + cond_a;
        syn("split");
        qwhevc_cabac_set_tag("split");
        if (getenv("QW_SPLITDBG") && x == 544 && y == 48)
            fprintf(stderr, "QSPL pre idx=%ld ctx=%d state=%d mps=%d\n",
                    qwhevc_cabac_bin_count(), split_ctx,
                    dec->ctx.split_cu[split_ctx] >> 1, dec->ctx.split_cu[split_ctx] & 1);
        split = qwhevc_cabac_bin(&dec->cab, &dec->ctx.split_cu[split_ctx]);
        if (getenv("QW_SPLITDBG") && x == 544 && y == 48)
            fprintf(stderr, "QSPL post bit=%d state=%d mps=%d\n", split,
                    dec->ctx.split_cu[split_ctx] >> 1, dec->ctx.split_cu[split_ctx] & 1);
    } else if (log2_size > (int)dec->sps->log2_min_cb_size) {
        split = 1;
    }
    if (dec->trace && x < 1280 && y < 64)
        fprintf(stderr, "QSPLIT %d %d ctDepth=%d condL=%d condA=%d ctx=%d split=%d\n", x, y,
                depth, qw_cond_l, qw_cond_a, split_ctx, split);
    if (split) {
        int half = size / 2;
        decode_quadtree(dec, x, y, log2_size - 1, depth + 1);
        if (x + half < (int)dec->sps->pic_width)
            decode_quadtree(dec, x + half, y, log2_size - 1, depth + 1);
        if (y + half < (int)dec->sps->pic_height)
            decode_quadtree(dec, x, y + half, log2_size - 1, depth + 1);
        if (x + half < (int)dec->sps->pic_width &&
            y + half < (int)dec->sps->pic_height)
            decode_quadtree(dec, x + half, y + half, log2_size - 1, depth + 1);
    } else {
        set_ct_depth(dec, x, y, log2_size, depth);
        decode_cu(dec, x, y, log2_size);
    }
}

void qwhevc_decoder_start_substream(QwHevcDecoder *dec, const uint8_t *data,
                                    size_t size, const QwHevcContexts *ctx_in)
{
    qwhevc_cabac_init(&dec->cab, data, size);
    if (ctx_in) dec->ctx = *ctx_in;
    dec->cu_qp_delta_coded = 0;
    dec->cu_qp = dec->slice_qp;
    dec->last_qpy = dec->slice_qp;
    dec->end_of_slice = 0;
}

int qwhevc_decode_ctu(QwHevcDecoder *dec, int ctb_x, int ctb_y)
{
    int x = ctb_x << dec->sps->log2_ctb_size;
    int y = ctb_y << dec->sps->log2_ctb_size;
    if (!dec || !dec->sps) return 0;
    decode_sao(dec, ctb_x, ctb_y);
    decode_quadtree(dec, x, y, (int)dec->sps->log2_ctb_size, 0);
    /* end_of_slice_segment_flag is coded after every CTU. */
    syn("eos");
    qwhevc_cabac_set_tag("eos");
    dec->end_of_slice = qwhevc_cabac_term(&dec->cab);
    return !dec->cab.error;
}
