/* M6-1 regression: parse-only info, locatable reader, EXIF orientation,
 * public resampling and the frozen thumbnail geometry. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "quirewise/image/pixels.h"

#ifndef QUIREWISE_IMAGE_BROWSE_DATA_DIR
#  define QUIREWISE_IMAGE_BROWSE_DATA_DIR "."
#endif
#ifndef QUIREWISE_IMAGE_BROWSE_WEBP_DIR
#  define QUIREWISE_IMAGE_BROWSE_WEBP_DIR "."
#endif

static int failures;

#define CHECK(cond, msg)                                                     \
    do {                                                                     \
        if (!(cond)) {                                                       \
            ++failures;                                                      \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg);              \
        }                                                                    \
    } while (0)

static unsigned char *read_file(const char *dir, const char *name,
                                size_t *out_size)
{
    char path[2048];
    FILE *f;
    long len;
    unsigned char *data;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (unsigned char *)malloc(len > 0 ? (size_t)len : 1u);
    if (!data) { fclose(f); return NULL; }
    if (len > 0 && fread(data, 1, (size_t)len, f) != (size_t)len) {
        fclose(f); free(data); return NULL;
    }
    fclose(f);
    *out_size = (size_t)len;
    return data;
}

typedef struct MemReader {
    const unsigned char *data;
    size_t actual;
    uint64_t declared;
    int overread;
    int short_count;      /* shorten the first N read_at calls by one byte */
    int force_io;         /* return ERR_IO on the next call */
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
    if (m->force_io) { m->force_io = 0; return QW_STATUS_ERR_IO; }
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

/* ---------------------------------------------------------------- info ---- */

