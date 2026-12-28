/* Image streaming plan/session tests: PNG plan/session wiring, BMP direct
 * row seeking (24/32-bit, both row orders, row padding, sampling 1 and 2),
 * budget negatives, cancellation and explicit fallback diagnostics. */
#include <quirewise/image/pixels.h>
#include <quirewise/png/png.h>
#include <quirewise/tiff/tiff.h>
#include <quirewise/jpeg/jpeg.h>
#include <quirewise/deflate/deflate.h>

#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MemReader {
    const uint8_t *data;
    size_t size;
    size_t calls;
    size_t served;
    size_t cancel_after;
    int cancel;
} MemReader;

static QwStatus mem_read(void *user, uint64_t offset, uint8_t *dst,
                         size_t size, size_t *got)
{
    MemReader *r = (MemReader *)user;
    size_t want;
    *got = 0u;
    r->calls++;
    if (offset > r->size) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    want = r->size - (size_t)offset;
    if (want > size) {
        want = size;
    }
    memcpy(dst, r->data + (size_t)offset, want);
    *got = want;
    r->served += want;
    if (r->cancel_after != 0u && r->served >= r->cancel_after) {
        r->cancel = 1;
    }
    return QW_STATUS_OK;
}

static int mem_cancel(void *user)
{
    return ((MemReader *)user)->cancel;
}

static uint8_t pat_r(unsigned x, unsigned y)
{
    return (uint8_t)((x * 7u + y * 13u) & 0xffu);
}
static uint8_t pat_g(unsigned x, unsigned y)
{
    return (uint8_t)((x * 3u + y * 5u + 1u) & 0xffu);
}
static uint8_t pat_b(unsigned x, unsigned y)
{
    return (uint8_t)((x ^ y) & 0xffu);
}

static void request_init(QwImagePixelsStreamRequest *q)
{
    memset(q, 0, sizeof(*q));
    q->struct_size = sizeof(*q);
    q->frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    q->orientation = QWIMAGE_ORIENTATION_POLICY_RAW;
    q->sampling = QWIMAGE_SAMPLE_NEAREST;
}

/* --------------------------------------------------------- PNG fixtures --- */

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

typedef struct Buf {
    uint8_t *data;
    size_t size, cap;
    int failed;
} Buf;

static void buf_put(Buf *b, const void *data, size_t size)
{
    if (b->failed || b->size > b->cap || size > b->cap - b->size) {
        b->failed = 1;
        return;
    }
    memcpy(b->data + b->size, data, size);
    b->size += size;
}

static void buf_chunk(Buf *b, const char *type, const uint8_t *data,
                      size_t size)
{
    uint8_t *comb;
    uint32_t crc;
    uint8_t be[4];
    comb = (uint8_t *)malloc(size + 4u);
    if (comb == NULL) {
        b->failed = 1;
        return;
    }
    memcpy(comb, type, 4u);
    if (size > 0u) memcpy(comb + 4u, data, size);
    crc = qwdeflate_crc32(comb, size + 4u);
    free(comb);
    put_be32(be, (uint32_t)size);
    buf_put(b, be, 4u);
    buf_put(b, type, 4u);
    buf_put(b, data, size);
    put_be32(be, crc);
    buf_put(b, be, 4u);
}

static uint8_t *make_png(uint32_t w, uint32_t h, int mode, size_t *out_size)
{
    /* mode: 0 = plain PNG, 1 = interlaced IHDR, 2 = valid 1-frame APNG */
    size_t i, n = 0u, cap = (size_t)w * h * 3u + 4096u;
    uint8_t *rgb = (uint8_t *)malloc((size_t)w * h * 3u);
    uint8_t *z = (uint8_t *)malloc((size_t)w * h * 3u + 4096u);
    uint8_t *png = (uint8_t *)malloc(cap);
    const uint8_t *pix = NULL;
    Buf b;
    if (rgb == NULL || z == NULL || png == NULL) {
        free(rgb); free(z); free(png);
        return NULL;
    }
    for (i = 0u; i < (size_t)w * h; ++i) {
        unsigned x = (unsigned)(i % w), y = (unsigned)(i / w);
        rgb[i * 3u] = pat_r(x, y);
        rgb[i * 3u + 1u] = pat_g(x, y);
        rgb[i * 3u + 2u] = pat_b(x, y);
    }
    if (qwpng_encode_rgb8(rgb, w, h, png, cap, &n) != QW_STATUS_OK) {
        free(rgb); free(z); free(png);
        return NULL;
    }
    free(rgb);
    if (mode == 0) {
        *out_size = n;
        free(z);
        return png;
    }
    if (mode == 1) {
        /* Patch IHDR interlace byte and recompute its CRC. */
        uint32_t crc = qwdeflate_crc32(png + 12u, 4u + 13u);
        png[28] = 1u;
        crc = qwdeflate_crc32(png + 12u, 4u + 13u);
        put_be32(png + 29u, crc);
        *out_size = n;
        free(z);
        return png;
    }
    /* mode 2: rebuild as APNG with acTL+fcTL before IDAT.  Extract the
     * original IDAT payload from the encoder output. */
    {
        size_t pos = 8u;
        uint32_t ihdr_len, idat_len = 0u;
        size_t idat_off = 0u;
        uint8_t ihdr[13];
        uint8_t actl[8] = {0, 0, 0, 1, 0, 0, 0, 0};
        uint8_t fctl[26];
        memcpy(ihdr, png + 16u, 13u);
        ihdr_len = 13u;
        (void)ihdr_len;
        while (pos + 12u <= n) {
            uint32_t len = ((uint32_t)png[pos] << 24) |
                           ((uint32_t)png[pos + 1u] << 16) |
                           ((uint32_t)png[pos + 2u] << 8) | png[pos + 3u];
            if (memcmp(png + pos + 4u, "IDAT", 4u) == 0) {
                idat_off = pos + 8u;
                idat_len = len;
                break;
            }
            pos += 12u + len;
        }
        if (idat_len == 0u) {
            free(z); free(png);
            return NULL;
        }
        memset(&b, 0, sizeof(b));
        b.data = png; b.cap = cap;
        buf_put(&b, "\x89PNG\r\n\x1a\n", 8u);
        buf_chunk(&b, "IHDR", ihdr, 13u);
        buf_chunk(&b, "acTL", actl, 8u);
        put_be32(fctl, 0u);          /* sequence */
        put_be32(fctl + 4u, w);
        put_be32(fctl + 8u, h);
        put_be32(fctl + 12u, 0u);    /* x */
        put_be32(fctl + 16u, 0u);    /* y */
        fctl[20] = 0; fctl[21] = 1;  /* delay num */
        fctl[22] = 0; fctl[23] = 1;  /* delay den */
        fctl[24] = 0;                /* dispose */
        fctl[25] = 0;                /* blend */
        buf_chunk(&b, "fcTL", fctl, 26u);
        buf_chunk(&b, "IDAT", png + idat_off, idat_len);
        {
            uint8_t iend[0];
            buf_chunk(&b, "IEND", iend, 0u);
        }
        free(z);
        if (b.failed) {
            free(png);
            return NULL;
        }
        *out_size = b.size;
        return png;
    }
}

