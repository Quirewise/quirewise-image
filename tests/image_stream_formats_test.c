/* Image streaming tests for TIFF/BigTIFF, tiled large open, interlaced
 * PNG and exact PNG budget boundaries.  Split from image_stream_test.c
 * with shared helpers in image_stream_test_util.h. */
#include "image_stream_test_util.h"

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
static int test_tiff_orientation_auto(const char *name, uint32_t orientation)
{
    const uint32_t W = 24u, H = 16u;
    uint32_t dw = orientation >= 5u ? H : W;
    uint32_t dh = orientation >= 5u ? W : H;
    uint32_t expected_oa = orientation >= 2u ? orientation : 0u;
    size_t size = 0u;
    uint8_t *data = read_fixture(name, &size);
    MemReader r;
    QwImagePixelsReader pr;
    QwImagePixelsStreamSession *session = NULL;
    QwImagePixelsStreamRequest q;
    QwImagePixelsStreamPlan plan;
    QwImagePixels raw;
    QwImagePixels auto_img;
    QwImagePixelsStreamInfo si;
    QwImagePixelsStats ss;
    QwStatus st;
    uint32_t x, y;
    int ok = 1;

    if (data == NULL) {
        fprintf(stderr, "oriented tiff fixture unavailable: %s\n", name);
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.data = data; r.size = size;
    memset(&pr, 0, sizeof(pr));
    pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
    pr.read_at = mem_read;
    if (qwimage_pixels_stream_session_create(&pr, &session) != QW_STATUS_OK ||
        session == NULL) {
        fprintf(stderr, "oriented tiff session create failed %s\n", name);
        free(data);
        return 0;
    }
    /* RAW stored decode (orientation 1/untouched stored pixels). */
    request_init(&q);
    q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    q.orientation = QWIMAGE_ORIENTATION_POLICY_RAW;
    q.x = 0u; q.y = 0u; q.width = W; q.height = H;
    memset(&raw, 0, sizeof(raw));
    st = qwimage_pixels_stream_session_decode(session, &q, &raw, &si, &ss);
    if (st != QW_STATUS_OK || raw.pixels == NULL || raw.width != W ||
        raw.height != H || si.orientation_applied != 0u) {
        fprintf(stderr, "oriented tiff raw decode failed %s st=%d\n", name,
                (int)st);
        ok = 0;
    }
    /* AUTO display decode: request is in display space. */
    if (ok) {
        request_init(&q);
        q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
        q.orientation = QWIMAGE_ORIENTATION_POLICY_AUTO;
        q.x = 0u; q.y = 0u; q.width = dw; q.height = dh;
        q.out_width = dw; q.out_height = dh;
        memset(&plan, 0, sizeof(plan));
        st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
        if (st != QW_STATUS_OK || !plan.supported || plan.fallback != 0u ||
            plan.orientation_applied != expected_oa ||
            plan.source_width != dw || plan.source_height != dh ||
            plan.out_width != dw || plan.out_height != dh ||
            plan.working_bytes < (uint64_t)dw * dh * 4u) {
            fprintf(stderr,
                    "oriented tiff AUTO plan mismatch %s st=%d sup=%u fb=%u "
                    "oa=%u src=%ux%u out=%ux%u work=%" PRIu64 "\n",
                    name, (int)st, plan.supported, plan.fallback,
                    plan.orientation_applied, plan.source_width,
                    plan.source_height, plan.out_width, plan.out_height,
                    (unsigned long long)plan.working_bytes);
            ok = 0;
        }
        memset(&auto_img, 0, sizeof(auto_img));
        if (ok) {
            st = qwimage_pixels_stream_session_decode(session, &q, &auto_img,
                                                       &si, &ss);
            if (st != QW_STATUS_OK || auto_img.pixels == NULL ||
                auto_img.width != dw || auto_img.height != dh ||
                si.orientation_applied != expected_oa ||
                si.out_width != dw || si.out_height != dh) {
                fprintf(stderr,
                        "oriented tiff AUTO decode failed %s st=%d out=%ux%u "
                        "oa=%u\n",
                        name, (int)st, auto_img.width, auto_img.height,
                        si.orientation_applied);
                ok = 0;
            }
        }
        if (ok && auto_img.pixels != NULL) {
            for (y = 0u; y < dh && ok; ++y) {
                for (x = 0u; x < dw; ++x) {
                    uint32_t sx, sy;
                    const uint8_t *p =
                        auto_img.pixels + (size_t)y * auto_img.stride +
                        (size_t)x * 4u;
                    const uint8_t *e;
                    switch (orientation) {
                        case 1u: sx = x; sy = y; break;
                        case 2u: sx = W - 1u - x; sy = y; break;
                        case 3u: sx = W - 1u - x; sy = H - 1u - y; break;
                        case 4u: sx = x; sy = H - 1u - y; break;
                        case 5u: sx = y; sy = x; break;
                        case 6u: sx = y; sy = H - 1u - x; break;
                        case 7u: sx = W - 1u - y; sy = H - 1u - x; break;
                        default: sx = W - 1u - y; sy = x; break; /* 8 */
                    }
                    e = raw.pixels + (size_t)sy * raw.stride + (size_t)sx * 4u;
                    if (p[0] != e[0] || p[1] != e[1] || p[2] != e[2] ||
                        p[3] != e[3]) {
                        fprintf(stderr,
                                "oriented tiff AUTO pixel mismatch %s at %u,%u "
                                "(orientation %u)\n",
                                name, x, y, orientation);
                        ok = 0;
                        break;
                    }
                }
            }
        }
        free(auto_img.pixels);
        if (ok && orientation == 1u) {
            /* Upright TIFF must keep the normal 1:1 window/tile decode path
             * (historical regression: AUTO entered the oriented branch and
             * returned INVALID_ARGUMENT). */
            uint32_t tx, ty;
            request_init(&q);
            q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
            q.orientation = QWIMAGE_ORIENTATION_POLICY_AUTO;
            q.x = 4u; q.y = 3u; q.width = 8u; q.height = 8u;
            q.out_width = 8u; q.out_height = 8u;
            memset(&plan, 0, sizeof(plan));
            st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
            if (st != QW_STATUS_OK || !plan.supported ||
                plan.orientation_applied != 0u || plan.out_width != 8u ||
                plan.out_height != 8u) {
                fprintf(stderr, "upright tiff tile plan mismatch %s st=%d\n",
                        name, (int)st);
                ok = 0;
            }
            memset(&auto_img, 0, sizeof(auto_img));
            if (ok) {
                st = qwimage_pixels_stream_session_decode(session, &q,
                                                           &auto_img, &si, &ss);
                if (st != QW_STATUS_OK || auto_img.pixels == NULL ||
                    auto_img.width != 8u || auto_img.height != 8u ||
                    si.orientation_applied != 0u) {
                    fprintf(stderr, "upright tiff tile decode failed %s st=%d\n",
                            name, (int)st);
                    ok = 0;
                }
            }
            if (ok && auto_img.pixels != NULL) {
                for (ty = 0u; ty < 8u && ok; ++ty) {
                    for (tx = 0u; tx < 8u; ++tx) {
                        const uint8_t *p =
                            auto_img.pixels + (size_t)ty * auto_img.stride +
                            (size_t)tx * 4u;
                        const uint8_t *e =
                            raw.pixels + (size_t)(3u + ty) * raw.stride +
                            (size_t)(4u + tx) * 4u;
                        if (p[0] != e[0] || p[1] != e[1] || p[2] != e[2] ||
                            p[3] != e[3]) {
                            fprintf(stderr,
                                    "upright tiff tile pixel mismatch at %u,%u\n",
                                    tx, ty);
                            ok = 0;
                            break;
                        }
                    }
                }
            }
            free(auto_img.pixels);
        }
    }
    free(raw.pixels);
    qwimage_pixels_stream_session_release(session);
    free(data);
    return ok;
}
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
static int test_interlaced_fixture_one(const char *name, const char *refname,
                                       uint32_t rows)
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
    int ok = 1;
    uint32_t i;

    if (data == NULL || ref == NULL || ref_size != (size_t)W * H * 3u) {
        fprintf(stderr, "interlaced fixture %s/ref unavailable\n", name);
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
        fprintf(stderr, "interlaced fixture %s session create failed\n", name);
        free(data); free(ref);
        return 0;
    }
    request_init(&q);
    q.x = 0u; q.y = 0u; q.width = W; q.height = H;
    memset(&plan, 0, sizeof(plan));
    st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
    if (st != QW_STATUS_OK || !plan.supported ||
        plan.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
        plan.fallback != QWIMAGE_STREAM_FALLBACK_NONE ||
        plan.source_width != W || plan.source_height != H ||
        plan.output_bytes != (uint64_t)W * H * 4u ||
        plan.cold_rows_scanned != rows ||
        plan.warm_rows_scanned != rows) {
        fprintf(stderr, "interlaced fixture %s plan mismatch st=%d sup=%u "
                        "path=%u fb=%u rows=%llu warm=%llu\n", name, (int)st,
                plan.supported, plan.path, plan.fallback,
                (unsigned long long)plan.cold_rows_scanned,
                (unsigned long long)plan.warm_rows_scanned);
        ok = 0;
    }
    memset(&img, 0, sizeof(img));
    memset(&si, 0, sizeof(si));
    memset(&ss, 0, sizeof(ss));
    st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
    if (st != QW_STATUS_OK || img.pixels == NULL ||
        img.width != W || img.height != H ||
        img.size != (size_t)W * H * 4u ||
        si.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
        si.fallback != QWIMAGE_STREAM_FALLBACK_NONE ||
        si.rows_scanned != rows ||
        si.source_pixels_scanned != (uint64_t)W * H ||
        si.resumed != 0u || si.checkpoints != 0u) {
        fprintf(stderr, "interlaced fixture %s decode mismatch st=%d "
                        "pixels=%p %ux%u path=%u fb=%u rows=%llu srcpx=%llu\n",
                name, (int)st, (void *)img.pixels, img.width, img.height,
                si.path, si.fallback, (unsigned long long)si.rows_scanned,
                (unsigned long long)si.source_pixels_scanned);
        ok = 0;
    } else {
        for (i = 0u; i < W * H; ++i) {
            const uint8_t *rgba = img.pixels + (size_t)i * 4u;
            if (rgba[0] != ref[i * 3u] || rgba[1] != ref[i * 3u + 1u] ||
                rgba[2] != ref[i * 3u + 2u] || rgba[3] != 255u) {
                fprintf(stderr, "interlaced fixture %s pixel %u mismatch\n",
                        name, i);
                ok = 0;
                break;
            }
        }
    }
    qwimage_pixels_release(&img);

    /* Nearest-neighbour window from the same real Adam7 source. */
    if (ok) {
        uint32_t x = 3u, y = 2u, ww = 7u, hh = 6u, ow = 5u, oh = 4u;
        uint32_t ox, oy;
        request_init(&q);
        q.x = x; q.y = y; q.width = ww; q.height = hh;
        q.out_width = ow; q.out_height = oh;
        memset(&img, 0, sizeof(img));
        memset(&si, 0, sizeof(si));
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_OK || img.pixels == NULL ||
            img.width != ow || img.height != oh ||
            si.rows_scanned != rows ||
            si.source_pixels_scanned != (uint64_t)W * H) {
            fprintf(stderr, "interlaced fixture %s window decode mismatch "
                            "st=%d %ux%u rows=%llu\n", name, (int)st,
                    img.width, img.height,
                    (unsigned long long)si.rows_scanned);
            ok = 0;
        } else {
            for (oy = 0u; oy < oh && ok; ++oy) {
                uint32_t py = (uint32_t)(((uint64_t)2u * oy + 1u) * hh /
                                         ((uint64_t)2u * oh));
                for (ox = 0u; ox < ow; ++ox) {
                    uint32_t px = (uint32_t)(((uint64_t)2u * ox + 1u) * ww /
                                             ((uint64_t)2u * ow));
                    const uint8_t *e = ref +
                        (((size_t)(y + py) * W + (x + px)) * 3u);
                    const uint8_t *g = img.pixels +
                        ((size_t)oy * ow + ox) * 4u;
                    if (g[0] != e[0] || g[1] != e[1] || g[2] != e[2] ||
                        g[3] != 255u) {
                        fprintf(stderr, "interlaced fixture %s window pixel "
                                        "(%u,%u) mismatch\n", name, ox, oy);
                        ok = 0;
                        break;
                    }
                }
            }
        }
        qwimage_pixels_release(&img);
    }
    qwimage_pixels_stream_session_release(session);
    free(data); free(ref);
    if (ok) {
        printf("interlaced PNG fixture %s: native stream rows=%u pixels ok\n",
               name, rows);
    }
    return ok;
}
static int test_interlaced_png_stream(void)
{
    const uint32_t w = 6000u, h = 4000u, ow = 1920u, oh = 1080u;
    const uint64_t out_bytes = (uint64_t)ow * oh * 4u;
    const uint64_t rows = 7500u;
    const uint64_t mib128 = UINT64_C(128) * 1024u * 1024u;
    const uint64_t mib256 = UINT64_C(256) * 1024u * 1024u;
    size_t size = 0u;
    uint8_t *bytes = make_png_interlaced_header(w, h, &size);
    MemReader r;
    QwImagePixelsReader pr;
    QwImagePixelsStreamRequest q;
    QwImagePixelsStreamPlan plan;
    QwImagePixelsStreamSession *session = NULL;
    QwImagePixels img;
    QwImagePixelsStreamInfo si;
    QwImagePixelsStats ss;
    QwStatus st;
    int ok = 1;

    if (bytes == NULL || size == 0u) {
        fprintf(stderr, "interlaced PNG header fixture failed\n");
        free(bytes);
        return 0;
    }
    memset(&r, 0, sizeof(r));
    r.data = bytes; r.size = size;
    memset(&pr, 0, sizeof(pr));
    pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
    pr.read_at = mem_read;
    request_init(&q);
    q.x = 0u; q.y = 0u; q.width = w; q.height = h;
    q.out_width = ow; q.out_height = oh;
    q.sampling = 2u;
    q.scale_num = 1080u; q.scale_den = 4000u;
    q.scale_origin_x = -150; q.scale_origin_y = 0;
    memset(&plan, 0, sizeof(plan));
    st = qwimage_pixels_stream_plan_from(&pr, NULL, &q, &plan);
    if (st != QW_STATUS_OK || !plan.supported ||
        plan.path != QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN ||
        plan.fallback != QWIMAGE_STREAM_FALLBACK_NONE ||
        plan.source_width != w || plan.source_height != h ||
        plan.output_bytes != out_bytes ||
        plan.working_bytes != qwpng_stream_working_bytes(w, h, 3u, 8u) ||
        plan.cold_rows_scanned != rows ||
        plan.warm_rows_scanned != rows ||
        plan.session_bytes == 0u ||
        plan.index_limit_bytes != qwpng_stream_index_limit_bytes()) {
        fprintf(stderr, "interlaced PNG native plan mismatch st=%d sup=%u "
                        "path=%u fb=%u out=%llu work=%llu rows=%llu/%llu\n",
                (int)st, plan.supported, plan.path, plan.fallback,
                (unsigned long long)plan.output_bytes,
                (unsigned long long)plan.working_bytes,
                (unsigned long long)plan.cold_rows_scanned,
                (unsigned long long)plan.warm_rows_scanned);
        ok = 0;
    }
    if (plan.session_bytes + plan.index_limit_bytes + plan.working_bytes +
            plan.output_bytes > mib128) {
        fprintf(stderr, "interlaced PNG streaming plan exceeds 128 MiB\n");
        ok = 0;
    }
    if (plan.fallback_peak_bytes > mib128 &&
        plan.fallback_peak_bytes <= mib256) {
        /* The explicit whole-frame fallback remains a higher-cost comparison
         * figure, but is never chosen for this static Adam7 source now. */
    } else {
        fprintf(stderr, "interlaced PNG fallback comparison arithmetic "
                        "changed: %llu\n",
                (unsigned long long)plan.fallback_peak_bytes);
        ok = 0;
    }
    if (qwimage_pixels_stream_session_create(&pr, &session) == QW_STATUS_OK &&
        session != NULL) {
        memset(&plan, 0, sizeof(plan));
        st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
        if (st != QW_STATUS_OK || !plan.supported || plan.fallback != 0u ||
            plan.cold_rows_scanned != rows ||
            plan.warm_rows_scanned != rows) {
            fprintf(stderr, "interlaced PNG warm plan mismatch st=%d sup=%u "
                            "fb=%u rows=%llu/%llu\n", (int)st, plan.supported,
                    plan.fallback,
                    (unsigned long long)plan.cold_rows_scanned,
                    (unsigned long long)plan.warm_rows_scanned);
            ok = 0;
        }
        memset(&img, 0, sizeof(img));
        memset(&si, 0, sizeof(si));
        memset(&ss, 0, sizeof(ss));
        q.max_working_bytes = (size_t)mib256;
        q.max_output_bytes = mib256;
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_ERR_FORMAT || img.pixels != NULL ||
            si.fallback != QWIMAGE_STREAM_FALLBACK_NONE) {
            fprintf(stderr, "interlaced malformed fixture mismatch st=%d "
                            "pixels=%p fb=%u\n", (int)st,
                    (void *)img.pixels, si.fallback);
            ok = 0;
        }
        qwimage_pixels_release(&img);
        qwimage_pixels_stream_session_release(session);
        session = NULL;
    } else {
        fprintf(stderr, "interlaced PNG session create failed\n");
        ok = 0;
    }
    free(bytes);
    if (ok) {
        printf("interlaced PNG 6000x4000 fit plan: native, need=%llu (<128MiB), "
               "invalid fixture refused without pixels\n",
               (unsigned long long)(plan.session_bytes +
                                    plan.index_limit_bytes +
                                    plan.working_bytes + out_bytes));
    }
    if (!test_interlaced_fixture_one("png_interlaced_24x16.png",
                                     "png_interlaced_24x16.png.rgb24", 30u)) ok = 0;
    if (!test_interlaced_fixture_one("png_interlaced_gray4_24x16.png",
                                     "png_interlaced_gray4_24x16.png.rgb24", 30u)) ok = 0;
    return ok;
}
static int test_png_budget_exact_boundary(void)
{
    const uint32_t w = 300u, h = 200u;
    size_t size = 0u;
    uint8_t *png = make_png(w, h, 0, &size);
    MemReader r;
    QwImagePixelsReader pr;
    QwImagePixelsStreamSession *session = NULL;
    QwImagePixelsStreamRequest q;
    QwImagePixelsStreamPlan plan;
    QwImagePixels img;
    QwImagePixelsStreamInfo si;
    QwImagePixelsStats ss;
    QwStatus st;
    size_t served_before;
    int ok = 1;

    if (png == NULL) return 0;
    memset(&r, 0, sizeof(r));
    r.data = png; r.size = size;
    memset(&pr, 0, sizeof(pr));
    pr.struct_size = sizeof(pr); pr.context = &r; pr.size = size;
    pr.read_at = mem_read;
    if (qwimage_pixels_stream_session_create(&pr, &session) != QW_STATUS_OK ||
        session == NULL) {
        free(png);
        return 0;
    }
    request_init(&q);
    q.x = 0u; q.y = 0u; q.width = w; q.height = h;
    memset(&plan, 0, sizeof(plan));
    st = qwimage_pixels_stream_plan_from(&pr, session, &q, &plan);
    if (st != QW_STATUS_OK || !plan.supported || plan.working_bytes == 0u) {
        fprintf(stderr, "exact budget plan failed st=%d sup=%u work=%llu\n",
                (int)st, plan.supported,
                (unsigned long long)plan.working_bytes);
        ok = 0;
    } else {
        q.max_output_bytes = plan.output_bytes;
        q.max_working_bytes = (size_t)(plan.working_bytes - 1u);
        memset(&img, 0, sizeof(img));
        memset(&si, 0, sizeof(si));
        memset(&ss, 0, sizeof(ss));
        served_before = r.served;
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_ERR_RESOURCE_LIMIT || img.pixels != NULL ||
            si.fallback != QWIMAGE_STREAM_FALLBACK_BUDGET_WORKING ||
            r.served != served_before) {
            fprintf(stderr, "exact working budget need-1 mismatch st=%d "
                            "pixels=%p fb=%u read=%zu->%zu\n",
                    (int)st, (void *)img.pixels, si.fallback,
                    served_before, r.served);
            ok = 0;
        }
        q.max_working_bytes = (size_t)plan.working_bytes;
        memset(&img, 0, sizeof(img));
        st = qwimage_pixels_stream_session_decode(session, &q, &img, &si, &ss);
        if (st != QW_STATUS_OK || img.pixels == NULL || img.width != w ||
            img.height != h) {
            fprintf(stderr, "exact working budget decode failed st=%d "
                            "pixels=%p %ux%u\n", (int)st, (void *)img.pixels,
                    img.width, img.height);
            ok = 0;
        }
        free(img.pixels);
    }
    qwimage_pixels_stream_session_release(session);
    free(png);
    if (ok) printf("png working budget exact boundary ok\n");
    return ok;
}