static void test_info_fixtures(void)
{
    size_t n = 0u;
    unsigned char *d;
    QwImagePixelsInfo i;

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "png_gray_alpha_24x16.png", &n);
    CHECK(d != NULL, "png_gray_alpha fixture readable");
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK,
              "png info status");
        CHECK(i.struct_size == sizeof(i), "info struct_size");
        CHECK(i.detect == QWIMAGE_DETECT_SUPPORTED, "png detect supported");
        CHECK(strcmp(i.format, "png") == 0, "png format id");
        CHECK(i.width == 24u && i.height == 16u, "png stored dims");
        CHECK(i.display_width == 24u && i.display_height == 16u,
              "png display dims");
        CHECK(i.bit_depth == 8u && i.channels == 2u, "png depth/channels");
        CHECK(i.out_format == QWIMAGE_PIXEL_RGBA32, "png out format");
        CHECK(i.alpha == QWIMAGE_ALPHA_STRAIGHT && i.alpha_preserved == 1u,
              "png straight alpha preserved");
        CHECK(i.sequence_kind == QWIMAGE_SEQUENCE_SINGLE, "png single");
        CHECK(i.frame_count == 1u && i.animation_frame_count == 0u &&
                  i.page_count == 0u && i.layer_count == 0u,
              "png counts");
        CHECK(i.operations == QWIMAGE_PIXELS_OP_DECODE, "png ops");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "png_rgb16_24x16.png", &n);
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.detect == QWIMAGE_DETECT_SUPPORTED,
              "png16 info");
        CHECK(i.bit_depth == 16u && i.channels == 3u &&
                  i.out_format == QWIMAGE_PIXEL_RGB24 &&
                  i.alpha == QWIMAGE_ALPHA_NONE,
              "png16 header facts");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "apng_3frame_16x8.apng", &n);
    if (d) {
        QwImagePixelsFrameInfo fi;
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.detect == QWIMAGE_DETECT_SUPPORTED,
              "apng info");
        CHECK(strcmp(i.format, "apng") == 0, "apng format id");
        CHECK(i.sequence_kind == QWIMAGE_SEQUENCE_ANIMATION &&
                  i.frame_count == 3u && i.animation_frame_count == 3u &&
                  i.page_count == 0u,
              "apng counts");
        CHECK(i.has_cover == 0u &&
                  i.default_role == QWIMAGE_DEFAULT_ANIMATION_FRAME,
              "apng default is animation frame (no cover)");
        CHECK(i.has_loop == 1u && i.loop_count == 0u, "apng loop facts");
        CHECK((i.operations & (QWIMAGE_PIXELS_OP_FRAME |
                               QWIMAGE_PIXELS_OP_TIMING)) != 0u,
              "apng frame/timing ops");
        memset(&fi, 0, sizeof(fi));
        CHECK(qwimage_pixels_frame_info(d, n, 0u, &fi) == QW_STATUS_OK,
              "apng frame_info 0");
        CHECK(fi.kind == QWIMAGE_FRAME_ANIMATION && fi.width == 16u &&
                  fi.height == 8u && fi.rect_width == 16u &&
                  fi.rect_height == 8u && fi.delay_ms == 40u &&
                  fi.has_delay == 1u && fi.has_loop == 1u,
              "apng frame_info facts");
        memset(&fi, 0, sizeof(fi));
        CHECK(qwimage_pixels_frame_info(d, n, 3u, &fi) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "apng frame_info out of range");
        memset(&fi, 0, sizeof(fi));
        CHECK(qwimage_pixels_frame_info(d, n, QWIMAGE_PIXELS_DEFAULT_FRAME,
                                        &fi) == QW_STATUS_OK &&
                  fi.kind == QWIMAGE_FRAME_ANIMATION && fi.width == 16u,
              "apng default sentinel info");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "tiff_multipage_24x16.tif", &n);
    if (d) {
        QwImagePixelsFrameInfo fi;
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.detect == QWIMAGE_DETECT_SUPPORTED,
              "tiff info");
        CHECK(strcmp(i.format, "tiff") == 0 &&
                  i.sequence_kind == QWIMAGE_SEQUENCE_PAGES &&
                  i.frame_count == 2u && i.page_count == 2u &&
                  i.default_role == QWIMAGE_DEFAULT_PAGE,
              "tiff page counts");
        CHECK(i.orientation_applied == 1u && i.orientation == 1u,
              "tiff orientation already applied");
        memset(&fi, 0, sizeof(fi));
        CHECK(qwimage_pixels_frame_info(d, n, 1u, &fi) == QW_STATUS_OK &&
                  fi.kind == QWIMAGE_FRAME_PAGE && fi.width == 24u &&
                  fi.height == 16u,
              "tiff page 1 info");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "tiff_orient6_24x16.tif", &n);
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK,
              "tiff orient6 info");
        CHECK(i.width == 24u && i.height == 16u &&
                  i.display_width == 16u && i.display_height == 24u &&
                  i.orientation == 6u && i.orientation_applied == 1u,
              "tiff orient6 stored/display dims");
        CHECK((i.operations & QWIMAGE_PIXELS_OP_ORIENTATION) != 0u,
              "tiff orientation op bit");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "gif_dispose_4x4.gif", &n);
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.detect == QWIMAGE_DETECT_SUPPORTED,
              "gif info");
        CHECK(strcmp(i.format, "gif") == 0 && i.frame_count == 4u &&
                  i.animation_frame_count == 4u,
              "gif counts");
        CHECK(i.alpha == QWIMAGE_ALPHA_STRAIGHT &&
                  i.alpha_preserved == 1u &&
                  i.out_format == QWIMAGE_PIXEL_RGBA32,
              "gif transparency is preserved as straight alpha");
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "gif_frames_16x12.gif", &n);
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.alpha == QWIMAGE_ALPHA_NONE &&
                  i.alpha_preserved == 1u &&
                  i.out_format == QWIMAGE_PIXEL_RGB24,
              "opaque gif facts");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_WEBP_DIR,
                  "anim_blend_dispose.webp", &n);
    if (d) {
        QwImagePixelsFrameInfo fi;
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.detect == QWIMAGE_DETECT_SUPPORTED,
              "webp animation info");
        CHECK(strcmp(i.format, "webp") == 0 && i.width == 6u &&
                  i.height == 4u && i.frame_count == 4u &&
                  i.animation_frame_count == 4u && i.has_loop == 1u &&
                  i.loop_count == 3u,
              "webp animation facts");
        CHECK(i.alpha == QWIMAGE_ALPHA_STRAIGHT &&
                  i.alpha_preserved == 1u &&
                  i.out_format == QWIMAGE_PIXEL_RGBA32,
              "webp straight alpha");
        memset(&fi, 0, sizeof(fi));
        CHECK(qwimage_pixels_frame_info(d, n, 1u, &fi) == QW_STATUS_OK &&
                  fi.kind == QWIMAGE_FRAME_ANIMATION && fi.width == 6u &&
                  fi.height == 4u && fi.delay_ms == 200u &&
                  fi.rect_width == 2u && fi.rect_height == 2u,
              "webp frame info");
        free(d);
    }
    d = read_file(QUIREWISE_IMAGE_BROWSE_WEBP_DIR, "rgba_alpha.webp", &n);
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.sequence_kind == QWIMAGE_SEQUENCE_SINGLE &&
                  i.frame_count == 1u && i.animation_frame_count == 0u &&
                  i.alpha == QWIMAGE_ALPHA_STRAIGHT,
              "still webp info");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR, "jpeg_411_16x12.jpg", &n);
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK &&
                  i.detect == QWIMAGE_DETECT_SUPPORTED,
              "jpeg info");
        CHECK(strcmp(i.format, "jpg") == 0 && i.width == 16u &&
                  i.height == 12u && i.bit_depth == 8u &&
                  i.channels == 3u && i.out_format == QWIMAGE_PIXEL_RGB24 &&
                  i.alpha == QWIMAGE_ALPHA_NONE && i.orientation == 0u,
              "jpeg header facts");
        CHECK((i.operations & QWIMAGE_PIXELS_OP_REDUCED_SCALE) != 0u,
              "jpeg reduced scale op bit");
        /* truncated stream is corrupt, not a one-page success */
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n / 2u, &i) == QW_STATUS_OK &&
                  i.detect == QWIMAGE_DETECT_CORRUPT,
              "truncated jpeg is corrupt");
        free(d);
    }

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR, "bmp_rle4_8x2.bmp", &n);
    if (d) {
        memset(&i, 0, sizeof(i));
        CHECK(qwimage_pixels_info(d, n, &i) == QW_STATUS_OK,
              "bmp info status");
        /* M7: BMP has a browse/stream description; RLE4 is decoded by the
         * full BMP decoder and reported as a supported browse format. */
        CHECK(i.detect == QWIMAGE_DETECT_SUPPORTED &&
                  strcmp(i.format, "bmp") == 0 && i.width == 8u &&
                  i.height == 2u,
              "bmp RLE4 is a supported browse format");
        free(d);
    }
}

