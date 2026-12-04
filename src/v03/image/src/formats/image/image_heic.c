/* HEIC (HEVC intra) decoding through the first-party HEVC decoder. */
#include "image_internal.h"

#include <stdlib.h>
#include <string.h>

#include "heif_item.h"
#include "hevc_decoder.h"
#include "hevc_decode.h"
#include "hevc_recon.h"

static int heic_unsupported(QwBasePageImage *page)
{
    if (page) memset(page, 0, sizeof(*page));
    return QW_STATUS_ERR_UNSUPPORTED;
}

static int heic_headers(const uint8_t *cfg, size_t cfg_size, uint8_t *rbsp, size_t cap,
                        QwHevcSps *sps, QwHevcPps *pps)
{
    size_t off = 23;
    unsigned i;
    int have_sps = 0, have_pps = 0;
    if (!cfg || cfg_size <= 23) return 0;
    for (i = 0; i < cfg[22] && off + 3 <= cfg_size; ++i) {
        unsigned type = cfg[off] & 0x3f;
        unsigned count, k;
        off++;
        if (off + 2 > cfg_size) break;
        count = ((unsigned)cfg[off] << 8) | cfg[off + 1];
        off += 2;
        for (k = 0; k < count && off + 2 <= cfg_size; ++k) {
            unsigned len = ((unsigned)cfg[off] << 8) | cfg[off + 1];
            size_t n;
            off += 2;
            if (off + len > cfg_size) break;
            n = qwhevc_nal_to_rbsp(cfg + off, len, rbsp, cap);
            if (type == 33 && n > 2) have_sps = qwhevc_parse_sps(rbsp + 2, n - 2, sps);
            if (type == 34 && n > 2) have_pps = qwhevc_parse_pps(rbsp + 2, n - 2, pps);
            off += len;
        }
    }
    return have_sps && have_pps;
}


static int heic_sao_sign(int v)
{
    return (v > 0) - (v < 0);
}

/* Apply HEVC SAO (band offset / edge offset) to the reconstructed planes. */
static void heic_sao_apply(const QwHevcSps *sps, QwHevcDecoder *dec)
{
    int ctb = 1 << (int)sps->log2_ctb_size;
    int ctx = ((int)sps->pic_width + ctb - 1) / ctb;
    int cty = ((int)sps->pic_height + ctb - 1) / ctb;
    int bit_depth = (int)sps->bit_depth_luma;
    int bandShift = bit_depth - 5;
    int c;
    if (!dec->sao_map || dec->sao_stride <= 0) return;
    for (c = 0; c < 3; ++c) {
        const uint8_t *in = qwhevc_recon_plane((const QwHevcRecon *)dec->recon, c);
        int cw = qwhevc_recon_width((const QwHevcRecon *)dec->recon, c);
        int ch = qwhevc_recon_height((const QwHevcRecon *)dec->recon, c);
        int subx = c ? (int)(sps->pic_width > 0 && sps->chroma_format_idc == 1) : 0;
        int suby = c ? (int)(sps->pic_height > 0 && sps->chroma_format_idc == 1) : 0;
        uint8_t *out;
        int cx, cy;
        if (!in || cw <= 0 || ch <= 0) continue;
        out = (uint8_t *)malloc((size_t)cw * (size_t)ch);
        if (!out) continue;
        memcpy(out, in, (size_t)cw * (size_t)ch);
        for (cy = 0; cy < cty; ++cy) {
            for (cx = 0; cx < ctx; ++cx) {
                const QwHevcSaoInfo *sao = &dec->sao_map[(size_t)cy * dec->sao_stride + cx];
                int type = (int)sao->type_idx[c];
                int x0, y0, x1, y1, x, y;
                if (type == 0) continue;
                x0 = (cx * ctb) >> subx;
                y0 = (cy * ctb) >> suby;
                x1 = ((cx + 1) * ctb) >> subx;
                y1 = ((cy + 1) * ctb) >> suby;
                if (x0 < 0) x0 = 0;
                if (y0 < 0) y0 = 0;
                if (x1 > cw) x1 = cw;
                if (y1 > ch) y1 = ch;
                if (type == 1) {
                    int band = (int)sao->band_position[c];
                    for (y = y0; y < y1; ++y) {
                        for (x = x0; x < x1; ++x) {
                            int v = in[(size_t)y * cw + x];
                            int b = v >> bandShift;
                            int d = (b - band) & 31;
                            if (d < 4) {
                                int nv = v + sao->offset[c][d];
                                out[(size_t)y * cw + x] = (uint8_t)(nv < 0 ? 0 : (nv > 255 ? 255 : nv));
                            }
                        }
                    }
                } else {
                    static const int dx1[4] = { -1, 0, -1, 1 };
                    static const int dy1[4] = { 0, -1, -1, -1 };
                    static const int dx2[4] = { 1, 0, 1, -1 };
                    static const int dy2[4] = { 0, 1, 1, 1 };
                    int cls = sao->eo_class[c] & 3;
                    int offs[4];
                    int k;
                    for (k = 0; k < 4; ++k) offs[k] = sao->offset[c][k];
                    for (y = y0; y < y1; ++y) {
                        for (x = x0; x < x1; ++x) {
                            int sx1 = x + dx1[cls], sy1 = y + dy1[cls];
                            int sx2 = x + dx2[cls], sy2 = y + dy2[cls];
                            int v, idx, nv;
                            if (sx1 < 0 || sy1 < 0 || sx1 >= cw || sy1 >= ch)
                                continue;
                            if (sx2 < 0 || sy2 < 0 || sx2 >= cw || sy2 >= ch)
                                continue;
                            v = in[(size_t)y * cw + x];
                            idx = heic_sao_sign(v - in[(size_t)sy1 * cw + sx1]) +
                                  heic_sao_sign(v - in[(size_t)sy2 * cw + sx2]);
                            if (idx == 0) continue;
                            nv = v + (idx > 0 ? offs[idx + 1] : offs[idx + 2]);
                            out[(size_t)y * cw + x] = (uint8_t)(nv < 0 ? 0 : (nv > 255 ? 255 : nv));
                        }
                    }
                }
            }
        }
        memcpy((void *)in, out, (size_t)cw * (size_t)ch);
        free(out);
    }
}

