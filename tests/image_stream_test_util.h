/* Shared helpers for Image streaming tests (test-only, not installed).
 * Extracted from image_stream_test.c so the stream and format test
 * executables each stay within the repository size limits. */
#ifndef QUIREWISE_IMAGE_STREAM_TEST_UTIL_H
#define QUIREWISE_IMAGE_STREAM_TEST_UTIL_H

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

static inline QwStatus mem_read(void *user, uint64_t offset, uint8_t *dst,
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

static inline int mem_cancel(void *user)
{
    return ((MemReader *)user)->cancel;
}

static inline uint8_t pat_r(unsigned x, unsigned y)
{
    return (uint8_t)((x * 7u + y * 13u) & 0xffu);
}
static inline uint8_t pat_g(unsigned x, unsigned y)
{
    return (uint8_t)((x * 3u + y * 5u + 1u) & 0xffu);
}
static inline uint8_t pat_b(unsigned x, unsigned y)
{
    return (uint8_t)((x ^ y) & 0xffu);
}

static inline void request_init(QwImagePixelsStreamRequest *q)
{
    memset(q, 0, sizeof(*q));
    q->struct_size = sizeof(*q);
    q->frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    q->orientation = QWIMAGE_ORIENTATION_POLICY_RAW;
    q->sampling = QWIMAGE_SAMPLE_NEAREST;
}

/* --------------------------------------------------------- PNG fixtures --- */

static inline void put_be32(uint8_t *p, uint32_t v)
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

static inline void buf_put(Buf *b, const void *data, size_t size)
{
    if (b->failed || b->size > b->cap || size > b->cap - b->size) {
        b->failed = 1;
        return;
    }
    memcpy(b->data + b->size, data, size);
    b->size += size;
}

static inline void buf_chunk(Buf *b, const char *type, const uint8_t *data,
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

static inline uint8_t *make_png(uint32_t w, uint32_t h, int mode, size_t *out_size)
{
    /* mode: 0 = plain PNG, 1 = interlaced IHDR, 2 = valid 1-frame APNG */
    size_t i, n = 0u, cap = (size_t)w * h * 3u + 4096u;
    uint8_t *rgb = (uint8_t *)malloc((size_t)w * h * 3u);
    uint8_t *z = (uint8_t *)malloc((size_t)w * h * 3u + 4096u);
    uint8_t *png = (uint8_t *)malloc(cap);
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

/* Tiny syntactically-probeable Adam7 PNG: signature, IHDR, a zero-length IDAT
 * chunk and IEND.  The stream header probe stops at the first IDAT, so this is
 * enough to exercise the declared 6000x4000 fallback cost arithmetic without
 * allocating or compressing a 72 MB sample.  It is intentionally not decodable
 * as pixels (interlaced frames are never decoded by the Image stream path). */
static inline uint8_t *make_png_interlaced_header(uint32_t w, uint32_t h,
                                           size_t *out_size)
{
    Buf b;
    uint8_t ihdr[13];
    const uint8_t empty[1] = {0u};
    uint8_t *data = (uint8_t *)malloc(128u);
    if (data == NULL) return NULL;
    memset(&b, 0, sizeof(b));
    b.data = data;
    b.cap = 128u;
    buf_put(&b, "\x89PNG\r\n\x1a\n", 8u);
    put_be32(ihdr, w);
    put_be32(ihdr + 4u, h);
    ihdr[8] = 8u;    /* bit depth */
    ihdr[9] = 2u;    /* RGB */
    ihdr[10] = 0u;   /* compression */
    ihdr[11] = 0u;   /* filter */
    ihdr[12] = 1u;   /* Adam7 interlace */
    buf_chunk(&b, "IHDR", ihdr, 13u);
    buf_chunk(&b, "IDAT", empty, 0u);
    buf_chunk(&b, "IEND", empty, 0u);
    if (b.failed) {
        free(data);
        return NULL;
    }
    *out_size = b.size;
    return data;
}

static inline int expect_pixel(const QwImagePixels *img, uint32_t ox, uint32_t oy,
                        uint32_t sx, uint32_t sy)
{
    const uint8_t *p = img->pixels + (size_t)oy * img->stride + (size_t)ox * 4u;
    return p[0] == pat_r(sx, sy) && p[1] == pat_g(sx, sy) &&
           p[2] == pat_b(sx, sy) && p[3] == 255u;
}

/* ------------------------------------------------------------ BMP build --- */

static inline uint8_t *make_bmp(uint32_t w, uint32_t h, int bpp, int top_down,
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

/* Fixture loader shared by PNG/BMP/JPEG/TIFF/interlaced tests. */
static inline uint8_t *read_fixture(const char *name, size_t *out_size)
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

#endif /* QUIREWISE_IMAGE_STREAM_TEST_UTIL_H */
