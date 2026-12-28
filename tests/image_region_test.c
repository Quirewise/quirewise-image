/* M6-2 region API: decode-then-crop only; rectangle validation; budget
 * pre-flight before any codec allocation; byte-exact crop of a full decode
 * for PNG/APNG (incl. generated cover), GIF, animated WebP, TIFF pages and
 * JPEG with EXIF orientation (RAW and AUTO policies). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/pixels.h"

#ifndef QUIREWISE_IMAGE_REGION_DATA_DIR
#define QUIREWISE_IMAGE_REGION_DATA_DIR "tests/data/formats"
#endif
#ifndef QUIREWISE_IMAGE_REGION_WEBP_DIR
#define QUIREWISE_IMAGE_REGION_WEBP_DIR "tests/data/webp"
#endif

static int failures = 0;
static int checks = 0;

#define CHECK(cond, label) do {                                               \
    checks++;                                                                 \
    if (!(cond)) {                                                            \
        failures++;                                                           \
        fprintf(stderr, "FAIL %s\n", (label));                                \
    }                                                                         \
} while (0)

static unsigned char *read_file(const char *dir, const char *name, size_t *n)
{
    char path[1024];
    FILE *f;
    long len;
    unsigned char *d;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = (unsigned char *)malloc(len > 0 ? (size_t)len : 1u);
    if (!d) { fclose(f); return NULL; }
    if (len > 0 && fread(d, 1, (size_t)len, f) != (size_t)len) {
        fclose(f); free(d); return NULL;
    }
    fclose(f);
    *n = (size_t)len;
    return d;
}

static QwImagePixels make_rgba(uint32_t w, uint32_t h)
{
    QwImagePixels img;
    size_t i, n = (size_t)w * h;
    img.pixels = (uint8_t *)malloc(n * 4u);
    img.size = n * 4u;
    img.stride = (size_t)w * 4u;
    img.width = w;
    img.height = h;
    img.format = QWIMAGE_PIXEL_RGBA32;
    for (i = 0u; i < n; ++i) {
        img.pixels[i * 4u] = (uint8_t)(i * 7u + 1u);
        img.pixels[i * 4u + 1u] = (uint8_t)(i * 13u + 2u);
        img.pixels[i * 4u + 2u] = (uint8_t)(i * 29u + 3u);
        img.pixels[i * 4u + 3u] = (uint8_t)((i % 5u) * 63u);
    }
    return img;
}

static uint8_t *to_rgba(const QwImagePixels *img)
{
    size_t n = (size_t)img->width * img->height;
    uint8_t *d = (uint8_t *)malloc(n * 4u);
    uint32_t y, x;
    for (y = 0u; y < img->height; ++y) {
        unsigned char *row = d + (size_t)y * img->width * 4u;
        const unsigned char *s = img->pixels + (size_t)y * img->stride;
        for (x = 0u; x < img->width; ++x) {
            if (img->format == QWIMAGE_PIXEL_RGBA32) {
                memcpy(row + x * 4u, s + (size_t)x * 4u, 4u);
            } else if (img->format == QWIMAGE_PIXEL_RGB24) {
                memcpy(row + x * 4u, s + (size_t)x * 3u, 3u);
                row[x * 4u + 3u] = 255u;
            } else {
                row[x * 4u] = row[x * 4u + 1u] = row[x * 4u + 2u] = s[x];
                row[x * 4u + 3u] = 255u;
            }
        }
    }
    return d;
}

/* ------------------------------------------------------- EXIF orientation -- */

static void insert_exif_orientation(unsigned char **jpeg, size_t *size,
                                    uint32_t orientation)
{
    unsigned char exif[32];
    unsigned char *out;
    size_t n = *size;
    exif[0] = 'E'; exif[1] = 'x'; exif[2] = 'i'; exif[3] = 'f';
    exif[4] = 0; exif[5] = 0;
    exif[6] = 'I'; exif[7] = 'I'; exif[8] = 42; exif[9] = 0;
    exif[10] = 8; exif[11] = 0; exif[12] = 0; exif[13] = 0;
    exif[14] = 1; exif[15] = 0;
    exif[16] = 0x12; exif[17] = 0x01;
    exif[18] = 3; exif[19] = 0;
    exif[20] = 1; exif[21] = 0; exif[22] = 0; exif[23] = 0;
    exif[24] = (unsigned char)(orientation & 0xffu); exif[25] = 0;
    exif[26] = 0; exif[27] = 0;
    exif[28] = 0; exif[29] = 0; exif[30] = 0; exif[31] = 0;
    out = (unsigned char *)malloc(n + 36u);
    if (!out) return;
    memcpy(out, *jpeg, 2u);
    out[2] = 0xffu; out[3] = 0xe1u;
    out[4] = 0x00u; out[5] = 0x22u;
    memcpy(out + 6u, exif, 32u);
    memcpy(out + 38u, *jpeg + 2u, n - 2u);
    free(*jpeg);
    *jpeg = out;
    *size = n + 36u;
}