static uint8_t *heic_picture_to_rgb(const QwHevcSps *sps, const QwHevcDecoder *dec)
{
    const QwHevcRecon *recon = (const QwHevcRecon *)dec->recon;
    const uint8_t *yp = qwhevc_recon_plane(recon, 0);
    const uint8_t *cbp = qwhevc_recon_plane(recon, 1);
    const uint8_t *crp = qwhevc_recon_plane(recon, 2);
    int w = (int)(sps->width ? sps->width : sps->pic_width);
    int h = (int)(sps->height ? sps->height : sps->pic_height);
    int pw = (int)sps->pic_width;
    int cw = (w + 1) / 2;
    int x, y;
    uint8_t *rgb;
    if (!yp || !cbp || !crp || w <= 0 || h <= 0) return NULL;
    rgb = (uint8_t *)malloc((size_t)w * (size_t)h * 3);
    if (!rgb) return NULL;
    {
        /* swscale's raw limited-range 4:2:0 path (BT.601), reverse-engineered
         * via probes: 16.16 coefficients with separate truncation and nearest
         * chroma. */
        const int cy = 76310;
        const int crv = 104593;
        const int cbu = 132193;
        const int cgu = -25673;
        const int cgv = -53281;
        for (y = 0; y < h; ++y) {
            for (x = 0; x < w; ++x) {
                int yy = yp[y * pw + x] - 16;
                int uu = cbp[(y / 2) * cw + (x / 2)] - 128;
                int vv = crp[(y / 2) * cw + (x / 2)] - 128;
                int yl = (cy * yy) >> 16;
                int R = yl + ((crv * vv) >> 16);
                int G = yl + ((cgu * uu) >> 16) + ((cgv * vv) >> 16);
                int B = yl + ((cbu * uu) >> 16);
                uint8_t *d = rgb + ((size_t)y * w + x) * 3;
                d[0] = (uint8_t)(R < 0 ? 0 : (R > 255 ? 255 : R));
                d[1] = (uint8_t)(G < 0 ? 0 : (G > 255 ? 255 : G));
                d[2] = (uint8_t)(B < 0 ? 0 : (B > 255 ? 255 : B));
            }
        }
    }
    return rgb;
}