static int expect_pixel(const QwImagePixels *img, uint32_t ox, uint32_t oy,
                        uint32_t sx, uint32_t sy)
{
    const uint8_t *p = img->pixels + (size_t)oy * img->stride + (size_t)ox * 4u;
    return p[0] == pat_r(sx, sy) && p[1] == pat_g(sx, sy) &&
           p[2] == pat_b(sx, sy) && p[3] == 255u;
}

/* ------------------------------------------------------------ BMP build --- */

static uint8_t *make_bmp(uint32_t w, uint32_t h, int bpp, int top_down,
                         uint32_t compression, size_t *out_size)
{
    size_t stride = (((size_t)w * bpp + 31u) / 32u) * 4u;
    size_t data_size = stride * (size_t)h;
    size_t total = 54u + data_size;
    uint8_t *bmp = (uint8_t *)calloc(total ? total : 1u, 1u);
    uint32_t y, x;
    if (bmp == NULL) {
        return NULL;
    }
    bmp[0] = 'B'; bmp[1] = 'M';
    bmp[2] = (uint8_t)total; bmp[3] = (uint8_t)(total >> 8);
    bmp[4] = (uint8_t)(total >> 16); bmp[5] = (uint8_t)(total >> 24);
    bmp[10] = 54u;
    bmp[14] = 40u;
    bmp[18] = (uint8_t)w; bmp[19] = (uint8_t)(w >> 8);
    bmp[20] = (uint8_t)(w >> 16); bmp[21] = (uint8_t)(w >> 24);
    {
        int32_t hh = top_down ? -(int32_t)h : (int32_t)h;
        uint32_t u = (uint32_t)hh;
        bmp[22] = (uint8_t)u; bmp[23] = (uint8_t)(u >> 8);
        bmp[24] = (uint8_t)(u >> 16); bmp[25] = (uint8_t)(u >> 24);
    }
    bmp[26] = 1u; /* planes */
    bmp[28] = (uint8_t)bpp;
    bmp[30] = (uint8_t)compression;
    for (y = 0u; y < h; ++y) {
        uint32_t sy = top_down ? y : h - 1u - y;
        uint8_t *row = bmp + 54u + (size_t)y * stride;
        for (x = 0u; x < w; ++x) {
            if (bpp == 24) {
                row[x * 3u] = pat_b(x, sy);
                row[x * 3u + 1u] = pat_g(x, sy);
                row[x * 3u + 2u] = pat_r(x, sy);
            } else if (bpp == 32) {
                row[x * 4u] = pat_b(x, sy);
                row[x * 4u + 1u] = pat_g(x, sy);
                row[x * 4u + 2u] = pat_r(x, sy);
                row[x * 4u + 3u] = 0xa5u; /* ignored for BI_RGB */
            } else {
                row[x] = pat_b(x, sy);
            }
        }
    }
    *out_size = total;
    return bmp;
}