/* ---------------------------------------------------------- cover APNG ----- */

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t c = 0xffffffffu;
    size_t i;
    int k;
    for (i = 0u; i < n; ++i) {
        c ^= p[i];
        for (k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return c ^ 0xffffffffu;
}

static size_t add_chunk(uint8_t *dst, size_t pos, const char type[4],
                        const uint8_t *data, size_t len)
{
    put_be32(dst + pos, (uint32_t)len);
    memcpy(dst + pos + 4u, type, 4u);
    if (len) memcpy(dst + pos + 8u, data, len);
    put_be32(dst + pos + 8u + len, crc32_of(dst + pos + 4u, 4u + len));
    return pos + 12u + len;
}

/* Build a cover APNG: default IDAT is outside the animation, then two full
 * canvas animation frames (fcTL + fdAT each) reuse the same zlib IDAT stream.
 * Delay 100 ms and 300 ms, dispose none, blend source. */
static uint8_t *make_cover_apng(size_t *out_size)
{
    QwImagePixels cover = make_rgba(8u, 6u);
    uint8_t *png = NULL, *idat = NULL, *out = NULL;
    size_t png_size = 0u, idat_len = 0u, idat_cap = 0u, pos, i;
    size_t cap;
    uint8_t actl[8], fctl[26];
    if (qwimage_pixels_encode(&cover, QWIMAGE_ENCODE_PNG, &png, &png_size) !=
        QW_STATUS_OK || png == NULL) {
        free(cover.pixels);
        return NULL;
    }
    free(cover.pixels);
    for (i = 8u; i + 12u <= png_size;) {
        uint32_t len = get_be32(png + i);
        if ((size_t)len > png_size - i - 12u) break;
        if (memcmp(png + i + 4u, "IDAT", 4u) == 0) {
            if (idat_len + len > idat_cap) {
                size_t nc = (idat_len + len) * 2u + 16u;
                uint8_t *np = (uint8_t *)realloc(idat, nc);
                if (!np) { free(idat); free(png); return NULL; }
                idat = np; idat_cap = nc;
            }
            memcpy(idat + idat_len, png + i + 8u, len);
            idat_len += len;
        }
        i += 12u + len;
        if (memcmp(png + i - len - 8u + 4u, "IEND", 4u) == 0) break;
    }
    if (idat_len == 0u) { free(idat); free(png); return NULL; }
    cap = png_size + idat_len * 2u + 1024u;
    out = (uint8_t *)malloc(cap);
    if (!out) { free(idat); free(png); return NULL; }
    memcpy(out, png, 8u);
    pos = 8u;
    pos = add_chunk(out, pos, "IHDR", png + 16u, 13u);
    put_be32(actl, 2u); put_be32(actl + 4u, 1u);
    pos = add_chunk(out, pos, "acTL", actl, 8u);
    pos = add_chunk(out, pos, "IDAT", idat, idat_len);
    memset(fctl, 0, sizeof(fctl));
    put_be32(fctl + 4u, 8u); put_be32(fctl + 8u, 6u);
    fctl[21] = 1u; fctl[23] = 10u;               /* delay 1/10 s */
    pos = add_chunk(out, pos, "fcTL", fctl, 26u);
    {
        uint8_t *fd = (uint8_t *)malloc(4u + idat_len);
        if (!fd) { free(out); free(idat); free(png); return NULL; }
        put_be32(fd, 1u); memcpy(fd + 4u, idat, idat_len);
        pos = add_chunk(out, pos, "fdAT", fd, 4u + idat_len);
        put_be32(fctl, 2u); fctl[21] = 3u;        /* delay 3/10 s */
        pos = add_chunk(out, pos, "fcTL", fctl, 26u);
        put_be32(fd, 3u);
        pos = add_chunk(out, pos, "fdAT", fd, 4u + idat_len);
        free(fd);
    }
    pos = add_chunk(out, pos, "IEND", NULL, 0u);
    free(idat); free(png);
    *out_size = pos;
    return out;
}

/* ------------------------------------------------------------ rectangles -- */

static void check_one_rect(const char *label, const uint8_t *data, size_t size,
                           uint32_t frame, uint32_t policy,
                           const uint8_t *full_rgba, uint32_t dw, uint32_t dh,
                           uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh)
{
    QwImagePixelsRegionRequest req;
    QwImagePixels out;
    QwImagePixelsRegionInfo ri;
    QwImagePixelsStats stats;
    QwStatus st;
    uint32_t y;
    int same = 1;
    qwimage_pixels_region_request_init(&req);
    req.frame_index = frame;
    req.orientation = policy;
    req.x = rx; req.y = ry; req.width = rw; req.height = rh;
    memset(&out, 0, sizeof(out));
    memset(&ri, 0, sizeof(ri));
    memset(&stats, 0, sizeof(stats));
    st = qwimage_pixels_decode_region_ex(data, size, &req, &out, &ri, &stats);
    CHECK(st == QW_STATUS_OK && out.width == rw && out.height == rh &&
              out.stride == (size_t)rw * 4u && out.size == (size_t)rw * rh * 4u &&
              out.format == QWIMAGE_PIXEL_RGBA32 && out.pixels != NULL &&
              ri.path == QWIMAGE_REGION_PATH_FULL_DECODE_THEN_CROP &&
              ri.width == rw && ri.height == rh &&
              ri.source_width == dw && ri.source_height == dh &&
              ri.colour_policy == 0u && stats.decode_calls == 1u &&
              stats.output_pixels == (uint64_t)rw * rh &&
              stats.output_bytes == (uint64_t)out.size &&
              stats.peak_scratch_bytes == UINT64_MAX &&
              (stats.flags & QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN) != 0u &&
              (stats.flags & QWIMAGE_PIXELS_STATS_INPUT_EXACT) == 0u,
          label);
    if (st != QW_STATUS_OK) return;
    for (y = 0u; y < rh && same; ++y) {
        if (memcmp(out.pixels + (size_t)y * rw * 4u,
                   full_rgba + ((size_t)(ry + y) * dw + rx) * 4u,
                   (size_t)rw * 4u) != 0)
            same = 0;
    }
    CHECK(same, label);
    qwimage_pixels_release(&out);
}

static void check_region_rects(const char *label, const uint8_t *data,
                               size_t size, uint32_t frame, uint32_t policy)
{
    QwImagePixelsInfo info;
    QwImagePixelsFrameInfo fi;
    QwImagePixels full;
    uint8_t *rgba;
    QwStatus st;
    uint32_t dw, dh;
    int use_display;
    memset(&info, 0, sizeof(info));
    st = qwimage_pixels_info(data, size, &info);
    CHECK(st == QW_STATUS_OK && info.detect == QWIMAGE_DETECT_SUPPORTED, label);
    if (st != QW_STATUS_OK || info.detect != QWIMAGE_DETECT_SUPPORTED) return;
    memset(&fi, 0, sizeof(fi));
    st = qwimage_pixels_frame_info(data, size,
                                   frame == QWIMAGE_PIXELS_DEFAULT_FRAME
                                       ? (size_t)QWIMAGE_PIXELS_DEFAULT_FRAME
                                       : (size_t)frame, &fi);
    CHECK(st == QW_STATUS_OK, label);
    if (st != QW_STATUS_OK) return;
    use_display = policy == QWIMAGE_ORIENTATION_POLICY_AUTO ||
                  info.orientation_applied != 0u;
    if (use_display) { dw = fi.width; dh = fi.height; }
    else { dw = fi.stored_width; dh = fi.stored_height; }
    memset(&full, 0, sizeof(full));
    if (frame == QWIMAGE_PIXELS_DEFAULT_FRAME)
        st = qwimage_pixels_decode(data, size, &full);
    else
        st = qwimage_pixels_decode_frame(data, size, frame, &full);
    CHECK(st == QW_STATUS_OK, label);
    if (st != QW_STATUS_OK) return;
    if (policy == QWIMAGE_ORIENTATION_POLICY_AUTO && info.orientation >= 2u &&
        info.orientation_applied == 0u)
        CHECK(qwimage_pixels_apply_orientation(&full, info.orientation) ==
                  QW_STATUS_OK, label);
    CHECK(full.width == dw && full.height == dh, label);
    rgba = to_rgba(&full);
    check_one_rect(label, data, size, frame, policy, rgba, dw, dh, 0u, 0u, dw, dh);
    check_one_rect(label, data, size, frame, policy, rgba, dw, dh, 0u, 0u, 1u, 1u);
    check_one_rect(label, data, size, frame, policy, rgba, dw, dh, dw - 1u,
                   dh - 1u, 1u, 1u);
    check_one_rect(label, data, size, frame, policy, rgba, dw, dh, dw / 4u,
                   dh / 3u, dw / 2u ? dw / 2u : 1u, dh / 2u ? dh / 2u : 1u);
    free(rgba);
    qwimage_pixels_release(&full);
}

static void check_composed(const char *label, const uint8_t *data, size_t size,
                           uint32_t frame, uint64_t expected)
{
    QwImagePixelsRegionRequest req;
    QwImagePixels out;
    QwImagePixelsRegionInfo ri;
    QwImagePixelsStats stats;
    QwStatus st;
    qwimage_pixels_region_request_init(&req);
    req.frame_index = frame;
    req.width = 1u; req.height = 1u;
    st = qwimage_pixels_decode_region_ex(data, size, &req, &out, &ri, &stats);
    if (!(st == QW_STATUS_OK && stats.composed_frames == expected))
        fprintf(stderr, "  composed: st=%d expected=%llu actual=%llu\n",
                (int)st, (unsigned long long)expected,
                (unsigned long long)stats.composed_frames);
    CHECK(st == QW_STATUS_OK && stats.composed_frames == expected &&
              stats.decode_calls == 1u, label);
    if (st == QW_STATUS_OK) qwimage_pixels_release(&out);
}

/* --------------------------------------------------------------- fixtures -- */

static void test_region_fixtures(void)
{
    size_t n = 0u;
    unsigned char *d;
    QwImagePixelsInfo info;

    d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR,
                  "png_gray_alpha_24x16.png", &n);
    CHECK(d != NULL, "png region fixture readable");
    if (d) {
        check_region_rects("png gray+alpha region == crop", d, n, 0u,
                           QWIMAGE_ORIENTATION_POLICY_RAW);
        check_region_rects("png default sentinel region == crop", d, n,
                           QWIMAGE_PIXELS_DEFAULT_FRAME,
                           QWIMAGE_ORIENTATION_POLICY_RAW);
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR, "png_rgb16_24x16.png", &n);
    if (d) {
        check_region_rects("png 16-bit source region == crop", d, n, 0u,
                           QWIMAGE_ORIENTATION_POLICY_RAW);
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR, "apng_3frame_16x8.apng", &n);
    if (d) {
        uint32_t f;
        memset(&info, 0, sizeof(info));
        CHECK(qwimage_pixels_info(d, n, &info) == QW_STATUS_OK &&
                  info.frame_count == 3u, "apng region fixture facts");
        for (f = 0u; f < 3u; ++f)
            check_region_rects("apng frame region == crop", d, n, f,
                               QWIMAGE_ORIENTATION_POLICY_RAW);
        check_composed("apng frame 1 stats.composed_frames == 2 (measured)",
                       d, n, 1u, 2u);
        check_composed("apng frame 2 stats.composed_frames == 3 (measured)",
                       d, n, 2u, 3u);
        check_region_rects("apng default sentinel region", d, n,
                           QWIMAGE_PIXELS_DEFAULT_FRAME,
                           QWIMAGE_ORIENTATION_POLICY_RAW);
        check_composed("apng default sentinel composed_frames == 0 (still decode path)",
                       d, n, QWIMAGE_PIXELS_DEFAULT_FRAME, 0u);
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR, "gif_dispose_4x4.gif", &n);
    if (d) {
        uint32_t f;
        for (f = 0u; f < 4u; ++f)
            check_region_rects("gif RGBA region == crop", d, n, f,
                               QWIMAGE_ORIENTATION_POLICY_RAW);
        check_composed("gif frame 3 stats.composed_frames == 4 (measured)",
                       d, n, 3u, 4u);
        check_region_rects("gif default sentinel region", d, n,
                           QWIMAGE_PIXELS_DEFAULT_FRAME,
                           QWIMAGE_ORIENTATION_POLICY_RAW);
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_REGION_WEBP_DIR, "anim_blend_dispose.webp", &n);
    if (d) {
        uint32_t f;
        memset(&info, 0, sizeof(info));
        CHECK(qwimage_pixels_info(d, n, &info) == QW_STATUS_OK &&
                  info.detect == QWIMAGE_DETECT_SUPPORTED &&
                  info.frame_count >= 2u, "webp anim region fixture facts");
        for (f = 0u; f < info.frame_count && f < 8u; ++f)
            check_region_rects("webp animation frame region == crop", d, n, f,
                               QWIMAGE_ORIENTATION_POLICY_RAW);
        if (info.frame_count > 1u)
            check_composed("webp last animation frame composed_frames == frame_count",
                           d, n, (uint32_t)info.frame_count - 1u,
                           (uint64_t)info.frame_count);
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR,
                  "tiff_multipage_24x16.tif", &n);
    if (d) {
        memset(&info, 0, sizeof(info));
        CHECK(qwimage_pixels_info(d, n, &info) == QW_STATUS_OK &&
                  info.frame_count == 2u, "tiff multipage region fixture facts");
        check_region_rects("tiff page 0 region == crop", d, n, 0u,
                           QWIMAGE_ORIENTATION_POLICY_RAW);
        check_region_rects("tiff page 1 region == crop", d, n, 1u,
                           QWIMAGE_ORIENTATION_POLICY_RAW);
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR,
                  "tiff_orient6_24x16.tif", &n);
    if (d) {
        memset(&info, 0, sizeof(info));
        CHECK(qwimage_pixels_info(d, n, &info) == QW_STATUS_OK &&
                  info.orientation == 6u && info.orientation_applied == 1u,
              "tiff orient6 region fixture facts");
        check_region_rects("tiff orient6 region (decoder-applied orientation)",
                           d, n, 0u, QWIMAGE_ORIENTATION_POLICY_RAW);
        free(d);
    }
    {
        uint8_t *apng = make_cover_apng(&n);
        CHECK(apng != NULL, "generated cover APNG");
        if (apng) {
            memset(&info, 0, sizeof(info));
            CHECK(qwimage_pixels_info(apng, n, &info) == QW_STATUS_OK &&
                      info.detect == QWIMAGE_DETECT_SUPPORTED &&
                      strcmp(info.format, "apng") == 0 && info.has_cover == 1u &&
                      info.frame_count == 2u &&
                      info.animation_frame_count == 2u &&
                      info.default_role == QWIMAGE_DEFAULT_COVER,
                  "generated cover APNG info");
            check_region_rects("cover APNG default sentinel region == crop", apng,
                               n, QWIMAGE_PIXELS_DEFAULT_FRAME,
                               QWIMAGE_ORIENTATION_POLICY_RAW);
            check_composed("cover APNG default sentinel composed_frames == 0",
                           apng, n, QWIMAGE_PIXELS_DEFAULT_FRAME, 0u);
            check_region_rects("cover APNG animation frame 0 region", apng, n, 0u,
                               QWIMAGE_ORIENTATION_POLICY_RAW);
            check_region_rects("cover APNG animation frame 1 region", apng, n, 1u,
                               QWIMAGE_ORIENTATION_POLICY_RAW);
            check_composed("cover APNG frame 1 composed_frames == 2", apng, n,
                           1u, 2u);
            free(apng);
        }
    }
    {
        QwImagePixels rgb;
        uint8_t *enc = NULL, *exif = NULL;
        size_t enc_size = 0u, exif_size = 0u;
        uint32_t x, y;
        rgb.width = 32u; rgb.height = 20u;
        rgb.stride = 32u * 3u;
        rgb.size = (size_t)rgb.stride * 20u;
        rgb.format = QWIMAGE_PIXEL_RGB24;
        rgb.pixels = (uint8_t *)malloc(rgb.size);
        for (y = 0u; y < 20u; ++y)
            for (x = 0u; x < 32u; ++x) {
                rgb.pixels[(size_t)y * rgb.stride + x * 3u] = (uint8_t)(x * 7u);
                rgb.pixels[(size_t)y * rgb.stride + x * 3u + 1u] = (uint8_t)(y * 11u);
                rgb.pixels[(size_t)y * rgb.stride + x * 3u + 2u] = 120u;
            }
        if (qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_JPEG, &enc, &enc_size) ==
            QW_STATUS_OK) {
            exif = (uint8_t *)malloc(enc_size);
            memcpy(exif, enc, enc_size);
            exif_size = enc_size;
            insert_exif_orientation(&exif, &exif_size, 6u);
            memset(&info, 0, sizeof(info));
            CHECK(qwimage_pixels_info(exif, exif_size, &info) == QW_STATUS_OK &&
                      info.orientation == 6u && info.width == 32u &&
                      info.height == 20u && info.display_width == 20u &&
                      info.display_height == 32u,
                  "generated orient6 JPEG region fixture facts");
            check_region_rects("jpeg orient6 RAW (stored) region == crop", exif,
                               exif_size, 0u, QWIMAGE_ORIENTATION_POLICY_RAW);
            check_region_rects("jpeg orient6 AUTO (display) region == crop", exif,
                               exif_size, 0u, QWIMAGE_ORIENTATION_POLICY_AUTO);
            qwimage_pixels_buffer_release(enc);
            free(exif);
        }
        free(rgb.pixels);
    }
}

