/* Permanent ALG3 Image Phase A test: qwimage_pixels_rotate_quarter over
 * GRAY8/RGB24/RGBA32, lossless quarter turns, 4-turn identity, strided input,
 * error/budget/cancel contracts. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/pixels.h"
#include "quirewise/image/transform.h"

static int failures;
#define CHECK(c, m) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, m); } } while (0)

static int cancel_now(void *ctx)
{
    (void)ctx;
    return 1;
}

static size_t channels_of(QwImagePixelFormat format)
{
    switch (format) {
        case QWIMAGE_PIXEL_GRAY8: return 1u;
        case QWIMAGE_PIXEL_RGB24: return 3u;
        case QWIMAGE_PIXEL_RGBA32: return 4u;
        default: return 0u;
    }
}

static void fill_pattern(uint8_t *pixels, size_t stride, uint32_t w, uint32_t h,
                         size_t ch)
{
    uint32_t x, y;
    size_t c;
    for (y = 0u; y < h; y++) {
        for (x = 0u; x < w; x++) {
            for (c = 0u; c < ch; c++) {
                pixels[(size_t)y * stride + (size_t)x * ch + c] =
                    (uint8_t)((x * 37u + y * 53u + c * 71u + 11u) & 0xffu);
            }
        }
    }
}

static void check_rotated(const QwImagePixels *out, const uint8_t *src,
                          size_t src_stride, uint32_t w, uint32_t h, size_t ch,
                          int turns, const char *tag)
{
    uint32_t ox, oy, ow, oh;
    ow = (turns & 1) ? h : w;
    oh = (turns & 1) ? w : h;
    CHECK(out->width == ow && out->height == oh, tag);
    CHECK(out->stride == (size_t)ow * ch && out->size == out->stride * oh, tag);
    for (oy = 0u; oy < oh; oy++) {
        for (ox = 0u; ox < ow; ox++) {
            uint32_t sx, sy;
            size_t c;
            switch (turns) {
                case 1: sx = oy; sy = h - 1u - ox; break;
                case 2: sx = w - 1u - ox; sy = h - 1u - oy; break;
                case 3: sx = w - 1u - oy; sy = ox; break;
                default: sx = ox; sy = oy; break;
            }
            for (c = 0u; c < ch; c++) {
                uint8_t a = out->pixels[(size_t)oy * out->stride + (size_t)ox * ch + c];
                uint8_t b = src[(size_t)sy * src_stride + (size_t)sx * ch + c];
                if (a != b) {
                    failures++;
                    fprintf(stderr, "FAIL rotate %s turns=%d pixel (%u,%u) ch=%zu got=%u want=%u\n",
                            tag, turns, ox, oy, c, (unsigned)a, (unsigned)b);
                    return;
                }
            }
        }
    }
}

int main(void)
{
    static const QwImagePixelFormat formats[] = {
        QWIMAGE_PIXEL_GRAY8, QWIMAGE_PIXEL_RGB24, QWIMAGE_PIXEL_RGBA32 };
    size_t fi;
    for (fi = 0u; fi < sizeof(formats) / sizeof(formats[0]); fi++) {
        QwImagePixelFormat format = formats[fi];
        size_t ch = channels_of(format);
        uint32_t w = 5u, h = 3u;
        size_t stride = (size_t)w * ch + 3u; /* non-tight input stride */
        QwImagePixels src;
        int turns;
        memset(&src, 0, sizeof(src));
        src.pixels = (uint8_t *)calloc(stride * h, 1u);
        CHECK(src.pixels != NULL, "allocate source");
        if (src.pixels == NULL) {
            continue;
        }
        fill_pattern(src.pixels, stride, w, h, ch);
        src.size = stride * h;
        src.stride = stride;
        src.width = w;
        src.height = h;
        src.format = format;
        for (turns = 0; turns <= 4; turns++) {
            QwImagePixels out;
            QwStatus st = qwimage_pixels_rotate_quarter(&src, turns, NULL, &out);
            CHECK(st == QW_STATUS_OK, "rotate status");
            if (st != QW_STATUS_OK) {
                CHECK(out.pixels == NULL && out.size == 0u, "failed output zeroed");
                continue;
            }
            check_rotated(&out, src.pixels, stride, w, h, ch,
                          ((turns % 4) + 4) % 4, "format");
            if (turns == 1) {
                QwImagePixels r2, r3, r4;
                CHECK(qwimage_pixels_rotate_quarter(&out, 1, NULL, &r2) == QW_STATUS_OK,
                      "second turn");
                CHECK(qwimage_pixels_rotate_quarter(&r2, 1, NULL, &r3) == QW_STATUS_OK,
                      "third turn");
                CHECK(qwimage_pixels_rotate_quarter(&r3, 1, NULL, &r4) == QW_STATUS_OK,
                      "fourth turn");
                CHECK(r4.width == w && r4.height == h && r4.size == (size_t)w * h * ch,
                      "four turns restore dimensions");
                if (r4.pixels != NULL) {
                    uint32_t x, y;
                    size_t c;
                    for (y = 0u; y < h; y++) {
                        for (x = 0u; x < w; x++) {
                            for (c = 0u; c < ch; c++) {
                                uint8_t a = r4.pixels[((size_t)y * w + x) * ch + c];
                                uint8_t b = src.pixels[(size_t)y * stride + (size_t)x * ch + c];
                                if (a != b) {
                                    failures++;
                                    fprintf(stderr, "FAIL four-turn identity at (%u,%u)\n", x, y);
                                    x = w; y = h; break;
                                }
                            }
                        }
                    }
                }
                qwimage_pixels_release(&r4);
                qwimage_pixels_release(&r3);
                qwimage_pixels_release(&r2);
            }
            qwimage_pixels_release(&out);
        }
        /* Error contracts. */
        {
            QwImagePixels out;
            QwImagePixelsRotateOptions opts;
            QwStatus st;
            memset(&out, 0, sizeof(out));
            CHECK(qwimage_pixels_rotate_quarter(NULL, 1, NULL, &out) == QW_STATUS_ERR_INVALID_ARGUMENT,
                  "null src rejected");
            CHECK(qwimage_pixels_rotate_quarter(&src, 1, NULL, NULL) == QW_STATUS_ERR_INVALID_ARGUMENT,
                  "null out rejected");
            {
                QwImagePixels *self = &src;
                CHECK(qwimage_pixels_rotate_quarter(&src, 1, NULL, self) ==
                          QW_STATUS_ERR_INVALID_ARGUMENT,
                      "out == src alias rejected");
                CHECK(src.pixels != NULL && src.width == w &&
                          src.height == h,
                      "alias rejection leaves source untouched");
            }
            {
                QwImagePixels bad = src;
                bad.format = (QwImagePixelFormat)99;
                CHECK(qwimage_pixels_rotate_quarter(&bad, 1, NULL, &out) ==
                      QW_STATUS_ERR_UNSUPPORTED, "bad format rejected");
            }
            {
                QwImagePixels bad = src;
                bad.stride = (size_t)w * ch - 1u;
                CHECK(qwimage_pixels_rotate_quarter(&bad, 1, NULL, &out) ==
                      QW_STATUS_ERR_INVALID_ARGUMENT, "bad stride rejected");
            }
            qwimage_pixels_rotate_options_init(&opts);
            opts.max_output_bytes = 1u;
            CHECK(qwimage_pixels_rotate_quarter(&src, 1, &opts, &out) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT, "max_output_bytes enforced");
            qwimage_pixels_rotate_options_init(&opts);
            opts.cancel = cancel_now;
            CHECK(qwimage_pixels_rotate_quarter(&src, 1, &opts, &out) ==
                  QW_STATUS_ERR_CANCELLED, "cancel enforced");
            st = qwimage_pixels_rotate_quarter(&src, 7, NULL, &out);
            CHECK(st == QW_STATUS_OK, "7 turns == 3 turns");
            if (st == QW_STATUS_OK) {
                check_rotated(&out, src.pixels, stride, w, h, ch, 3, "mod4");
                qwimage_pixels_release(&out);
            }
        }
        free(src.pixels);
    }
    if (failures != 0) {
        fprintf(stderr, "image_transform_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("image_transform_test passed\n");
    return 0;
}