int main(void)
{
    int ok = 1;
    if (!test_tiff_one("bigtiff_rgb_24x16.tif",
                       "bigtiff_rgb_24x16.tif.rgb24")) {
        fprintf(stderr, "image_stream_formats_test BigTIFF failed\n");
        ok = 0;
    }
    if (!test_tiff_one("packbits_rgb_24x16.tif",
                       "packbits_rgb_24x16.tif.rgb24")) {
        fprintf(stderr, "image_stream_formats_test TIFF failed\n");
        ok = 0;
    }
    if (!test_tiff_orientation_auto("tiff_orient3_24x16.tif", 3u)) {
        fprintf(stderr, "image_stream_formats_test oriented TIFF 3 failed\n");
        ok = 0;
    }
    if (!test_tiff_orientation_auto("tiff_orient6_24x16.tif", 6u)) {
        fprintf(stderr, "image_stream_formats_test oriented TIFF 6 failed\n");
        ok = 0;
    }
    if (!test_tiff_orientation_auto("tiff_orient1_24x16.tif", 1u)) {
        fprintf(stderr, "image_stream_formats_test upright TIFF tile failed\n");
        ok = 0;
    }
    if (!test_tiff_orientation_auto("tiff_orient2_24x16.tif", 2u) ||
        !test_tiff_orientation_auto("tiff_orient4_24x16.tif", 4u) ||
        !test_tiff_orientation_auto("tiff_orient5_24x16.tif", 5u) ||
        !test_tiff_orientation_auto("tiff_orient7_24x16.tif", 7u) ||
        !test_tiff_orientation_auto("tiff_orient8_24x16.tif", 8u)) {
        fprintf(stderr, "image_stream_formats_test oriented TIFF 2/4/5/7/8 failed\n");
        ok = 0;
    }
    if (!test_open_large()) {
        fprintf(stderr, "image_stream_formats_test large open failed\n");
        ok = 0;
    }
    if (!test_interlaced_png_stream()) {
        fprintf(stderr, "image_stream_formats_test interlaced PNG stream failed\n");
        ok = 0;
    }
    if (!test_png_budget_exact_boundary()) {
        fprintf(stderr, "image_stream_formats_test PNG exact budget failed\n");
        ok = 0;
    }
    if (!ok) {
        return 1;
    }
    printf("image_stream_formats_test passed\n");
    return 0;
}