/* ------------------------------------------------------- invalid requests -- */

static void test_region_invalid_and_budget(void)
{
    size_t n = 0u;
    unsigned char *d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR,
                                 "png_gray_alpha_24x16.png", &n);
    QwImagePixelsRegionRequest req;
    QwImagePixels out;
    QwImagePixelsRegionInfo ri;
    QwImagePixelsStats stats;
    QwStatus st;
    static const unsigned char huge[45] = {
        0x89u, 'P', 'N', 'G', 0x0du, 0x0au, 0x1au, 0x0au,
        0, 0, 0, 13, 'I', 'H', 'D', 'R',
        0x00u, 0x01u, 0x86u, 0xa0u, 0x00u, 0x01u, 0x86u, 0xa0u,
        8, 6, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0, 'I', 'E', 'N', 'D', 0, 0, 0, 0
    };
    CHECK(d != NULL, "invalid/budget png fixture readable");
    if (!d) return;

    qwimage_pixels_region_request_init(&req);
    req.width = 0u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT && out.pixels == NULL &&
              ri.struct_size == sizeof(ri),
          "zero width rejected / outputs reset");
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 0u; req.width = 1u; req.height = 0u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "zero height rejected");
    qwimage_pixels_region_request_init(&req);
    req.x = 24u; req.y = 0u; req.width = 1u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "x == width rejected");
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 16u; req.width = 1u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "y == height rejected");
    qwimage_pixels_region_request_init(&req);
    req.x = 1u; req.y = 0u; req.width = 24u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "x+width > width rejected");
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 1u; req.width = 1u; req.height = 16u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "y+height > height rejected");
    qwimage_pixels_region_request_init(&req);
    req.x = 0xffffffffu; req.y = 0u; req.width = 1u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "overflow rectangle rejected");
    qwimage_pixels_region_request_init(&req);
    req.x = 0xfffffffeu; req.y = 0u; req.width = 4u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "wrapping x+width rejected");
    qwimage_pixels_region_request_init(&req);
    req.frame_index = 1u; req.width = 1u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "frame index OOB rejected");
    qwimage_pixels_region_request_init(&req);
    req.orientation = 2u; req.width = 1u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "invalid orientation policy rejected");
    qwimage_pixels_region_request_init(&req);
    req.struct_size = 3u; req.width = 1u; req.height = 1u;
    CHECK(qwimage_pixels_decode_region(d, n, &req, &out, &ri) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "bad struct_size rejected");

    /* Budget pre-flight: stats prove no decode call happened. */
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
    memset(&stats, 0, sizeof(stats));
    st = qwimage_pixels_decode_region_ex(d, n, &req, &out, &ri, &stats);
    CHECK(st == QW_STATUS_OK && stats.decode_calls == 1u &&
              stats.decoded_pixels == 24u * 16u &&
              stats.decoded_bytes == 24u * 16u * 4u &&
              stats.output_pixels == 1u && stats.output_bytes == 4u &&
              stats.composed_frames == 0u &&
              stats.input_bytes_total == n && stats.input_bytes_read == n &&
              (stats.flags & QWIMAGE_PIXELS_STATS_INPUT_EXACT) == 0u,
          "region stats: one full decode, tiny output");
    qwimage_pixels_release(&out);

    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
    req.max_decoded_bytes = 24u * 16u * 4u - 1u;
    memset(&out, 0xaa, sizeof(out)); memset(&stats, 0xaa, sizeof(stats));
    st = qwimage_pixels_decode_region_ex(d, n, &req, &out, &ri, &stats);
    CHECK(st == QW_STATUS_ERR_RESOURCE_LIMIT && out.pixels == NULL &&
              stats.decode_calls == 0u && stats.decoded_bytes == 0u &&
              stats.output_bytes == 0u && stats.struct_size == sizeof(stats),
          "max_decoded_bytes refuses before decode (decode_calls=0)");
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
    req.max_pixels = 24u * 16u - 1u;
    CHECK(qwimage_pixels_decode_region_ex(d, n, &req, &out, &ri, &stats) ==
              QW_STATUS_ERR_RESOURCE_LIMIT && out.pixels == NULL &&
              stats.decode_calls == 0u, "max_pixels refuses before decode");
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
    req.max_dimension = 23u;
    CHECK(qwimage_pixels_decode_region_ex(d, n, &req, &out, &ri, &stats) ==
              QW_STATUS_ERR_RESOURCE_LIMIT && stats.decode_calls == 0u,
          "max_dimension refuses before decode");
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
    req.max_output_bytes = 3u;
    CHECK(qwimage_pixels_decode_region_ex(d, n, &req, &out, &ri, &stats) ==
              QW_STATUS_ERR_RESOURCE_LIMIT && stats.decode_calls == 0u,
          "max_output_bytes refuses before decode");
    /* exact-fit budgets and the next smaller request both work */
    qwimage_pixels_region_request_init(&req);
    req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
    req.max_dimension = 24u; req.max_pixels = 24u * 16u;
    req.max_decoded_bytes = 24u * 16u * 4u; req.max_output_bytes = 4u;
    CHECK(qwimage_pixels_decode_region_ex(d, n, &req, &out, &ri, &stats) ==
              QW_STATUS_OK && stats.decode_calls == 1u,
          "exact-fit budgets accepted");
    qwimage_pixels_release(&out);
    req.max_decoded_bytes = 24u * 16u * 4u;
    req.max_output_bytes = 0u;
    req.x = 5u; req.y = 3u; req.width = 7u; req.height = 9u;
    CHECK(qwimage_pixels_decode_region_ex(d, n, &req, &out, &ri, &stats) ==
              QW_STATUS_OK && out.width == 7u && out.height == 9u,
          "smaller request succeeds after refusals");
    qwimage_pixels_release(&out);

    /* Header-valid 100000x100000 PNG: info SUPPORTED, risk limited before
     * any codec allocation. */
    {
        QwImagePixelsInfo info;
        memset(&info, 0, sizeof(info));
        CHECK(qwimage_pixels_info(huge, sizeof(huge), &info) == QW_STATUS_OK &&
                  info.detect == QWIMAGE_DETECT_SUPPORTED &&
                  info.width == 100000u && info.height == 100000u,
              "huge header parses as SUPPORTED 100000x100000");
        qwimage_pixels_region_request_init(&req);
        req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
        req.max_dimension = 8192u;
        memset(&stats, 0, sizeof(stats));
        CHECK(qwimage_pixels_decode_region_ex(huge, sizeof(huge), &req, &out,
                                               &ri, &stats) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && out.pixels == NULL &&
                  stats.decode_calls == 0u &&
                  stats.flags == QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN,
              "huge PNG refused by max_dimension with no decode call");
        qwimage_pixels_region_request_init(&req);
        req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
        req.max_pixels = 1000000000u;
        CHECK(qwimage_pixels_decode_region_ex(huge, sizeof(huge), &req, &out,
                                               &ri, &stats) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && stats.decode_calls == 0u,
              "huge PNG refused by max_pixels with no decode call");
        qwimage_pixels_region_request_init(&req);
        req.x = 0u; req.y = 0u; req.width = 1u; req.height = 1u;
        req.max_decoded_bytes = 8192u * 8192u * 4u;
        CHECK(qwimage_pixels_decode_region_ex(huge, sizeof(huge), &req, &out,
                                               &ri, &stats) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT && stats.decode_calls == 0u,
              "huge PNG refused by max_decoded_bytes with no decode call");
    }
    free(d);
}