static int heic_decode_slice(const QwHevcSps *sps, const QwHevcPps *pps,
                             const QwHevcSliceHeader *sh, const uint8_t *body,
                             size_t body_size, uint8_t **out_rgb, uint32_t *out_w,
                             uint32_t *out_h)
{
    QwHevcDecoder dec;
    QwHevcContexts snap;
    int have_snap = 0;
    int ctbs_x, ctbs_y, row;
    memset(&dec, 0, sizeof(dec));
    memset(&snap, 0, sizeof(snap));
    qwhevc_decoder_init(&dec, sps, pps, body, body_size, 2,
                        pps->init_qp + sh->slice_qp_delta, sh->sao_luma, sh->sao_chroma);
    dec.recon = qwhevc_recon_create((int)sps->pic_width, (int)sps->pic_height);
    if (!dec.recon || dec.cab.error) {
        qwhevc_decoder_free(&dec);
        return 0;
    }
    qwhevc_recon_set_flags((QwHevcRecon *)dec.recon, (int)sps->strong_intra_smoothing_enabled);
    qwhevc_recon_set_chroma_qp((QwHevcRecon *)dec.recon,
                               (int)pps->cb_qp_offset + (int)sh->slice_cb_qp_offset,
                               (int)pps->cr_qp_offset + (int)sh->slice_cr_qp_offset);
    qwhevc_recon_set_db_chroma_qp((QwHevcRecon *)dec.recon,
                                  (int)pps->cb_qp_offset,
                                  (int)pps->cr_qp_offset);
    ctbs_x = ((int)sps->pic_width + (1 << sps->log2_ctb_size) - 1) >> sps->log2_ctb_size;
    ctbs_y = ((int)sps->pic_height + (1 << sps->log2_ctb_size) - 1) >> sps->log2_ctb_size;
    if (sh->num_entry_point_offsets == 0) {
        /* One substream covers every CTB of the slice. */
        qwhevc_decoder_start_substream(&dec, body, body_size, NULL);
        for (row = 0; row < ctbs_y && !dec.cab.error; ++row) {
            int cx;
            for (cx = 0; cx < ctbs_x; ++cx) {
                if (!qwhevc_decode_ctu(&dec, cx, row)) break;
            }
        }
    } else {
        for (row = 0; row < ctbs_y && !dec.cab.error; ++row) {
            size_t off = 0;
            size_t len;
            int cx;
            int j;
            for (j = 0; j < row; ++j) off += sh->entry_offset[j];
            len = row < (int)sh->num_entry_point_offsets ? sh->entry_offset[row]
                                                         : body_size - off;
            if (off >= body_size || off + len > body_size) break;
            qwhevc_decoder_start_substream(&dec, body + off, len,
                                           (row > 0 && have_snap) ? &snap : NULL);
            for (cx = 0; cx < ctbs_x; ++cx) {
                if (!qwhevc_decode_ctu(&dec, cx, row)) break;
                if (cx == 1 && row + 1 < ctbs_y) {
                    snap = dec.ctx;
                    have_snap = 1;
                }
            }
        }
    }
    if (!dec.cab.error && qwhevc_recon_finish((QwHevcRecon *)dec.recon)) {
        heic_sao_apply(sps, &dec);
        uint8_t *rgb = heic_picture_to_rgb(sps, &dec);
        if (rgb) {
            *out_rgb = rgb;
            *out_w = sps->width ? sps->width : sps->pic_width;
            *out_h = sps->height ? sps->height : sps->pic_height;
        }
        qwhevc_recon_destroy((QwHevcRecon *)dec.recon);
        qwhevc_decoder_free(&dec);
        return rgb != NULL;
    }
    qwhevc_recon_destroy((QwHevcRecon *)dec.recon);
    qwhevc_decoder_free(&dec);
    return 0;
}

int qwimage_heic_probe(const void *data, size_t size)
{
    QwHeifImageInfo info;
    if (!data || !size) return 0;
    return qwimage_heif_extract(data, size, qwimage_heif_fourcc("hvc1"), &info) != 0;
}

int qwimage_heic_decode_page(const void *data, size_t size, QwBasePageImage *out_page)
{
    QwHeifImageInfo info;
    QwHevcSps sps;
    QwHevcPps pps;
    QwHevcSliceHeader sh;
    uint8_t *rbsp;
    size_t cap;
    size_t off = 0;
    int ok = 0;
    uint8_t *rgb = NULL;
    uint32_t w = 0, h = 0;

    if (!data || !size || !out_page) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    memset(&info, 0, sizeof(info));
    memset(&sps, 0, sizeof(sps));
    memset(&pps, 0, sizeof(pps));
    if (!qwimage_heif_extract(data, size, qwimage_heif_fourcc("hvc1"), &info))
        return heic_unsupported(out_page);
    cap = info.payload_size + info.codec_config_size + 4096;
    rbsp = (uint8_t *)malloc(cap);
    if (!rbsp) return heic_unsupported(out_page);
    if (!heic_headers(info.codec_config, info.codec_config_size, rbsp, cap, &sps, &pps)) {
        free(rbsp);
        return heic_unsupported(out_page);
    }
    while (off + 4 <= info.payload_size) {
        const uint8_t *p = info.payload;
        unsigned len = ((unsigned)p[off] << 24) | ((unsigned)p[off + 1] << 16) |
                       ((unsigned)p[off + 2] << 8) | p[off + 3];
        unsigned type;
        size_t rb;
        size_t hdr_bytes;
        off += 4;
        if (!len || off + len > info.payload_size) break;
        type = (p[off] >> 1) & 0x3f;
        rb = qwhevc_nal_to_rbsp(p + off, len, rbsp, cap);
        off += len;
        if (type > 31) continue;
        if (rb <= 2 || !qwhevc_parse_slice_header(rbsp + 2, rb - 2, type, &sps, &pps, &sh))
            continue;
        if (sh.header_bits % 8) continue;
        hdr_bytes = sh.header_bits / 8;
        if (rb < 2 + hdr_bytes) continue;
        ok = heic_decode_slice(&sps, &pps, &sh, rbsp + 2 + hdr_bytes, rb - 2 - hdr_bytes,
                               &rgb, &w, &h);
        if (ok) break;
    }
    free(rbsp);
    if (!ok || !rgb) return heic_unsupported(out_page);
    if ((size_t)w * h * 3 > QW_HEIC_MAX_OUTPUT_BYTES) {
        free(rgb);
        return heic_unsupported(out_page);
    }
    out_page->data = rgb;
    out_page->size = (size_t)w * h * 3;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = w;
    out_page->height = h;
    return QW_STATUS_OK;
}