static int test_png(void)
{
    const uint32_t W = 300u, H = 200u;
    size_t png_size = 0u;
    uint8_t *png = make_png(W, H, 0, &png_size);
    MemReader r;
    QwImagePixelsReader pr;
    QwImagePixelsStreamSession *session = NULL;
    QwImagePixelsStreamRequest q;
    QwImagePixelsStreamPlan plan;
    QwImagePixels img;
    QwImagePixelsStreamInfo si;
    QwImagePixelsStats ss;
    QwStatus st;
    size_t calls_before;
    int ok = 1;
    uint32_t ox, oy;

    if (png == NULL) {
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.data = png; r.size = png_size;
    memset(&pr, 0, sizeof(pr));
    pr.struct_size = sizeof(pr); pr.context = &r; pr.size = png_size;
    pr.read_at = mem_read;
    memset(&plan, 0, sizeof(plan));
    /*
     * Note: BMP and PNG probing use the same reader callback but different
     * total sizes; this test passes the PNG buffer explicitly.
     */
    st = qwimage_pixels_stream_session_create(&pr, &session);
    if (st != QW_STATUS_OK || session == NULL) {
        fprintf(stderr, "png session create %d\n", (int)st);
        free(png);
        return 0;
    }
    /* Plan must not read the source when a session is warm. */
    request_init(&q);
    q.x = 0u; q.y = 0u; q.width = W; q.height = H;
    calls_before = r.calls;
    st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
    if (st != QW_STATUS_OK || !plan.supported ||
        plan.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
        plan.fallback != QWIMAGE_STREAM_FALLBACK_NONE ||
        plan.source_width != W || plan.source_height != H ||
        r.calls != calls_before ||
        plan.working_bytes !=
            qwpng_stream_working_bytes(W, H, 3u, 8u) ||
        plan.index_limit_bytes != qwpng_stream_index_limit_bytes() ||
        plan.session_bytes != qwpng_stream_session_fixed_bytes() + 1024u ||
        plan.output_bytes != (uint64_t)W * H * 4u ||
        plan.fallback_input_bytes != png_size ||
        plan.fallback_output_bytes != (uint64_t)W * H * 4u) {
        fprintf(stderr, "png plan mismatch: st=%d sup=%u w=%" PRIu64
                        " idx=%" PRIu64 " sess=%" PRIu64 " calls=%zu/%zu\n",
                (int)st, plan.supported, (unsigned long long)plan.working_bytes,
                (unsigned long long)plan.index_limit_bytes,
                (unsigned long long)plan.session_bytes, calls_before, r.calls);
        ok = 0;
    }
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_OK || img.pixels == NULL || img.width != W ||
        img.height != H || si.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
        si.rows_scanned == 0u ||
        (ss.flags & QWIMAGE_PIXELS_STATS_NATIVE_STREAM) == 0u) {
        fprintf(stderr, "png full decode failed st=%d\n", (int)st);
        ok = 0;
    }
    if (img.pixels != NULL) {
        for (oy = 0u; oy < 20u && ok; ++oy) {
            for (ox = 0u; ox < 20u; ++ox) {
                if (!expect_pixel(&img, ox * 13u, oy * 9u, ox * 13u, oy * 9u)) {
                    fprintf(stderr, "png pixel mismatch\n");
                    ok = 0;
                    break;
                }
            }
        }
        free(img.pixels);
    }
    /* Region decode with nearest scaling. */
    request_init(&q);
    q.x = 10u; q.y = 20u; q.width = 100u; q.height = 80u;
    q.out_width = 50u; q.out_height = 40u;
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_OK || img.width != 50u || img.height != 40u) {
        fprintf(stderr, "png region decode failed %d\n", (int)st);
        ok = 0;
    }
    if (img.pixels != NULL) {
        for (oy = 0u; oy < 40u && ok; ++oy) {
            for (ox = 0u; ox < 50u; ++ox) {
                uint32_t sx = 10u + (uint32_t)(((uint64_t)(2u * ox + 1u) * 100u) /
                                               (2u * 50u));
                uint32_t sy = 20u + (uint32_t)(((uint64_t)(2u * oy + 1u) * 80u) /
                                               (2u * 40u));
                if (!expect_pixel(&img, ox, oy, sx, sy)) {
                    fprintf(stderr, "png region pixel mismatch\n");
                    ok = 0;
                    break;
                }
            }
        }
        free(img.pixels);
    }
    /* Budget negatives are rejected before any row allocation/read. */
    /* M7 canonical rational fit: the denominator is the ROUNDED scaled
     * content size per axis (300x200 scale 1/3 -> 100x67, non-integer
     * height), not the unrounded ratio.  Fit into a 100x100 viewport. */
    {
        uint32_t ox, oy;
        uint64_t sw, sh;
        request_init(&q);
        q.x = 0u; q.y = 0u; q.width = W; q.height = H;
        q.sampling = 2u;
        q.scale_num = 1u; q.scale_den = 3u;
        q.scale_origin_x = 0;
        q.scale_origin_y = -16;   /* (100 - 67) / 2, negative = centred */
        q.out_width = 100u; q.out_height = 100u;
        sw = ((uint64_t)W * 1u + 3u / 2u) / 3u;
        sh = ((uint64_t)H * 1u + 3u / 2u) / 3u;
        memset(&img, 0, sizeof(img));
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_OK || img.pixels == NULL || img.width != 100u ||
            img.height != 100u) {
            fprintf(stderr, "png canonical fit decode failed %d\n", (int)st);
            ok = 0;
        }
        if (img.pixels != NULL) {
            for (oy = 0u; oy < 100u && ok; ++oy) {
                int64_t scaled_y = -16 + (int64_t)oy;
                for (ox = 0u; ox < 100u; ++ox) {
                    const uint8_t *p = img.pixels + (size_t)oy * img.stride +
                                       (size_t)ox * 4u;
                    if (scaled_y < 0 || (uint64_t)scaled_y >= sh) {
                        if (p[0] || p[1] || p[2] || p[3]) {
                            fprintf(stderr, "png canonical fit transparent "
                                            "row mismatch at %u,%u\n", ox, oy);
                            ok = 0;
                            break;
                        }
                        continue;
                    }
                    {
                        uint32_t sx = (uint32_t)(((uint64_t)(2u * ox + 1u) * W) /
                                                 (2u * sw));
                        uint32_t sy = (uint32_t)(((uint64_t)(2u * (uint64_t)scaled_y + 1u) * H) /
                                                 (2u * sh));
                        if (sx >= W) sx = W - 1u;
                        if (sy >= H) sy = H - 1u;
                        if (!expect_pixel(&img, ox, oy, sx, sy)) {
                            fprintf(stderr, "png canonical fit pixel mismatch "
                                            "at %u,%u\n", ox, oy);
                            ok = 0;
                            break;
                        }
                    }
                }
            }
            free(img.pixels);
        }
    }
    /* Budget negatives are rejected before any row allocation/read. */
    request_init(&q);
    q.x = 0u; q.y = 0u; q.width = 64u; q.height = 64u;
    q.max_working_bytes = 1024u;
    calls_before = r.calls;
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_ERR_RESOURCE_LIMIT || img.pixels != NULL ||
        r.calls != calls_before ||
        si.fallback != QWIMAGE_STREAM_FALLBACK_BUDGET_WORKING) {
        fprintf(stderr, "png working-budget negative not rejected early\n");
        ok = 0;
    }
    request_init(&q);
    q.x = 0u; q.y = 0u; q.width = 64u; q.height = 64u;
    q.max_output_bytes = (uint64_t)64u * 64u * 4u - 1u;
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_ERR_RESOURCE_LIMIT ||
        si.fallback != QWIMAGE_STREAM_FALLBACK_BUDGET_OUTPUT) {
        fprintf(stderr, "png output-budget negative not rejected\n");
        ok = 0;
    }
    qwimage_pixels_stream_session_release(session);
    session = NULL;

    /* Cancellation via the request callback. */
    {
        MemReader c;
        memset(&c, 0, sizeof(c));
        c.data = png; c.size = png_size; c.cancel_after = 64u;
        memset(&pr, 0, sizeof(pr));
        pr.struct_size = sizeof(pr); pr.context = &c; pr.size = png_size;
        pr.read_at = mem_read;
        if (qwimage_pixels_stream_session_create(&pr, &session) !=
            QW_STATUS_OK) {
            ok = 0;
        } else {
            request_init(&q);
            q.x = 0u; q.y = 0u; q.width = W; q.height = H;
            q.cancel = mem_cancel; q.cancel_context = &c;
            memset(&img, 0, sizeof(img));
            st = qwimage_pixels_stream_session_decode(session, &q, &img, &si,
                                                      &ss);
            if (st != QW_STATUS_ERR_CANCELLED || img.pixels != NULL) {
                fprintf(stderr, "png cancel not observed (%d)\n", (int)st);
                ok = 0;
            }
            qwimage_pixels_stream_session_release(session);
            session = NULL;
        }
    }
    free(png);

    /* Interlaced and APNG fallbacks are explicit and never decoded. */
    {
        int mode;
        for (mode = 1; mode <= 2; ++mode) {
            size_t size = 0u;
            uint8_t *bad = make_png(W, H, mode, &size);
            MemReader br;
            uint32_t want = mode == 1 ? QWIMAGE_STREAM_FALLBACK_INTERLACED
                                      : QWIMAGE_STREAM_FALLBACK_FRAME_KIND;
            if (bad == NULL) {
                ok = 0;
                continue;
            }
            memset(&br, 0, sizeof(br));
            br.data = bad; br.size = size;
            memset(&pr, 0, sizeof(pr));
            pr.struct_size = sizeof(pr); pr.context = &br; pr.size = size;
            pr.read_at = mem_read;
            /* Plan without a session (stack probe). */
            request_init(&q);
            q.x = 0u; q.y = 0u; q.width = W; q.height = H;
            memset(&plan, 0, sizeof(plan));
            st = qwimage_pixels_stream_plan_from(&pr, NULL, &q, &plan);
            if (st != QW_STATUS_OK || plan.supported != 0u ||
                plan.fallback != want || plan.fallback_input_bytes != size ||
                plan.fallback_output_bytes != (uint64_t)W * H * 4u) {
                fprintf(stderr, "mode %d plan fallback mismatch st=%d sup=%u "
                                "fb=%u want=%u\n", mode, (int)st,
                        plan.supported, plan.fallback, want);
                ok = 0;
            }
            /* Session create succeeds and decode reports UNSUPPORTED. */
            if (qwimage_pixels_stream_session_create(&pr, &session) ==
                QW_STATUS_OK && session != NULL) {
                memset(&img, 0, sizeof(img));
                memset(&si, 0, sizeof(si));
                st = qwimage_pixels_stream_session_decode(session, &q, &img,
                                                          &si, &ss);
                if (st != QW_STATUS_ERR_UNSUPPORTED || img.pixels != NULL ||
                    si.fallback != want) {
                    fprintf(stderr, "mode %d decode fallback mismatch st=%d "
                                    "fb=%u want=%u\n", mode, (int)st,
                            si.fallback, want);
                    ok = 0;
                }
                qwimage_pixels_stream_session_release(session);
                session = NULL;
            } else {
                fprintf(stderr, "mode %d session create failed\n", mode);
                ok = 0;
            }
            free(bad);
        }
    }
    return ok;
}