static void test_info_malformed(void)
{
    QwImagePixelsInfo i;
    static const unsigned char junk[] = "definitely not an image";
    static const unsigned char huge[45] = {
        0x89u, 'P', 'N', 'G', 0x0du, 0x0au, 0x1au, 0x0au,
        0, 0, 0, 13, 'I', 'H', 'D', 'R',
        0x00u, 0x01u, 0x86u, 0xa0u, 0x00u, 0x01u, 0x86u, 0xa0u,
        8, 6, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0, 'I', 'E', 'N', 'D', 0, 0, 0, 0
    };
    size_t n = 0u;
    unsigned char *d;

    memset(&i, 0, sizeof(i));
    CHECK(qwimage_pixels_info(NULL, 0u, &i) == QW_STATUS_OK &&
              i.detect == QWIMAGE_DETECT_CORRUPT,
          "empty is corrupt");
    memset(&i, 0, sizeof(i));
    CHECK(qwimage_pixels_info(junk, sizeof(junk) - 1u, &i) == QW_STATUS_OK &&
              i.detect == QWIMAGE_DETECT_UNKNOWN,
          "unknown bytes are unknown");
    memset(&i, 0, sizeof(i));
    CHECK(qwimage_pixels_info(huge, sizeof(huge), &i) == QW_STATUS_OK &&
              i.detect == QWIMAGE_DETECT_SUPPORTED && i.width == 100000u &&
              i.height == 100000u,
          "header-valid huge png parses its dims");
    CHECK(qwimage_pixels_info(NULL, 4u, &i) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "null input with nonzero size rejected");
    CHECK(qwimage_pixels_info(junk, 5u, NULL) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "null out_info rejected");

    d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                  "png_gray_alpha_24x16.png", &n);
    if (d) {
        unsigned char *copy = (unsigned char *)malloc(n);
        CHECK(copy != NULL, "copy allocated");
        if (copy) {
            memcpy(copy, d, n);
            memset(&i, 0, sizeof(i));
            CHECK(qwimage_pixels_info(copy, 8u, &i) == QW_STATUS_OK &&
                      i.detect == QWIMAGE_DETECT_CORRUPT,
                  "png signature only is corrupt");
            memset(&i, 0, sizeof(i));
            CHECK(qwimage_pixels_info(copy, n - 10u, &i) == QW_STATUS_OK &&
                      i.detect == QWIMAGE_DETECT_CORRUPT,
                  "truncated png is corrupt");
            copy[16] = copy[17] = copy[18] = copy[19] = 0u;
            memset(&i, 0, sizeof(i));
            CHECK(qwimage_pixels_info(copy, n, &i) == QW_STATUS_OK &&
                      i.detect == QWIMAGE_DETECT_CORRUPT,
                  "zero-dimension png is corrupt");
            free(copy);
        }
        free(d);
    }
}

/* -------------------------------------------------------------- reader ---- */

