/* Image streaming tests: PNG plan/session wiring, BMP direct row seeking
 * (24/32-bit, both row orders, row padding, sampling 1 and 2), JPEG
 * streaming, budget negatives, cancellation and fallback diagnostics.
 * TIFF/large/interlaced cases live in image_stream_formats_test.c; shared
 * helpers live in image_stream_test_util.h. */
#include "image_stream_test_util.h"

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

    /* APNG remains an explicit fallback.  A static Adam7 stream is now a
     * native path; an IHDR-only interlace flag over non-Adam7 IDAT data must
     * plan native but fail FORMAT without publishing pixels. */
    {
        int mode;
        for (mode = 1; mode <= 2; ++mode) {
            size_t size = 0u;
            uint8_t *bad = make_png(W, H, mode, &size);
            MemReader br;
            uint32_t want = mode == 1 ? QWIMAGE_STREAM_FALLBACK_NONE
                                      : QWIMAGE_STREAM_FALLBACK_FRAME_KIND;
            uint32_t want_supported = mode == 1 ? 1u : 0u;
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
            if (st != QW_STATUS_OK ||
                plan.supported != want_supported || plan.fallback != want ||
                (mode == 1 &&
                 (plan.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
                  plan.source_width != W || plan.source_height != H ||
                  plan.output_bytes != (uint64_t)W * H * 4u)) ||
                (mode == 2 &&
                 (plan.fallback_input_bytes != size ||
                  plan.fallback_output_bytes != (uint64_t)W * H * 4u))) {
                fprintf(stderr, "mode %d plan mismatch st=%d sup=%u "
                                "fb=%u want=%u path=%u\n", mode, (int)st,
                        plan.supported, plan.fallback, want, plan.path);
                ok = 0;
            }
            /* Session create succeeds for both; mode 1 fails pixel decode as
             * malformed Adam7, mode 2 reports the APNG fallback. */
            if (qwimage_pixels_stream_session_create(&pr, &session) ==
                QW_STATUS_OK && session != NULL) {
                memset(&img, 0, sizeof(img));
                memset(&si, 0, sizeof(si));
                st = qwimage_pixels_stream_session_decode(session, &q, &img,
                                                          &si, &ss);
                if ((mode == 1 && st != QW_STATUS_ERR_FORMAT) ||
                    (mode == 2 && st != QW_STATUS_ERR_UNSUPPORTED) ||
                    img.pixels != NULL || si.fallback != want) {
                    fprintf(stderr, "mode %d decode mismatch st=%d "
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
    if (!test_jpeg()) {
        fprintf(stderr, "image_stream_test JPEG failed\n");
        ok = 0;
    }
    if (!ok) {
        return 1;
    }
    printf("image_stream_test passed\n");
    return 0;
}