/* ------------------------------------------------------------- BMP test --- */

static int test_bmp(void)
{
    static const struct { int bpp; int top_down; uint32_t w, h; } variants[] = {
        {24, 0, 301u, 200u}, /* row padding: 903 -> 904 */
        {24, 1, 256u, 128u},
        {32, 0, 301u, 200u},
        {32, 1, 256u, 128u}
    };
    size_t v;
    int ok = 1;

    for (v = 0u; v < sizeof(variants) / sizeof(variants[0]); ++v) {
        uint32_t W = variants[v].w, H = variants[v].h;
        int bpp = variants[v].bpp, td = variants[v].top_down;
        size_t bmp_size = 0u;
        uint8_t *bmp = make_bmp(W, H, bpp, td, 0u, &bmp_size);
        MemReader r;
        QwImagePixelsReader pr;
        QwImagePixelsStreamSession *session = NULL;
        QwImagePixelsStreamRequest q;
        QwImagePixelsStreamPlan plan;
        QwImagePixels img;
        QwImagePixelsStreamInfo si;
        QwImagePixelsStats ss;
        QwStatus st;
        size_t calls_before, bytes_before;
        uint32_t x0 = 17u, y0 = 33u, tw = 40u, th = 30u;
        uint32_t ox, oy;

        if (bmp == NULL) {
            return 0;
        }
        memset(&r, 0, sizeof(r));
        r.data = bmp; r.size = bmp_size;
        memset(&pr, 0, sizeof(pr));
        pr.struct_size = sizeof(pr); pr.context = &r; pr.size = bmp_size;
        pr.read_at = mem_read;
        st = qwimage_pixels_stream_session_create(&pr, &session);
        if (st != QW_STATUS_OK || session == NULL) {
            fprintf(stderr, "bmp session create failed %d\n", (int)st);
            ok = 0;
            free(bmp);
            continue;
        }
        /* Tile request in the middle: must read only the target rows. */
        request_init(&q);
        q.x = x0; q.y = y0; q.width = tw; q.height = th;
        memset(&plan, 0, sizeof(plan));
        calls_before = r.calls;
        st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
        if (st != QW_STATUS_OK || !plan.supported ||
            plan.path != QWIMAGE_REGION_PATH_NATIVE_REGION ||
            plan.fallback != QWIMAGE_STREAM_FALLBACK_NONE ||
            plan.source_width != W || plan.source_height != H ||
            plan.session_bytes != 0u || plan.index_limit_bytes != 0u ||
            plan.output_bytes != (uint64_t)tw * th * 4u ||
            plan.cold_rows_scanned != th ||
            r.calls != calls_before) {
            fprintf(stderr, "bmp plan mismatch v=%zu st=%d sup=%u path=%u "
                            "rows=%llu\n", v, (int)st, plan.supported,
                    plan.path,
                    (unsigned long long)plan.cold_rows_scanned);
            ok = 0;
        }
        calls_before = r.calls;
        bytes_before = r.served;
        memset(&img, 0, sizeof(img));
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_OK || img.pixels == NULL || img.width != tw ||
            img.height != th || si.path != QWIMAGE_REGION_PATH_NATIVE_REGION ||
            si.rows_scanned != th || si.resumed != 0u ||
            si.source_pixels_scanned != (uint64_t)tw * th ||
            r.served - bytes_before != (uint64_t)th * tw * ((uint32_t)bpp / 8u) ||
            r.calls - calls_before != th) {
            fprintf(stderr, "bmp tile decode mismatch v=%zu st=%d rows=%llu "
                            "read=%zu/%llu calls=%zu\n", v, (int)st,
                    (unsigned long long)si.rows_scanned, r.served - bytes_before,
                    (unsigned long long)th * tw * (uint32_t)bpp,
                    r.calls - calls_before);
            ok = 0;
        }
        if (img.pixels != NULL) {
            for (oy = 0u; oy < th && ok; ++oy) {
                for (ox = 0u; ox < tw; ++ox) {
                    if (!expect_pixel(&img, ox, oy, x0 + ox, y0 + oy)) {
                        fprintf(stderr, "bmp tile pixel mismatch v=%zu\n", v);
                        ok = 0;
                        break;
                    }
                }
            }
            free(img.pixels);
        }
        /* Sampling 2: whole image scaled by 1/2 with a 1-pixel origin. */
        request_init(&q);
        q.x = 0u; q.y = 0u; q.width = W; q.height = H;
        q.sampling = 2u;
        q.scale_num = 1u; q.scale_den = 2u;
        q.scale_origin_x = 1; q.scale_origin_y = 0;
        q.out_width = 100u; q.out_height = 50u;
        memset(&img, 0, sizeof(img));
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_OK || img.pixels == NULL || img.width != 100u ||
            img.height != 50u) {
            fprintf(stderr, "bmp sampling2 decode failed v=%zu st=%d\n", v,
                    (int)st);
            ok = 0;
        }
        if (img.pixels != NULL) {
            uint64_t sw = ((uint64_t)W + 1u) / 2u;
            uint64_t sh = ((uint64_t)H + 1u) / 2u;
            for (oy = 0u; oy < 50u && ok; ++oy) {
                for (ox = 0u; ox < 100u; ++ox) {
                    int64_t scl_x = 1 + (int64_t)ox;
                    int64_t scl_y = (int64_t)oy;
                    if (scl_x < 0 || (uint64_t)scl_x >= sw) {
                        const uint8_t *p = img.pixels +
                                           (size_t)oy * img.stride +
                                           (size_t)ox * 4u;
                        if (p[0] || p[1] || p[2] || p[3]) {
                            fprintf(stderr, "bmp transparent pixel not zero\n");
                            ok = 0;
                            break;
                        }
                        continue;
                    }
                    {
                        /* Canonical v2 uses the rounded scaled content size
                         * (sw/sh), not the unrounded 1/2 ratio. */
                        uint32_t sx = (uint32_t)(((uint64_t)(2u * (uint64_t)scl_x + 1u) * W) /
                                                 (2u * sw));
                        uint32_t sy = (uint32_t)(((uint64_t)(2u * (uint64_t)scl_y + 1u) * H) /
                                                 (2u * sh));
                        if (sx >= W) sx = W - 1u;
                        if (sy >= H) sy = H - 1u;
                        if (!expect_pixel(&img, ox, oy, sx, sy)) {
                            fprintf(stderr, "bmp sampling2 pixel mismatch v=%zu "
                                            "at %u,%u\n", v, ox, oy);
                            ok = 0;
                            break;
                        }
                    }
                }
            }
            free(img.pixels);
        }
        /* Canonical non-integer fit: 301x201 scale 1/2 -> 151x101 (rounded),
         * viewport 170x120, origin (9,-10).  Compare every pixel with the
         * frozen integer formula using the rounded dw/dh denominators. */
        {
            uint32_t ox, oy;
            uint64_t sw = ((uint64_t)W + 1u) / 2u;
            uint64_t sh = ((uint64_t)H + 1u) / 2u;
            int64_t origin_x = -(((int64_t)170 - (int64_t)sw) / 2);
            int64_t origin_y = -(((int64_t)120 - (int64_t)sh) / 2);
            request_init(&q);
            q.x = 0u; q.y = 0u; q.width = W; q.height = H;
            q.sampling = 2u;
            q.scale_num = 1u; q.scale_den = 2u;
            q.scale_origin_x = origin_x;
            q.scale_origin_y = origin_y;
            q.out_width = 170u; q.out_height = 120u;
            memset(&img, 0, sizeof(img));
            st = qwimage_pixels_stream_session_decode(session, &q, &img, &si,
                                                      &ss);
            if (st != QW_STATUS_OK || img.pixels == NULL ||
                img.width != 170u || img.height != 120u) {
                fprintf(stderr, "bmp canonical fit decode failed v=%zu st=%d\n",
                        v, (int)st);
                ok = 0;
            }
            if (img.pixels != NULL) {
                for (oy = 0u; oy < 120u && ok; ++oy) {
                    int64_t scaled_y = origin_y + (int64_t)oy;
                    for (ox = 0u; ox < 170u; ++ox) {
                        const uint8_t *p = img.pixels +
                                           (size_t)oy * img.stride +
                                           (size_t)ox * 4u;
                        int64_t scaled_x = origin_x + (int64_t)ox;
                        uint32_t sx, sy;
                        if (scaled_x < 0 || (uint64_t)scaled_x >= sw ||
                            scaled_y < 0 || (uint64_t)scaled_y >= sh) {
                            if (p[0] || p[1] || p[2] || p[3]) {
                                fprintf(stderr, "bmp canonical fit transparent "
                                                "mismatch v=%zu at %u,%u\n", v,
                                        ox, oy);
                                ok = 0;
                                break;
                            }
                            continue;
                        }
                        sx = (uint32_t)(((uint64_t)(2u * (uint64_t)scaled_x + 1u) * W) /
                                        (2u * sw));
                        sy = (uint32_t)(((uint64_t)(2u * (uint64_t)scaled_y + 1u) * H) /
                                        (2u * sh));
                        if (sx >= W) sx = W - 1u;
                        if (sy >= H) sy = H - 1u;
                        if (!expect_pixel(&img, ox, oy, sx, sy)) {
                            fprintf(stderr, "bmp canonical fit pixel mismatch "
                                            "v=%zu at %u,%u\n", v, ox, oy);
                            ok = 0;
                            break;
                        }
                    }
                }
                free(img.pixels);
            }
        }
        /* Budget negatives: rejected before any source read. */
        request_init(&q);
        q.x = 0u; q.y = 0u; q.width = 16u; q.height = 16u;
        q.max_working_bytes = 1u;
        calls_before = r.calls;
        memset(&img, 0, sizeof(img));
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_ERR_RESOURCE_LIMIT || img.pixels != NULL ||
            r.calls != calls_before ||
            si.fallback != QWIMAGE_STREAM_FALLBACK_BUDGET_WORKING) {
            fprintf(stderr, "bmp working budget negative failed\n");
            ok = 0;
        }
        /* Cancellation at the first row. */
        {
            MemReader c = r;
            c.cancel = 1;
            request_init(&q);
            q.x = 0u; q.y = 0u; q.width = 16u; q.height = 16u;
            q.cancel = mem_cancel; q.cancel_context = &c;
            memset(&img, 0, sizeof(img));
            st = qwimage_pixels_stream_session_decode(session, &q, &img, &si,
                                                      &ss);
            if (st != QW_STATUS_ERR_CANCELLED || img.pixels != NULL) {
                fprintf(stderr, "bmp cancel not observed (%d)\n", (int)st);
                ok = 0;
            }
        }
        qwimage_pixels_stream_session_release(session);
        free(bmp);
    }
    /* RLE8 compression must be an explicit fallback, not streamed. */
    {
        size_t size = 0u;
        uint8_t *bmp = make_bmp(16u, 8u, 8, 0, 1u, &size);
        MemReader r;
        QwImagePixelsReader pr;
        QwImagePixelsStreamRequest q;
        QwImagePixelsStreamPlan plan;
        QwImagePixelsStreamSession *session = NULL;
        QwImagePixels img;
        QwImagePixelsStreamInfo si;
        QwImagePixelsStats ss;
        QwStatus st;
        if (bmp == NULL) {
            return 0;
        }
        memset(&r, 0, sizeof(r));
        r.data = bmp; r.size = size;
        memset(&pr, 0, sizeof(pr));
        pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
        pr.read_at = mem_read;
        request_init(&q);
        q.x = 0u; q.y = 0u; q.width = 16u; q.height = 8u;
        memset(&plan, 0, sizeof(plan));
        st = qwimage_pixels_stream_plan_from(&pr, NULL, &q, &plan);
        if (st != QW_STATUS_OK || plan.supported != 0u ||
            plan.fallback != QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE) {
            fprintf(stderr, "bmp RLE fallback mismatch st=%d sup=%u fb=%u\n",
                    (int)st, plan.supported, plan.fallback);
            ok = 0;
        }
        if (qwimage_pixels_stream_session_create(&pr, &session) ==
                QW_STATUS_OK && session != NULL) {
            memset(&img, 0, sizeof(img));
            st = qwimage_pixels_stream_session_decode(session, &q, &img, &si,
                                                      &ss);
            if (st != QW_STATUS_ERR_UNSUPPORTED || img.pixels != NULL ||
                si.fallback != QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE) {
                fprintf(stderr, "bmp RLE decode fallback mismatch\n");
                ok = 0;
            }
            qwimage_pixels_stream_session_release(session);
        } else {
            ok = 0;
        }
        free(bmp);
    }
    return ok;
}