/* -------------------------------------------------------------- reader ---- */

typedef struct MemReader {
    const unsigned char *data;
    size_t actual;
    uint64_t declared;
    int overread;
    int short_count;
} MemReader;

static QwStatus mem_read_at(void *ctx, uint64_t offset, uint8_t *dst,
                            size_t len, size_t *got)
{
    MemReader *m = (MemReader *)ctx;
    size_t avail = 0u;
    *got = 0u;
    if (offset > m->declared || len > m->declared - offset) {
        m->overread = 1;
        return QW_STATUS_ERR_IO;
    }
    if (offset < m->actual) {
        avail = m->actual - (size_t)offset;
        if (avail > len) avail = len;
    }
    if (m->short_count > 0 && avail > 1u) {
        --m->short_count;
        avail -= 1u;
    }
    if (avail) memcpy(dst, m->data + offset, avail);
    *got = avail;
    return QW_STATUS_OK;
}

static void test_region_reader(void)
{
    size_t n = 0u;
    unsigned char *d = read_file(QUIREWISE_IMAGE_REGION_DATA_DIR,
                                 "png_gray_alpha_24x16.png", &n);
    MemReader m;
    QwImagePixelsReader rd;
    QwImagePixelsRegionRequest req;
    QwImagePixels a, b;
    QwImagePixelsRegionInfo ia, ib;
    QwImagePixelsStats sa, sb;
    QwStatus st;
    if (!d) return;
    memset(&m, 0, sizeof(m));
    m.data = d; m.actual = n; m.declared = n;
    memset(&rd, 0, sizeof(rd));
    rd.struct_size = sizeof(rd); rd.context = &m; rd.size = n; rd.read_at = mem_read_at;
    qwimage_pixels_region_request_init(&req);
    req.x = 2u; req.y = 3u; req.width = 10u; req.height = 7u;
    memset(&sa, 0, sizeof(sa)); memset(&sb, 0, sizeof(sb));
    st = qwimage_pixels_decode_region_from(&rd, &req, &a, &ia, &sa);
    CHECK(st == QW_STATUS_OK && sa.decode_calls == 1u &&
              (sa.flags & QWIMAGE_PIXELS_STATS_INPUT_EXACT) != 0u &&
              sa.input_bytes_total == n && sa.input_bytes_requested == n &&
              sa.input_bytes_read == n && rd.bytes_requested == n &&
              rd.bytes_read == n && !m.overread,
          "region_from reader ok/counters exact");
    CHECK(qwimage_pixels_decode_region_ex(d, n, &req, &b, &ib, &sb) ==
              QW_STATUS_OK && a.size == b.size &&
              memcmp(a.pixels, b.pixels, a.size) == 0 &&
              ia.path == ib.path && ia.width == ib.width &&
              ia.height == ib.height && ia.source_width == ib.source_width &&
              ia.orientation_applied == ib.orientation_applied,
          "region_from bytes/info equal buffer region");
    qwimage_pixels_release(&a); qwimage_pixels_release(&b);

    memset(&m, 0, sizeof(m));
    m.data = d; m.actual = n; m.declared = n; m.short_count = 1;
    memset(&rd, 0, sizeof(rd));
    rd.struct_size = sizeof(rd); rd.context = &m; rd.size = n; rd.read_at = mem_read_at;
    memset(&a, 0, sizeof(a));
    CHECK(qwimage_pixels_decode_region_from(&rd, &req, &a, &ia, &sa) ==
              QW_STATUS_ERR_FORMAT && a.pixels == NULL && !m.overread,
          "region_from EOF-short read is FORMAT (corrupt)");
    free(d);
}

int main(void)
{
    test_region_fixtures();
    test_region_invalid_and_budget();
    test_region_reader();
    if (failures) {
        fprintf(stderr, "image_region_test: %d failure(s), %d checks\n",
                failures, checks);
        return 1;
    }
    printf("image_region_test: ok (%d checks)\n", checks);
    return 0;
}