static void test_reader(void)
{
    size_t n = 0u;
    unsigned char *d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                                 "tiff_multipage_24x16.tif", &n);
    QwImagePixelsInfo a, b;
    QwImagePixelsReader r;
    MemReader m;
    uint64_t want;
    if (!d) { CHECK(d != NULL, "reader fixture"); return; }
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    CHECK(qwimage_pixels_info(d, n, &a) == QW_STATUS_OK, "buffer info");
    memset(&m, 0, sizeof(m));
    m.data = d; m.actual = n; m.declared = n;
    memset(&r, 0, sizeof(r));
    r.struct_size = sizeof(r); r.context = &m; r.size = n;
    r.read_at = mem_read_at;
    CHECK(qwimage_pixels_info_from(&r, &b) == QW_STATUS_OK, "reader info rc");
    CHECK(memcmp(&a, &b, sizeof(a)) == 0, "reader info equals buffer info");
    CHECK(r.bytes_read == n && r.bytes_requested == n, "reader byte counters");
    CHECK(m.overread == 0, "reader never read past size");

    /* read_all returns the exact bytes and the same counters */
    {
        unsigned char *buf = NULL;
        size_t size = 0u;
        CHECK(qwimage_pixels_reader_read_all(&r, &buf, &size) == QW_STATUS_OK,
              "read_all rc");
        CHECK(size == n && buf != NULL && memcmp(buf, d, n) == 0,
              "read_all bytes");
        CHECK(r.bytes_read == n && r.bytes_requested == n,
              "read_all byte counters");
        free(buf);
    }

    /* in-range short read is an I/O error: declare a large stream so the
     * first 1 MiB request does not reach the declared EOF. */
    {
        size_t big = 2u * 1024u * 1024u;
        unsigned char *zeros = (unsigned char *)calloc(1u, big);
        CHECK(zeros != NULL, "big buffer allocated");
        if (zeros) {
            MemReader sm;
            memset(&sm, 0, sizeof(sm));
            sm.data = zeros; sm.actual = big; sm.declared = big;
            sm.short_count = 1;
            memset(&r, 0, sizeof(r));
            r.struct_size = sizeof(r); r.context = &sm; r.size = big;
            r.read_at = mem_read_at;
            CHECK(qwimage_pixels_info_from(&r, &b) == QW_STATUS_ERR_IO,
                  "in-range short read is an IO error");
            free(zeros);
        }
    }

    /* a stream that ends before the declared size: EOF-short -> corrupt */
    memset(&m, 0, sizeof(m));
    m.data = d; m.actual = n; m.declared = (uint64_t)n + 10u;
    memset(&r, 0, sizeof(r));
    r.struct_size = sizeof(r); r.context = &m; r.size = (uint64_t)n + 10u;
    r.read_at = mem_read_at;
    memset(&b, 0, sizeof(b));
    CHECK(qwimage_pixels_info_from(&r, &b) == QW_STATUS_OK &&
              b.detect == QWIMAGE_DETECT_CORRUPT,
          "EOF-short reader is corrupt");
    CHECK(r.bytes_read == n, "EOF-short bytes_read stops at actual EOF");

    /* host IO error is propagated */
    memset(&m, 0, sizeof(m));
    m.data = d; m.actual = n; m.declared = n; m.force_io = 1;
    memset(&r, 0, sizeof(r));
    r.struct_size = sizeof(r); r.context = &m; r.size = n;
    r.read_at = mem_read_at;
    CHECK(qwimage_pixels_info_from(&r, &b) == QW_STATUS_ERR_IO,
          "reader IO error propagated");
    CHECK(qwimage_pixels_info_from(NULL, &b) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "null reader rejected");
    want = 0u;
    (void)want;
    free(d);
}

/* ---------------------------------------------------------- orientation --- */

static void expected_orientation(uint32_t o, uint32_t w, uint32_t h,
                                 uint32_t *dw, uint32_t *dh)
{
    *dw = o >= 5u ? h : w;
    *dh = o >= 5u ? w : h;
}

static void map_orientation(uint32_t o, uint32_t x, uint32_t y, uint32_t w,
                            uint32_t h, uint32_t *sx, uint32_t *sy)
{
    switch (o) {
    case 2u: *sx = w - 1u - x; *sy = y; break;
    case 3u: *sx = w - 1u - x; *sy = h - 1u - y; break;
    case 4u: *sx = x; *sy = h - 1u - y; break;
    case 5u: *sx = y; *sy = x; break;
    case 6u: *sx = y; *sy = h - 1u - x; break;
    case 7u: *sx = w - 1u - y; *sy = h - 1u - x; break;
    case 8u: *sx = w - 1u - y; *sy = x; break;
    default: *sx = x; *sy = y; break;
    }
}