#ifndef QUIREWISE_IMAGE_STREAM_DATA_DIR
#define QUIREWISE_IMAGE_STREAM_DATA_DIR "."
#endif

static uint8_t *read_fixture(const char *name, size_t *out_size)
{
    char path[1024];
    FILE *f;
    long len;
    uint8_t *buf;
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_STREAM_DATA_DIR, name);
    f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0L, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    len = ftell(f);
    if (len <= 0L || fseek(f, 0L, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)len);
    if (buf == NULL || fread(buf, 1u, (size_t)len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_size = (size_t)len;
    return buf;
}

static int test_tiff_one(const char *name, const char *refname)
{
    const uint32_t W = 24u, H = 16u;
    size_t size = 0u, ref_size = 0u;
    uint8_t *data = read_fixture(name, &size);
    uint8_t *ref = read_fixture(refname, &ref_size);
    MemReader r;
    QwImagePixelsReader pr;
    QwImagePixelsStreamSession *session = NULL;
    QwImagePixelsStreamRequest q;
    QwImagePixelsStreamPlan plan;
    QwImagePixels img;
    QwImagePixelsStreamInfo si;
    QwImagePixelsStats ss;
    QwStatus st;
    size_t calls_before;
    uint32_t x, y;
    int ok = 1;

    if (data == NULL || ref == NULL || ref_size != (size_t)W * H * 3u) {
        fprintf(stderr, "tiff fixture %s/ref unavailable\n", name);
        free(data);
        free(ref);
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.data = data; r.size = size;
    memset(&pr, 0, sizeof(pr));
    pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
    pr.read_at = mem_read;
    if (qwimage_pixels_stream_session_create(&pr, &session) != QW_STATUS_OK ||
        session == NULL) {
        fprintf(stderr, "tiff session create failed %s\n", name);
        free(data); free(ref);
        return 0;
    }
    request_init(&q);
    q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    q.x = 0u; q.y = 0u; q.width = W; q.height = H;
    memset(&plan, 0, sizeof(plan));
    calls_before = r.calls;
    st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
    if (st != QW_STATUS_OK || !plan.supported ||
        plan.path != QWIMAGE_REGION_PATH_NATIVE_REGION ||
        plan.fallback != QWIMAGE_STREAM_FALLBACK_NONE ||
        plan.source_width != W || plan.source_height != H ||
        plan.working_bytes == 0u || plan.output_bytes != (uint64_t)W * H * 4u ||
        plan.session_bytes != qwtiff_stream_session_fixed_bytes() + 1024u ||
        plan.index_limit_bytes != qwtiff_stream_index_limit_bytes() ||
        plan.cold_rows_scanned == 0u ||
        r.calls != calls_before) {
        fprintf(stderr, "tiff plan mismatch %s st=%d sup=%u path=%u fb=%u "
                        "work=%" PRIu64 " sess=%" PRIu64 " calls=%zu/%zu\n",
                name, (int)st, plan.supported, plan.path, plan.fallback,
                (unsigned long long)plan.working_bytes,
                (unsigned long long)plan.session_bytes, calls_before,
                r.calls);
        ok = 0;
    }
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_OK || img.pixels == NULL || img.width != W ||
        img.height != H || si.path != QWIMAGE_REGION_PATH_NATIVE_REGION ||
        si.rows_scanned == 0u || si.output_bytes != (uint64_t)W * H * 4u) {
        fprintf(stderr, "tiff full decode failed %s st=%d\n", name, (int)st);
        ok = 0;
    }
    if (img.pixels != NULL) {
        for (y = 0u; y < H && ok; ++y) {
            for (x = 0u; x < W; ++x) {
                const uint8_t *p = img.pixels + (size_t)y * img.stride +
                                   (size_t)x * 4u;
                const uint8_t *e = ref + ((size_t)y * W + x) * 3u;
                if (p[0] != e[0] || p[1] != e[1] || p[2] != e[2] ||
                    p[3] != 255u) {
                    fprintf(stderr, "tiff pixel mismatch %s at %u,%u\n",
                            name, x, y);
                    ok = 0;
                    break;
                }
            }
        }
        free(img.pixels);
    }
    /* Rational sampling through the Image TIFF dispatch. */
    request_init(&q);
    q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    q.x = 0u; q.y = 0u; q.width = W; q.height = H;
    q.sampling = 2u;
    q.scale_num = 1u; q.scale_den = 2u;
    q.out_width = 12u; q.out_height = 8u;
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_OK || img.pixels == NULL || img.width != 12u ||
        img.height != 8u) {
        fprintf(stderr, "tiff sampling2 failed %s st=%d\n", name, (int)st);
        ok = 0;
    }
    if (img.pixels != NULL) {
        for (y = 0u; y < 8u && ok; ++y) {
            for (x = 0u; x < 12u; ++x) {
                uint32_t sx = 2u * x + 1u, sy = 2u * y + 1u;
                const uint8_t *p = img.pixels + (size_t)y * img.stride +
                                   (size_t)x * 4u;
                const uint8_t *e = ref + ((size_t)sy * W + sx) * 3u;
                if (p[0] != e[0] || p[1] != e[1] || p[2] != e[2] ||
                    p[3] != 255u) {
                    fprintf(stderr, "tiff sampling2 pixel mismatch %s at %u,%u\n",
                            name, x, y);
                    ok = 0;
                    break;
                }
            }
        }
        free(img.pixels);
    }
    qwimage_pixels_stream_session_release(session);
    free(data);
    free(ref);
    return ok;
}