static void test_orientation(void)
{
    const uint32_t w = 3u, h = 2u;
    QwImagePixels base = make_rgba(w, h);
    uint32_t o;
    for (o = 1u; o <= 8u; ++o) {
        QwImagePixels img;
        uint32_t dw, dh, x, y;
        img = base;
        img.pixels = (uint8_t *)malloc(base.size);
        memcpy(img.pixels, base.pixels, base.size);
        expected_orientation(o, w, h, &dw, &dh);
        CHECK(qwimage_pixels_apply_orientation(&img, o) == QW_STATUS_OK,
              "orientation apply");
        CHECK(img.width == dw && img.height == dh, "orientation dims");
        for (y = 0u; y < dh; ++y) {
            for (x = 0u; x < dw; ++x) {
                uint32_t sx, sy;
                map_orientation(o, x, y, w, h, &sx, &sy);
                CHECK(memcmp(img.pixels + ((size_t)y * dw + x) * 4u,
                             base.pixels + ((size_t)sy * w + sx) * 4u, 4u) == 0,
                      "orientation pixel/alpha bytes");
            }
        }
        qwimage_pixels_release(&img);
    }
    {
        QwImagePixels img = base;
        size_t save = img.size;
        img.pixels = (uint8_t *)malloc(save);
        memcpy(img.pixels, base.pixels, save);
        CHECK(qwimage_pixels_apply_orientation(&img, 9u) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT, "orientation 9 rejected");
        CHECK(img.width == w && img.height == h &&
                  memcmp(img.pixels, base.pixels, save) == 0,
              "invalid orientation leaves image unchanged");
        CHECK(qwimage_pixels_apply_orientation(&img, 0u) == QW_STATUS_OK,
              "orientation 0 is a no-op");
        qwimage_pixels_release(&img);
    }
    {
        /* straight RGBA bytes under A=0 move verbatim */
        QwImagePixels img = base;
        img.pixels = (uint8_t *)malloc(base.size);
        memcpy(img.pixels, base.pixels, base.size);
        img.pixels[0] = 99u; img.pixels[1] = 98u; img.pixels[2] = 97u;
        img.pixels[3] = 0u;
        CHECK(qwimage_pixels_apply_orientation(&img, 6u) == QW_STATUS_OK,
              "orientation 6 on hidden RGB");
        CHECK(img.pixels[(size_t)(h - 1u) * 4u] == 99u &&
                  img.pixels[(size_t)(h - 1u) * 4u + 3u] == 0u,
              "RGB under A=0 preserved (straight, not premultiplied)");
        qwimage_pixels_release(&img);
    }
    qwimage_pixels_release(&base);
}

/* -------------------------------------------------------------- resample -- */