static int test_jpeg(void)
{
    const uint32_t W = 16u, H = 12u;
    size_t size = 0u, ref_size = 0u;
    uint8_t *data = read_fixture("jpeg_411_16x12.jpg", &size);
    uint8_t *ref = read_fixture("jpeg_411_16x12.jpg.rgb24", &ref_size);
    MemReader r;
    QwImagePixelsReader pr;
    QwImagePixelsStreamSession *session = NULL;
    QwImagePixelsStreamRequest q;
    QwImagePixelsStreamPlan plan;
    QwImagePixels img;
    QwImagePixelsStreamInfo si;
    QwImagePixelsStats ss;
    QwStatus st;
    uint32_t x, y;
    int ok = 1;
    int maxdiff = 0;

    if (data == NULL || ref == NULL || ref_size != (size_t)W * H * 3u) {
        fprintf(stderr, "jpeg fixture unavailable\n");
        free(data); free(ref);
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.data = data; r.size = size;
    memset(&pr, 0, sizeof(pr));
    pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
    pr.read_at = mem_read;
    if (qwimage_pixels_stream_session_create(&pr, &session) != QW_STATUS_OK ||
        session == NULL) {
        fprintf(stderr, "jpeg session create failed\n");
        free(data); free(ref);
        return 0;
    }
    request_init(&q);
    q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    q.x = 0u; q.y = 0u; q.width = W; q.height = H;
    memset(&plan, 0, sizeof(plan));
    st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
    if (st != QW_STATUS_OK || !plan.supported ||
        plan.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
        plan.fallback != QWIMAGE_STREAM_FALLBACK_NONE ||
        plan.source_width != W || plan.source_height != H ||
        plan.working_bytes == 0u ||
        plan.output_bytes != (uint64_t)W * H * 4u ||
        plan.session_bytes != qwjpeg_stream_session_fixed_bytes() + 1024u ||
        plan.index_limit_bytes != qwjpeg_stream_index_limit_bytes()) {
        fprintf(stderr, "jpeg plan mismatch st=%d sup=%u path=%u fb=%u "
                        "work=%" PRIu64 " sess=%" PRIu64 "\n", (int)st,
                plan.supported, plan.path, plan.fallback,
                (unsigned long long)plan.working_bytes,
                (unsigned long long)plan.session_bytes);
        ok = 0;
    }
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_OK || img.pixels == NULL || img.width != W ||
        img.height != H || si.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
        si.rows_scanned == 0u) {
        fprintf(stderr, "jpeg full decode failed st=%d\n", (int)st);
        ok = 0;
    }
    if (img.pixels != NULL) {
        for (y = 0u; y < H && ok; ++y) {
            for (x = 0u; x < W; ++x) {
                const uint8_t *p = img.pixels + (size_t)y * img.stride +
                                   (size_t)x * 4u;
                const uint8_t *e = ref + ((size_t)y * W + x) * 3u;
                int d0 = (int)p[0] - (int)e[0];
                int d1 = (int)p[1] - (int)e[1];
                int d2 = (int)p[2] - (int)e[2];
                if (d0 < 0) d0 = -d0;
                if (d1 < 0) d1 = -d1;
                if (d2 < 0) d2 = -d2;
                if (d0 > maxdiff) maxdiff = d0;
                if (d1 > maxdiff) maxdiff = d1;
                if (d2 > maxdiff) maxdiff = d2;
                if (p[3] != 255u) {
                    fprintf(stderr, "jpeg alpha not opaque\n");
                    ok = 0;
                    break;
                }
            }
        }
        if (maxdiff > 4) {
            fprintf(stderr, "jpeg stream maxdiff %d > 4\n", maxdiff);
            ok = 0;
        }
        free(img.pixels);
    }
    /* Window region. */
    request_init(&q);
    q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    q.x = 4u; q.y = 3u; q.width = 8u; q.height = 6u;
    memset(&img, 0, sizeof(img));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_OK || img.pixels == NULL || img.width != 8u ||
        img.height != 6u) {
        fprintf(stderr, "jpeg region decode failed st=%d\n", (int)st);
        ok = 0;
    }
    if (img.pixels != NULL) {
        for (y = 0u; y < 6u && ok; ++y) {
            for (x = 0u; x < 8u; ++x) {
                const uint8_t *p = img.pixels + (size_t)y * img.stride +
                                   (size_t)x * 4u;
                const uint8_t *e = ref + ((size_t)(y + 3u) * W + (x + 4u)) * 3u;
                int d0 = (int)p[0] - (int)e[0];
                int d1 = (int)p[1] - (int)e[1];
                int d2 = (int)p[2] - (int)e[2];
                if (d0 < 0) d0 = -d0;
                if (d1 < 0) d1 = -d1;
                if (d2 < 0) d2 = -d2;
                if (d0 > 4 || d1 > 4 || d2 > 4) {
                    fprintf(stderr, "jpeg region maxdiff > 4 at %u,%u\n", x, y);
                    ok = 0;
                    break;
                }
            }
        }
        free(img.pixels);
    }
    qwimage_pixels_stream_session_release(session);
    free(data);
    free(ref);
    return ok;
}