static void test_resample(void)
{
    QwImagePixels src = make_rgba(3u, 2u);
    QwImagePixels out;
    QwImagePixelsResampleOptions opt;
    uint32_t dx, dy;
    memset(&out, 0, sizeof(out));
    qwimage_pixels_resample_options_init(&opt);
    CHECK(qwimage_pixels_resample(&src, 5u, 4u, QWIMAGE_PIXEL_RGBA32, &opt,
                                  &out) == QW_STATUS_OK, "nearest resample");
    CHECK(out.width == 5u && out.height == 4u && out.stride == 20u &&
              out.size == 80u && out.format == QWIMAGE_PIXEL_RGBA32,
          "nearest output shape");
    for (dy = 0u; dy < 4u; ++dy) {
        for (dx = 0u; dx < 5u; ++dx) {
            uint32_t sx = (uint32_t)(((uint64_t)(2u * dx + 1u) * 3u) / 10u);
            uint32_t sy = (uint32_t)(((uint64_t)(2u * dy + 1u) * 2u) / 8u);
            if (sx > 2u) sx = 2u;
            if (sy > 1u) sy = 1u;
            CHECK(memcmp(out.pixels + ((size_t)dy * 5u + dx) * 4u,
                         src.pixels + ((size_t)sy * 3u + sx) * 4u, 4u) == 0,
                  "nearest integer mapping");
        }
    }
    qwimage_pixels_release(&out);
    qwimage_pixels_resample_options_init(&opt);
    opt.mode = QWIMAGE_SAMPLE_AREA;
    CHECK(qwimage_pixels_resample(&src, 2u, 2u, QWIMAGE_PIXEL_RGBA32, &opt,
                                  &out) == QW_STATUS_OK, "area resample");
    CHECK(out.width == 2u && out.height == 2u && out.size == 16u,
          "area output shape");
    qwimage_pixels_release(&out);
    qwimage_pixels_resample_options_init(&opt);
    opt.mode = QWIMAGE_SAMPLE_BILINEAR;
    opt.edge = QWIMAGE_EDGE_CLAMP;
    CHECK(qwimage_pixels_resample(&src, 6u, 4u, QWIMAGE_PIXEL_RGBA32, &opt,
                                  &out) == QW_STATUS_OK, "bilinear resample");
    CHECK(out.width == 6u && out.height == 4u, "bilinear output shape");
    qwimage_pixels_release(&out);
    /* alpha source -> non-alpha destination is refused, never flattened */
    qwimage_pixels_resample_options_init(&opt);
    memset(&out, 0, sizeof(out));
    CHECK(qwimage_pixels_resample(&src, 2u, 2u, QWIMAGE_PIXEL_RGB24, &opt,
                                  &out) == QW_STATUS_ERR_UNSUPPORTED,
          "RGBA to RGB refuses");
    CHECK(out.pixels == NULL, "failed resample zeroed");
    /* destination budgets */
    qwimage_pixels_resample_options_init(&opt);
    opt.max_pixels = 3u;
    CHECK(qwimage_pixels_resample(&src, 2u, 2u, QWIMAGE_PIXEL_RGBA32, &opt,
                                  &out) == QW_STATUS_ERR_RESOURCE_LIMIT,
          "resample max_pixels");
    qwimage_pixels_resample_options_init(&opt);
    opt.max_bytes = 15u;
    CHECK(qwimage_pixels_resample(&src, 2u, 2u, QWIMAGE_PIXEL_RGBA32, &opt,
                                  &out) == QW_STATUS_ERR_RESOURCE_LIMIT,
          "resample max_bytes");
    qwimage_pixels_resample_options_init(&opt);
    opt.mode = 9;
    CHECK(qwimage_pixels_resample(&src, 2u, 2u, QWIMAGE_PIXEL_RGBA32, &opt,
                                  &out) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "invalid sampling mode rejected");
    qwimage_pixels_release(&src);
}

/* ------------------------------------------------------------- thumbnail -- */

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
    exif[14] = 1; exif[15] = 0;                  /* IFD0 count = 1 */
    exif[16] = 0x12; exif[17] = 0x01;            /* tag 0x0112 */
    exif[18] = 3; exif[19] = 0;                  /* SHORT */
    exif[20] = 1; exif[21] = 0; exif[22] = 0; exif[23] = 0;
    exif[24] = (unsigned char)(orientation & 0xffu); exif[25] = 0;
    exif[26] = 0; exif[27] = 0;
    exif[28] = 0; exif[29] = 0; exif[30] = 0; exif[31] = 0;
    out = (unsigned char *)malloc(n + 36u);
    if (!out) return;
    memcpy(out, *jpeg, 2u);
    out[2] = 0xffu; out[3] = 0xe1u;
    out[4] = 0x00u; out[5] = 0x22u;              /* length 34 */
    memcpy(out + 6u, exif, 32u);
    memcpy(out + 38u, *jpeg + 2u, n - 2u);
    free(*jpeg);
    *jpeg = out;
    *size = n + 36u;
}

static void test_thumbnail(void)
{
    QwImagePixels src = make_rgba(9u, 7u);
    unsigned char *png = NULL;
    size_t png_size = 0u;
    QwImagePixels thumb;
    QwImagePixelsThumbnailOptions opt;
    QwImagePixelsThumbnailInfo ti;
    QwImagePixelsStats stats;
    QwStatus st;

    st = qwimage_pixels_encode(&src, QWIMAGE_ENCODE_PNG, &png, &png_size);
    CHECK(st == QW_STATUS_OK && png != NULL, "9x7 PNG encoded");
    if (png) {
        memset(&opt, 0, sizeof(opt));
        opt.struct_size = sizeof(opt);
        opt.box_width = 8u; opt.box_height = 8u;
        memset(&thumb, 0, sizeof(thumb));
        memset(&ti, 0, sizeof(ti));
        memset(&stats, 0, sizeof(stats));
        st = qwimage_pixels_decode_thumbnail_stats(png, png_size, &opt,
                                                    &thumb, &ti, &stats);
        CHECK(st == QW_STATUS_OK, "9x7 box 8 thumbnail");
        CHECK(thumb.width == 8u && thumb.height == 6u &&
                  thumb.format == QWIMAGE_PIXEL_RGBA32 &&
                  thumb.stride == 32u,
              "9x7 box 8 -> 8x6 RGBA");
        CHECK(ti.source == QWIMAGE_THUMBNAIL_FULL_DECODE_SAMPLED &&
                  ti.width == 8u && ti.height == 6u &&
                  ti.source_width == 9u && ti.source_height == 7u &&
                  ti.orientation_applied == 0u && ti.colour_policy == 0u,
              "thumbnail info facts");
        CHECK(stats.decode_calls == 1u &&
                  stats.decoded_pixels == 63u && stats.output_bytes == 192u &&
                  stats.peak_scratch_bytes == UINT64_MAX &&
                  (stats.flags & QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN) != 0u,
              "thumbnail stats");
        {
            uint32_t dy, dx;
            for (dy = 0u; dy < 6u; ++dy) {
                for (dx = 0u; dx < 8u; ++dx) {
                    uint32_t sx = (uint32_t)(((uint64_t)(2u * dx + 1u) * 9u) / 16u);
                    uint32_t sy = (uint32_t)(((uint64_t)(2u * dy + 1u) * 7u) / 12u);
                    if (sx > 8u) sx = 8u;
                    if (sy > 6u) sy = 6u;
                    CHECK(memcmp(thumb.pixels + ((size_t)dy * 8u + dx) * 4u,
                                 src.pixels + ((size_t)sy * 9u + sx) * 4u,
                                 4u) == 0, "thumbnail NEAREST mapping");
                }
            }
        }
        qwimage_pixels_release(&thumb);
        /* never upscale */
        opt.box_width = 256u; opt.box_height = 256u;
        CHECK(qwimage_pixels_decode_thumbnail(png, png_size, &opt, &thumb,
                                               &ti) == QW_STATUS_OK,
              "thumbnail no upscale rc");
        CHECK(thumb.width == 9u && thumb.height == 7u, "no upscale dims");
        qwimage_pixels_release(&thumb);
        /* budget and argument failures */
        opt.box_width = 8u; opt.box_height = 8u;
        opt.max_bytes = 191u;
        memset(&thumb, 0, sizeof(thumb));
        CHECK(qwimage_pixels_decode_thumbnail(png, png_size, &opt, &thumb,
                                              &ti) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT, "thumbnail max_bytes");
        CHECK(thumb.pixels == NULL, "failed thumbnail zeroed");
        opt.max_bytes = 0u;
        opt.max_decoded_bytes = 60u;
        CHECK(qwimage_pixels_decode_thumbnail(png, png_size, &opt, &thumb,
                                              &ti) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT, "thumbnail decoded budget");
        opt.max_decoded_bytes = 0u; opt.box_width = 0u;
        CHECK(qwimage_pixels_decode_thumbnail(png, png_size, &opt, &thumb,
                                              &ti) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT, "zero box rejected");
        opt.box_width = 8u;
        CHECK(qwimage_pixels_decode_thumbnail(png, 20u, &opt, &thumb, &ti) ==
                  QW_STATUS_ERR_FORMAT, "truncated input thumbnail");
        free(png);
    }
    qwimage_pixels_release(&src);

    /* 257x193 PNG box 256 -> 256x192 */
    {
        QwImagePixels big = make_rgba(257u, 193u);
        unsigned char *enc = NULL;
        size_t enc_size = 0u;
        if (qwimage_pixels_encode(&big, QWIMAGE_ENCODE_PNG, &enc, &enc_size) ==
            QW_STATUS_OK) {
            memset(&opt, 0, sizeof(opt));
            opt.struct_size = sizeof(opt);
            opt.box_width = 256u; opt.box_height = 256u;
            CHECK(qwimage_pixels_decode_thumbnail(enc, enc_size, &opt,
                                                   &thumb, &ti) ==
                      QW_STATUS_OK, "257x193 png thumbnail");
            CHECK(thumb.width == 256u && thumb.height == 192u,
                  "257x193 box 256 -> 256x192");
            qwimage_pixels_release(&thumb);
            free(enc);
        } else {
            CHECK(0, "big PNG encode");
        }
        qwimage_pixels_release(&big);
    }

    /* 513x257 JPEG box 256 -> 256x128, plus EXIF orientation cases */
    {
        QwImagePixels rgb;
        uint32_t x, y;
        unsigned char *enc = NULL, *exif_jpeg = NULL;
        size_t enc_size = 0u, exif_size = 0u;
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
            exif_jpeg = (unsigned char *)malloc(enc_size);
            memcpy(exif_jpeg, enc, enc_size);
            exif_size = enc_size;
            insert_exif_orientation(&exif_jpeg, &exif_size, 6u);
            {
                QwImagePixelsInfo info;
                memset(&info, 0, sizeof(info));
                CHECK(qwimage_pixels_info(exif_jpeg, exif_size, &info) ==
                          QW_STATUS_OK && info.orientation == 6u &&
                          info.display_width == 20u &&
                          info.display_height == 32u &&
                          info.width == 32u && info.height == 20u,
                      "jpeg EXIF orientation 6 info");
                memset(&opt, 0, sizeof(opt));
                opt.struct_size = sizeof(opt);
                opt.box_width = 256u; opt.box_height = 256u;
                CHECK(qwimage_pixels_decode_thumbnail(exif_jpeg, exif_size,
                                                       &opt, &thumb, &ti) ==
                          QW_STATUS_OK, "orient6 thumbnail");
                CHECK(thumb.width == 20u && thumb.height == 32u &&
                          thumb.format == QWIMAGE_PIXEL_RGBA32 &&
                          ti.orientation_applied == 6u &&
                          ti.source_width == 20u && ti.source_height == 32u,
                      "orient6 display dims, no upscale, applied tag");
                qwimage_pixels_release(&thumb);
                opt.orientation = QWIMAGE_THUMBNAIL_ORIENTATION_RAW;
                CHECK(qwimage_pixels_decode_thumbnail(exif_jpeg, exif_size,
                                                       &opt, &thumb, &ti) ==
                          QW_STATUS_OK, "orient6 RAW thumbnail");
                CHECK(thumb.width == 32u && thumb.height == 20u &&
                          ti.orientation_applied == 0u,
                      "RAW thumb uses stored dims / no applied tag");
                qwimage_pixels_release(&thumb);
            }
        }
        free(enc);
        free(exif_jpeg);
        /* 513x257 JPEG for the frozen box result */
        rgb.width = 513u; rgb.height = 257u;
        rgb.stride = 513u * 3u;
        rgb.size = (size_t)rgb.stride * 257u;
        free(rgb.pixels);
        rgb.pixels = (uint8_t *)malloc(rgb.size);
        for (y = 0u; y < 257u; ++y)
            for (x = 0u; x < 513u; ++x) {
                rgb.pixels[(size_t)y * rgb.stride + x * 3u] = (uint8_t)x;
                rgb.pixels[(size_t)y * rgb.stride + x * 3u + 1u] = (uint8_t)y;
                rgb.pixels[(size_t)y * rgb.stride + x * 3u + 2u] = (uint8_t)(x + y);
            }
        if (qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_JPEG, &enc, &enc_size) ==
            QW_STATUS_OK) {
            memset(&opt, 0, sizeof(opt));
            opt.struct_size = sizeof(opt);
            opt.box_width = 256u; opt.box_height = 256u;
            CHECK(qwimage_pixels_decode_thumbnail(enc, enc_size, &opt,
                                                   &thumb, &ti) ==
                      QW_STATUS_OK, "513x257 jpeg thumbnail");
            CHECK(thumb.width == 256u && thumb.height == 128u,
                  "513x257 box 256 -> 256x128");
            qwimage_pixels_release(&thumb);
            free(enc);
        }
        qwimage_pixels_release(&rgb);
    }

    /* APNG frame thumbnail: frame index selects the composed frame */
    {
        size_t n = 0u;
        unsigned char *d = read_file(QUIREWISE_IMAGE_BROWSE_DATA_DIR,
                                     "apng_3frame_16x8.apng", &n);
        if (d) {
            memset(&opt, 0, sizeof(opt));
            opt.struct_size = sizeof(opt);
            opt.box_width = 8u; opt.box_height = 4u;
            opt.frame_index = 1u;
            memset(&stats, 0, sizeof(stats));
            CHECK(qwimage_pixels_decode_thumbnail_stats(d, n, &opt, &thumb,
                                                         &ti, &stats) ==
                      QW_STATUS_OK, "apng frame thumbnail");
            CHECK(thumb.width == 8u && thumb.height == 4u &&
                      stats.composed_frames == 2u,
                  "apng frame thumbnail dims/composed count");
            qwimage_pixels_release(&thumb);
            opt.frame_index = 3u;
            CHECK(qwimage_pixels_decode_thumbnail(d, n, &opt, &thumb, &ti) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT,
                  "apng thumbnail out of range");
            free(d);
        }
    }
}

/* --------------------------------------------------------------- main ----- */

int main(void)
{
    test_info_fixtures();
    test_info_malformed();
    test_reader();
    test_orientation();
    test_resample();
    test_thumbnail();
    if (failures) {
        printf("image_browse_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("image_browse_test: ok");
    return 0;
}