/* Positional open of sources larger than a bounded prefix: >256 KiB BMP,
 * >256 KiB JPEG with large metadata segments, a classic TIFF whose IFD lives
 * beyond 1 MiB, multi-page BigTIFF, and page selection through frame_index. */
static int test_open_large(void)
{
    int ok = 1;

    /* 786 KiB 24-bit BMP. */
    {
        size_t size = 0u;
        uint8_t *bmp = make_bmp(1024u, 256u, 24, 0, 0u, &size);
        MemReader r;
        QwImagePixelsReader pr;
        QwImagePixelsInfo info;
        QwStatus st;
        if (bmp == NULL || size <= 256u * 1024u) {
            ok = 0;
        } else {
            memset(&r, 0, sizeof(r));
            r.data = bmp; r.size = size;
            memset(&pr, 0, sizeof(pr));
            pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
            pr.read_at = mem_read;
            st = qwimage_pixels_info_from(&pr, &info);
            if (st != QW_STATUS_OK ||
                info.detect != QWIMAGE_DETECT_SUPPORTED ||
                strcmp(info.format, "bmp") != 0 ||
                info.width != 1024u || info.height != 256u ||
                r.served > 128u || r.calls > 4u) {
                fprintf(stderr, "large BMP open failed st=%d det=%d %s "
                                "%ux%u read=%zu calls=%zu\n", (int)st,
                        (int)info.detect, info.format, info.width,
                        info.height, r.served, r.calls);
                ok = 0;
            }
        }
        free(bmp);
    }
    /* 16x12 JPEG padded with five 60 KB COM segments (>300 KiB). */
    {
        size_t base = 0u, total, pos = 2u, i;
        uint8_t *jpg = read_fixture("jpeg_411_16x12.jpg", &base);
        uint8_t *big;
        MemReader r;
        QwImagePixelsReader pr;
        QwImagePixelsInfo info;
        QwStatus st;
        if (jpg == NULL || base < 4u) {
            free(jpg);
            return 0;
        }
        total = base + 5u * (4u + 60000u);
        big = (uint8_t *)malloc(total);
        if (big == NULL) {
            free(jpg);
            return 0;
        }
        big[0] = 0xffu; big[1] = 0xd8u;
        for (i = 0u; i < 5u; ++i) {
            big[pos++] = 0xffu;
            big[pos++] = 0xfeu;              /* COM */
            big[pos++] = (uint8_t)((60002u >> 8) & 0xffu);
            big[pos++] = (uint8_t)(60002u & 0xffu);
            memset(big + pos, 'x', 60000u);
            pos += 60000u;
        }
        memcpy(big + pos, jpg + 2u, base - 2u);
        pos += base - 2u;
        free(jpg);
        memset(&r, 0, sizeof(r));
        r.data = big; r.size = pos;
        memset(&pr, 0, sizeof(pr));
        pr.struct_size = sizeof(pr); pr.context = &r; pr.size = pos;
        pr.read_at = mem_read;
        st = qwimage_pixels_info_from(&pr, &info);
        if (st != QW_STATUS_OK ||
            info.detect != QWIMAGE_DETECT_SUPPORTED ||
            strcmp(info.format, "jpg") != 0 || info.width != 16u ||
            info.height != 12u || r.served > 8192u) {
            fprintf(stderr, "large JPEG open failed st=%d det=%d %s %ux%u "
                            "read=%zu calls=%zu\n", (int)st, (int)info.detect,
                    info.format, info.width, info.height, r.served, r.calls);
            ok = 0;
        }
        free(big);
    }
    /* Classic multi-page TIFF whose page-0 IFD is after 1.5 MiB of pixels. */
    {
        uint32_t w0 = 1024u, h0 = 512u, w1 = 12u, h1 = 8u;
        uint8_t *p0 = (uint8_t *)malloc((size_t)w0 * h0 * 3u);
        uint8_t *p1 = (uint8_t *)malloc((size_t)w1 * h1 * 3u);
        QwTiffImage pages[2];
        QwTiffEncodeOptions eo;
        uint8_t *tif = NULL;
        size_t tif_size = 0u;
        uint32_t x, y;
        int big;
        for (big = 0; big <= 1; ++big) {
            MemReader r;
            QwImagePixelsReader pr;
            QwImagePixelsInfo info;
            QwImagePixelsStreamSession *session = NULL;
            QwImagePixelsStreamRequest q;
            QwImagePixelsStreamPlan plan;
            QwImagePixels img;
            QwImagePixelsStreamInfo si;
            QwImagePixelsStats ss;
            QwStatus st;
            if (p0 == NULL || p1 == NULL) {
                ok = 0;
                break;
            }
            for (y = 0u; y < h0; ++y) {
                for (x = 0u; x < w0; ++x) {
                    size_t i = ((size_t)y * w0 + x) * 3u;
                    p0[i] = pat_r(x, y);
                    p0[i + 1u] = pat_g(x, y);
                    p0[i + 2u] = pat_b(x, y);
                }
            }
            for (y = 0u; y < h1; ++y) {
                for (x = 0u; x < w1; ++x) {
                    size_t i = ((size_t)y * w1 + x) * 3u;
                    p1[i] = pat_r(x + 5u, y + 7u);
                    p1[i + 1u] = pat_g(x + 5u, y + 7u);
                    p1[i + 2u] = pat_b(x + 5u, y + 7u);
                }
            }
            memset(pages, 0, sizeof(pages));
            pages[0].pixels = p0;
            pages[0].size = (size_t)w0 * h0 * 3u;
            pages[0].width = w0; pages[0].height = h0; pages[0].channels = 3u;
            pages[0].format = QW_TIFF_PIXEL_RGB24;
            pages[1].pixels = p1;
            pages[1].size = (size_t)w1 * h1 * 3u;
            pages[1].width = w1; pages[1].height = h1; pages[1].channels = 3u;
            pages[1].format = QW_TIFF_PIXEL_RGB24;
            qwtiff_encode_options_default(&eo);
            eo.compression = QW_TIFF_COMPRESSION_NONE;
            eo.big_tiff = (uint8_t)big;
            eo.rows_per_strip = 64u;
            st = qwtiff_encode_pages(pages, 2u, &eo, &tif, &tif_size);
            if (st != QW_STATUS_OK || tif == NULL) {
                fprintf(stderr, "tiff encode failed big=%d st=%d\n", big,
                        (int)st);
                ok = 0;
                break;
            }
            memset(&r, 0, sizeof(r));
            r.data = tif; r.size = tif_size;
            memset(&pr, 0, sizeof(pr));
            pr.struct_size = sizeof(pr); pr.context = &r; pr.size = tif_size;
            pr.read_at = mem_read;
            st = qwimage_pixels_info_from(&pr, &info);
            if (st != QW_STATUS_OK ||
                info.detect != QWIMAGE_DETECT_SUPPORTED ||
                strcmp(info.format, "tiff") != 0 || info.width != w0 ||
                info.height != h0 || info.page_count != 2u ||
                info.frame_count != 2u) {
                fprintf(stderr, "large TIFF open failed big=%d st=%d det=%d "
                                "%s %ux%u pages=%llu read=%zu\n", big, (int)st,
                        (int)info.detect, info.format, info.width, info.height,
                        (unsigned long long)info.page_count, r.served);
                ok = 0;
            }
            if (big == 0 && tif_size <= 1024u * 1024u) {
                fprintf(stderr, "classic TIFF fixture unexpectedly small\n");
                ok = 0;
            }
            /* Public frame_info_from is positional: page facts must not read
             * the whole container again. */
            {
                QwImagePixelsFrameInfo fi;
                size_t served_before = r.served;
                memset(&fi, 0, sizeof(fi));
                if (qwimage_pixels_frame_info_from(&pr, 1u, &fi) !=
                        QW_STATUS_OK ||
                    fi.width != w1 || fi.height != h1 ||
                    fi.stored_width != w1 || fi.stored_height != h1 ||
                    fi.kind != (uint32_t)QWIMAGE_FRAME_PAGE ||
                    r.served - served_before > 64u * 1024u) {
                    fprintf(stderr, "TIFF frame_info_from not positional "
                                    "big=%d %ux%u read=%zu\n", big, fi.width,
                            fi.height, r.served - served_before);
                    ok = 0;
                }
            }
            /* Page selection and streaming decode of page 1. */
            if (qwimage_pixels_stream_session_create(&pr, &session) ==
                    QW_STATUS_OK && session != NULL) {
                request_init(&q);
                q.frame_index = 1u;
                q.x = 0u; q.y = 0u; q.width = w1; q.height = h1;
                memset(&plan, 0, sizeof(plan));
                st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
                if (st != QW_STATUS_OK || !plan.supported ||
                    plan.source_width != w1 || plan.source_height != h1 ||
                    plan.path != QWIMAGE_REGION_PATH_NATIVE_REGION) {
                    fprintf(stderr, "TIFF page1 plan failed big=%d st=%d "
                                    "sup=%u %ux%u\n", big, (int)st,
                            plan.supported, plan.source_width,
                            plan.source_height);
                    ok = 0;
                }
                memset(&img, 0, sizeof(img));
                st = qwimage_pixels_stream_session_decode(session, &q, &img,
                                                          &si, &ss);
                if (st != QW_STATUS_OK || img.pixels == NULL ||
                    img.width != w1 || img.height != h1) {
                    fprintf(stderr, "TIFF page1 decode failed big=%d st=%d\n",
                            big, (int)st);
                    ok = 0;
                } else {
                    uint32_t ox, oy;
                    for (oy = 0u; oy < h1 && ok; ++oy) {
                        for (ox = 0u; ox < w1; ++ox) {
                            if (!expect_pixel(&img, ox, oy, ox + 5u,
                                              oy + 7u)) {
                                fprintf(stderr, "TIFF page1 pixel mismatch\n");
                                ok = 0;
                                break;
                            }
                        }
                    }
                    free(img.pixels);
                }
                qwimage_pixels_stream_session_release(session);
            } else {
                fprintf(stderr, "TIFF session create failed big=%d\n", big);
                ok = 0;
            }
            qwtiff_buffer_free(tif);
            tif = NULL;
        }
        free(p0);
        free(p1);
    }
    return ok;
}

int main(void)
{
    int ok = 1;
    if (!test_png()) {
        fprintf(stderr, "image_stream_test PNG failed\n");
        ok = 0;
    }
    if (!test_bmp()) {
        fprintf(stderr, "image_stream_test BMP failed\n");
        ok = 0;
    }
    if (!test_tiff_one("bigtiff_rgb_24x16.tif",
                       "bigtiff_rgb_24x16.tif.rgb24")) {
        fprintf(stderr, "image_stream_test BigTIFF failed\n");
        ok = 0;
    }
    if (!test_tiff_one("packbits_rgb_24x16.tif",
                       "packbits_rgb_24x16.tif.rgb24")) {
        fprintf(stderr, "image_stream_test TIFF failed\n");
        ok = 0;
    }
    if (!test_jpeg()) {
        fprintf(stderr, "image_stream_test JPEG failed\n");
        ok = 0;
    }
    if (!test_open_large()) {
        fprintf(stderr, "image_stream_test large open failed\n");
        ok = 0;
    }
    if (!ok) {
        return 1;
    }
    printf("image_stream_test passed\n");
    return 0;
}
