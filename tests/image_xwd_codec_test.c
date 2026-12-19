/* Focused XWD codec tests.
 *
 * Covers the 24-bit direct-colour path (three bytes per pixel, including the
 * 8x6 fixture and rows whose bytes_per_line carries alignment padding) and
 * the other XWD pixel layouts: indexed 1/8-bit, masked 16-bit and masked
 * 32-bit truecolour in both byte orders, plus malformed inputs.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/pixels.h"

#ifndef QUIREWISE_IMAGE_XWD_DATA_DIR
#  define QUIREWISE_IMAGE_XWD_DATA_DIR "tests/data/formats"
#endif

#define XWD_HEADER_SIZE 100u

typedef struct XwdSpec {
    uint32_t width;
    uint32_t height;
    uint32_t bpp;
    uint32_t bpl;
    uint32_t byte_order;
    uint32_t bit_order;
    uint32_t red_mask;
    uint32_t green_mask;
    uint32_t blue_mask;
    uint32_t ncolors;
} XwdSpec;

static int checks = 0;
static int failures = 0;

static void check(int condition, const char *what)
{
    checks++;
    if (!condition) {
        failures++;
        fprintf(stderr, "xwd_codec_test: FAIL %s\n", what);
    }
}

static void put_u32_be(unsigned char *bytes, size_t offset, uint32_t value)
{
    bytes[offset] = (unsigned char)((value >> 24) & 0xffu);
    bytes[offset + 1u] = (unsigned char)((value >> 16) & 0xffu);
    bytes[offset + 2u] = (unsigned char)((value >> 8) & 0xffu);
    bytes[offset + 3u] = (unsigned char)(value & 0xffu);
}

static void put_u16_be(unsigned char *bytes, size_t offset, uint16_t value)
{
    bytes[offset] = (unsigned char)((value >> 8) & 0xffu);
    bytes[offset + 1u] = (unsigned char)(value & 0xffu);
}

/* Build a 100-byte XWD v7 header, optional palette entries, and pixel rows.
 * The caller owns the returned buffer. */
static unsigned char *xwd_build(const XwdSpec *spec,
                                const unsigned char *palette_entries,
                                const unsigned char *pixels, size_t *size)
{
    size_t total = (size_t)XWD_HEADER_SIZE + (size_t)spec->ncolors * 12u +
                   (size_t)spec->bpl * spec->height;
    unsigned char *bytes = (unsigned char *)calloc(total ? total : 1u, 1u);
    size_t pixels_offset;
    if (bytes == NULL) return NULL;
    put_u32_be(bytes, 0u, XWD_HEADER_SIZE);
    put_u32_be(bytes, 4u, 7u);
    put_u32_be(bytes, 8u, 2u); /* ZPixmap */
    put_u32_be(bytes, 12u, spec->bpp == 1u ? 1u : spec->bpp);
    put_u32_be(bytes, 16u, spec->width);
    put_u32_be(bytes, 20u, spec->height);
    put_u32_be(bytes, 24u, 0u);
    put_u32_be(bytes, 28u, spec->byte_order);
    put_u32_be(bytes, 32u, 32u);
    put_u32_be(bytes, 36u, spec->bit_order);
    put_u32_be(bytes, 40u, 32u);
    put_u32_be(bytes, 44u, spec->bpp);
    put_u32_be(bytes, 48u, spec->bpl);
    put_u32_be(bytes, 52u, spec->bpp >= 16u ? 4u : 3u);
    put_u32_be(bytes, 56u, spec->red_mask);
    put_u32_be(bytes, 60u, spec->green_mask);
    put_u32_be(bytes, 64u, spec->blue_mask);
    put_u32_be(bytes, 68u, 8u);
    put_u32_be(bytes, 72u, 0u);
    put_u32_be(bytes, 76u, spec->ncolors);
    put_u32_be(bytes, 80u, spec->width);
    put_u32_be(bytes, 84u, spec->height);
    if (spec->ncolors > 0u && palette_entries != NULL) {
        memcpy(bytes + XWD_HEADER_SIZE, palette_entries,
               (size_t)spec->ncolors * 12u);
    }
    pixels_offset = (size_t)XWD_HEADER_SIZE + (size_t)spec->ncolors * 12u;
    if (pixels != NULL && spec->bpl * spec->height > 0u) {
        memcpy(bytes + pixels_offset, pixels,
               (size_t)spec->bpl * spec->height);
    }
    *size = total;
    return bytes;
}

static unsigned char pix_r(uint32_t x, uint32_t y)
{
    return (unsigned char)((x * 37u + y * 17u + 5u) & 0xffu);
}

static unsigned char pix_g(uint32_t x, uint32_t y)
{
    return (unsigned char)((x * 11u + y * 43u + 23u) & 0xffu);
}

static unsigned char pix_b(uint32_t x, uint32_t y)
{
    return (unsigned char)((x * 29u + y * 7u + 61u) & 0xffu);
}

static void check_rgb(const QwImagePixels *image, uint32_t width,
                      uint32_t height, const unsigned char *expected,
                      const char *name)
{
    char label[160];
    size_t count = (size_t)width * height;
    size_t index;
    int mismatches = 0;

    snprintf(label, sizeof(label), "%s: dimensions", name);
    check(image->width == width && image->height == height, label);
    snprintf(label, sizeof(label), "%s: RGB24 output", name);
    check(image->format == QWIMAGE_PIXEL_RGB24, label);
    if (image->format != QWIMAGE_PIXEL_RGB24 || image->pixels == NULL ||
        image->width != width || image->height != height) {
        return;
    }
    for (index = 0u; index < count; ++index) {
        size_t y = index / width;
        size_t x = index % width;
        const unsigned char *row = image->pixels + y * image->stride;
        const unsigned char *want = expected + index * 3u;
        if (row[x * 3u] != want[0] || row[x * 3u + 1u] != want[1] ||
            row[x * 3u + 2u] != want[2]) {
            if (mismatches == 0) {
                fprintf(stderr,
                        "xwd_codec_test: %s first mismatch at (%u,%u): "
                        "got (%u,%u,%u) want (%u,%u,%u)\n",
                        name, (unsigned)x, (unsigned)y, row[x * 3u],
                        row[x * 3u + 1u], row[x * 3u + 2u], want[0], want[1],
                        want[2]);
            }
            mismatches++;
        }
    }
    snprintf(label, sizeof(label), "%s: RGB bytes", name);
    check(mismatches == 0, label);
}

static void test_fixture_24bit(void)
{
    char path[1024];
    char reference_path[1024];
    unsigned char *data;
    unsigned char *reference;
    long length;
    FILE *file;
    QwImagePixels image;
    size_t size = 0u;
    size_t reference_size = 0u;
    QwStatus status;

    snprintf(path, sizeof(path), "%s/xwd_24bit_8x6.xwd",
             QUIREWISE_IMAGE_XWD_DATA_DIR);
    snprintf(reference_path, sizeof(reference_path),
             "%s/xwd_24bit_8x6.xwd.rgb24", QUIREWISE_IMAGE_XWD_DATA_DIR);
    data = (unsigned char *)malloc(4096u);
    reference = (unsigned char *)malloc(4096u);
    if (data == NULL || reference == NULL) {
        free(data);
        free(reference);
        check(0, "fixture buffers allocated");
        return;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        free(data);
        free(reference);
        check(0, "fixture xwd_24bit_8x6.xwd opened");
        return;
    }
    length = (long)fread(data, 1u, 4096u, file);
    fclose(file);
    if (length <= 0) {
        free(data);
        free(reference);
        check(0, "fixture xwd_24bit_8x6.xwd read");
        return;
    }
    size = (size_t)length;
    file = fopen(reference_path, "rb");
    if (file == NULL) {
        free(data);
        free(reference);
        check(0, "fixture reference opened");
        return;
    }
    length = (long)fread(reference, 1u, 4096u, file);
    fclose(file);
    if (length != 144) {
        free(data);
        free(reference);
        check(0, "fixture reference is 144 bytes");
        return;
    }
    reference_size = (size_t)length;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(data, size, &image);
    check(status == QW_STATUS_OK, "fixture 24bpp 8x6 decodes");
    if (status == QW_STATUS_OK) {
        check(image.width == 8u && image.height == 6u &&
                  image.format == QWIMAGE_PIXEL_RGB24 &&
                  image.stride == 24u && image.size == reference_size,
              "fixture 24bpp 8x6 geometry");
        check(image.pixels != NULL &&
                  memcmp(image.pixels, reference, reference_size) == 0,
              "fixture 24bpp 8x6 pixels match reference");
        qwimage_pixels_release(&image);
    }
    free(data);
    free(reference);
}

static void test_24bit_rows(const char *name, uint32_t width, uint32_t height,
                            uint32_t bpl, uint32_t byte_order)
{
    XwdSpec spec;
    unsigned char *pixels;
    unsigned char *expected;
    unsigned char *bytes;
    size_t size = 0u;
    size_t pixels_size = (size_t)bpl * height;
    size_t x;
    size_t y;
    QwImagePixels image;
    QwStatus status;
    char label[160];

    pixels = (unsigned char *)malloc(pixels_size);
    expected = (unsigned char *)malloc((size_t)width * height * 3u);
    if (pixels == NULL || expected == NULL) {
        free(pixels);
        free(expected);
        check(0, "24-bit row buffers allocated");
        return;
    }
    memset(pixels, 0xee, pixels_size);
    memset(&spec, 0, sizeof(spec));
    spec.width = width;
    spec.height = height;
    spec.bpp = 24u;
    spec.bpl = bpl;
    spec.byte_order = byte_order;
    for (y = 0u; y < height; ++y) {
        unsigned char *row = pixels + y * bpl;
        for (x = 0u; x < width; ++x) {
            uint32_t r = pix_r((uint32_t)x, (uint32_t)y);
            uint32_t g = pix_g((uint32_t)x, (uint32_t)y);
            uint32_t b = pix_b((uint32_t)x, (uint32_t)y);
            size_t offset = x * 3u;
            size_t out = ((size_t)y * width + x) * 3u;
            if (byte_order == 0u) {
                row[offset] = (unsigned char)b;
                row[offset + 1u] = (unsigned char)g;
                row[offset + 2u] = (unsigned char)r;
            } else {
                row[offset] = (unsigned char)r;
                row[offset + 1u] = (unsigned char)g;
                row[offset + 2u] = (unsigned char)b;
            }
            expected[out] = (unsigned char)r;
            expected[out + 1u] = (unsigned char)g;
            expected[out + 2u] = (unsigned char)b;
        }
    }
    bytes = xwd_build(&spec, NULL, pixels, &size);
    free(pixels);
    snprintf(label, sizeof(label), "%s: probe", name);
    check(bytes != NULL, label);
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        snprintf(label, sizeof(label), "%s: decode", name);
        status = qwimage_pixels_decode(bytes, size, &image);
        check(status == QW_STATUS_OK, label);
        if (status == QW_STATUS_OK) {
            check_rgb(&image, width, height, expected, name);
            qwimage_pixels_release(&image);
        }
        free(bytes);
    }
    free(expected);
}

static void test_24bit_padding(void)
{
    test_24bit_rows("24bpp 5x3 bpl=16 LSBFirst", 5u, 3u, 16u, 0u);
    test_24bit_rows("24bpp 5x3 bpl=16 MSBFirst", 5u, 3u, 16u, 1u);
    test_24bit_rows("24bpp 7x2 bpl=24 LSBFirst", 7u, 2u, 24u, 0u);
    test_24bit_rows("24bpp 7x2 bpl=24 MSBFirst", 7u, 2u, 24u, 1u);
    test_24bit_rows("24bpp 8x6 bpl=24 LSBFirst", 8u, 6u, 24u, 0u);
    test_24bit_rows("24bpp 8x6 bpl=24 MSBFirst", 8u, 6u, 24u, 1u);
}

/* Masked-channel expansion rounds to nearest: (value * 255 + max / 2) / max. */
static unsigned char scale_bits(uint32_t value, uint32_t max)
{
    return (unsigned char)((value * 255u + max / 2u) / max);
}

static unsigned char expand5(uint32_t value)
{
    return scale_bits(value, 31u);
}

static unsigned char expand6(uint32_t value)
{
    return scale_bits(value, 63u);
}

static void test_16bit(void)
{
    XwdSpec spec;
    unsigned char *pixels;
    unsigned char *expected;
    unsigned char *bytes;
    size_t size = 0u;
    uint32_t width = 5u;
    uint32_t height = 3u;
    uint32_t bpl = 12u;
    uint32_t x;
    uint32_t y;
    QwImagePixels image;
    QwStatus status;

    pixels = (unsigned char *)malloc((size_t)bpl * height);
    expected = (unsigned char *)malloc((size_t)width * height * 3u);
    if (pixels == NULL || expected == NULL) {
        free(pixels);
        free(expected);
        check(0, "16-bit buffers allocated");
        return;
    }
    memset(pixels, 0x5a, (size_t)bpl * height);
    memset(&spec, 0, sizeof(spec));
    spec.width = width;
    spec.height = height;
    spec.bpp = 16u;
    spec.bpl = bpl;
    spec.byte_order = 0u;
    spec.red_mask = 0x7c00u;
    spec.green_mask = 0x03e0u;
    spec.blue_mask = 0x001fu;
    for (y = 0u; y < height; ++y) {
        unsigned char *row = pixels + y * bpl;
        for (x = 0u; x < width; ++x) {
            uint32_t r5 = (x * 7u + y * 3u) & 0x1fu;
            uint32_t g5 = (x * 5u + y * 9u + 1u) & 0x1fu;
            uint32_t b5 = (x * 3u + y * 7u + 2u) & 0x1fu;
            uint32_t value = (r5 << 10) | (g5 << 5) | b5;
            size_t out = ((size_t)y * width + x) * 3u;
            row[x * 2u] = (unsigned char)(value & 0xffu);
            row[x * 2u + 1u] = (unsigned char)((value >> 8) & 0xffu);
            expected[out] = expand5(r5);
            expected[out + 1u] = expand5(g5);
            expected[out + 2u] = expand5(b5);
        }
    }
    bytes = xwd_build(&spec, NULL, pixels, &size);
    free(pixels);
    check(bytes != NULL, "16bpp probe buffer built");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        check(status == QW_STATUS_OK, "16bpp 5x3 LSBFirst bpl=12 decodes");
        if (status == QW_STATUS_OK) {
            check_rgb(&image, width, height, expected, "16bpp 5x3 LSBFirst");
            qwimage_pixels_release(&image);
        }
        free(bytes);
    }
    free(expected);

    /* 16bpp MSBFirst with 5-6-5 masks and row padding. */
    width = 3u;
    height = 2u;
    bpl = 8u;
    pixels = (unsigned char *)malloc((size_t)bpl * height);
    expected = (unsigned char *)malloc((size_t)width * height * 3u);
    if (pixels == NULL || expected == NULL) {
        free(pixels);
        free(expected);
        check(0, "16-bit MSB buffers allocated");
        return;
    }
    memset(pixels, 0xa5, (size_t)bpl * height);
    spec.width = width;
    spec.height = height;
    spec.bpl = bpl;
    spec.byte_order = 1u;
    spec.red_mask = 0xf800u;
    spec.green_mask = 0x07e0u;
    spec.blue_mask = 0x001fu;
    for (y = 0u; y < height; ++y) {
        unsigned char *row = pixels + y * bpl;
        for (x = 0u; x < width; ++x) {
            uint32_t r5 = (x * 11u + y * 4u) & 0x1fu;
            uint32_t g6 = (x * 13u + y * 5u + 3u) & 0x3fu;
            uint32_t b5 = (x * 9u + y * 6u + 7u) & 0x1fu;
            uint32_t value = (r5 << 11) | (g6 << 5) | b5;
            size_t out = ((size_t)y * width + x) * 3u;
            row[x * 2u] = (unsigned char)((value >> 8) & 0xffu);
            row[x * 2u + 1u] = (unsigned char)(value & 0xffu);
            expected[out] = expand5(r5);
            expected[out + 1u] = expand6(g6);
            expected[out + 2u] = expand5(b5);
        }
    }
    bytes = xwd_build(&spec, NULL, pixels, &size);
    free(pixels);
    check(bytes != NULL, "16bpp MSB probe buffer built");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        check(status == QW_STATUS_OK, "16bpp 3x2 MSBFirst bpl=8 decodes");
        if (status == QW_STATUS_OK) {
            check_rgb(&image, width, height, expected, "16bpp 3x2 MSBFirst");
            qwimage_pixels_release(&image);
        }
        free(bytes);
    }
    free(expected);
}

static void test_32bit(void)
{
    XwdSpec spec;
    unsigned char *pixels;
    unsigned char *expected;
    unsigned char *bytes;
    size_t size = 0u;
    uint32_t width = 6u;
    uint32_t height = 2u;
    uint32_t bpl = 28u;
    uint32_t x;
    uint32_t y;
    QwImagePixels image;
    QwStatus status;

    /* MSBFirst, masks 0xff0000/0xff00/0xff: bytes are padding, R, G, B. */
    pixels = (unsigned char *)malloc((size_t)bpl * height);
    expected = (unsigned char *)malloc((size_t)width * height * 3u);
    if (pixels == NULL || expected == NULL) {
        free(pixels);
        free(expected);
        check(0, "32-bit buffers allocated");
        return;
    }
    memset(pixels, 0x77, (size_t)bpl * height);
    memset(&spec, 0, sizeof(spec));
    spec.width = width;
    spec.height = height;
    spec.bpp = 32u;
    spec.bpl = bpl;
    spec.byte_order = 1u;
    spec.red_mask = 0xff0000u;
    spec.green_mask = 0xff00u;
    spec.blue_mask = 0xffu;
    for (y = 0u; y < height; ++y) {
        unsigned char *row = pixels + y * bpl;
        for (x = 0u; x < width; ++x) {
            uint32_t r = pix_r(x + 9u, y + 4u);
            uint32_t g = pix_g(x + 3u, y + 8u);
            uint32_t b = pix_b(x + 6u, y + 2u);
            size_t out = ((size_t)y * width + x) * 3u;
            row[x * 4u] = 0u;
            row[x * 4u + 1u] = (unsigned char)r;
            row[x * 4u + 2u] = (unsigned char)g;
            row[x * 4u + 3u] = (unsigned char)b;
            expected[out] = (unsigned char)r;
            expected[out + 1u] = (unsigned char)g;
            expected[out + 2u] = (unsigned char)b;
        }
    }
    bytes = xwd_build(&spec, NULL, pixels, &size);
    free(pixels);
    check(bytes != NULL, "32bpp MSB probe buffer built");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        check(status == QW_STATUS_OK, "32bpp 6x2 MSBFirst bpl=28 decodes");
        if (status == QW_STATUS_OK) {
            check_rgb(&image, width, height, expected, "32bpp 6x2 MSBFirst");
            qwimage_pixels_release(&image);
        }
        free(bytes);
    }
    free(expected);

    /* LSBFirst with masks 0xff/0xff00/0xff0000: bytes are R, G, B, padding. */
    width = 5u;
    height = 2u;
    bpl = 24u;
    pixels = (unsigned char *)malloc((size_t)bpl * height);
    expected = (unsigned char *)malloc((size_t)width * height * 3u);
    if (pixels == NULL || expected == NULL) {
        free(pixels);
        free(expected);
        check(0, "32-bit LSB buffers allocated");
        return;
    }
    memset(pixels, 0x33, (size_t)bpl * height);
    spec.width = width;
    spec.height = height;
    spec.bpl = bpl;
    spec.byte_order = 0u;
    spec.red_mask = 0xffu;
    spec.green_mask = 0xff00u;
    spec.blue_mask = 0xff0000u;
    for (y = 0u; y < height; ++y) {
        unsigned char *row = pixels + y * bpl;
        for (x = 0u; x < width; ++x) {
            uint32_t r = pix_r(x + 2u, y + 6u);
            uint32_t g = pix_g(x + 7u, y + 1u);
            uint32_t b = pix_b(x + 4u, y + 5u);
            size_t out = ((size_t)y * width + x) * 3u;
            row[x * 4u] = (unsigned char)r;
            row[x * 4u + 1u] = (unsigned char)g;
            row[x * 4u + 2u] = (unsigned char)b;
            row[x * 4u + 3u] = 0u;
            expected[out] = (unsigned char)r;
            expected[out + 1u] = (unsigned char)g;
            expected[out + 2u] = (unsigned char)b;
        }
    }
    bytes = xwd_build(&spec, NULL, pixels, &size);
    free(pixels);
    check(bytes != NULL, "32bpp LSB probe buffer built");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        check(status == QW_STATUS_OK, "32bpp 5x2 LSBFirst bpl=24 decodes");
        if (status == QW_STATUS_OK) {
            check_rgb(&image, width, height, expected, "32bpp 5x2 LSBFirst");
            qwimage_pixels_release(&image);
        }
        free(bytes);
    }
    free(expected);
}

static void test_indexed(void)
{
    XwdSpec spec;
    unsigned char palette[5 * 12];
    unsigned char pixels[16];
    unsigned char expected[5 * 2 * 3];
    unsigned char *bytes;
    size_t size = 0u;
    QwImagePixels image;
    QwStatus status;
    uint32_t i;

    memset(palette, 0, sizeof(palette));
    for (i = 0u; i < 5u; ++i) {
        unsigned char r = (unsigned char)(0x11u + i * 0x21u);
        unsigned char g = (unsigned char)(0x22u + i * 0x13u);
        unsigned char b = (unsigned char)(0x33u + i * 0x0du);
        put_u32_be(palette, i * 12u, i);
        put_u16_be(palette, i * 12u + 4u, (uint16_t)((uint16_t)r << 8 | r));
        put_u16_be(palette, i * 12u + 6u, (uint16_t)((uint16_t)g << 8 | g));
        put_u16_be(palette, i * 12u + 8u, (uint16_t)((uint16_t)b << 8 | b));
    }
    memset(&spec, 0, sizeof(spec));
    spec.width = 5u;
    spec.height = 2u;
    spec.bpp = 8u;
    spec.bpl = 8u; /* one row carries 5 indices + 3 padding bytes */
    spec.byte_order = 0u;
    spec.ncolors = 5u;
    memset(pixels, 0xee, sizeof(pixels));
    pixels[0] = 0u;
    pixels[1] = 1u;
    pixels[2] = 2u;
    pixels[3] = 3u;
    pixels[4] = 4u;
    pixels[8] = 4u;
    pixels[9] = 3u;
    pixels[10] = 2u;
    pixels[11] = 1u;
    pixels[12] = 0u;
    for (i = 0u; i < 5u; ++i) {
        uint32_t index = i;
        expected[i * 3u] = (unsigned char)(0x11u + index * 0x21u);
        expected[i * 3u + 1u] = (unsigned char)(0x22u + index * 0x13u);
        expected[i * 3u + 2u] = (unsigned char)(0x33u + index * 0x0du);
    }
    for (i = 0u; i < 5u; ++i) {
        uint32_t index = 4u - i;
        expected[(5u + i) * 3u] = (unsigned char)(0x11u + index * 0x21u);
        expected[(5u + i) * 3u + 1u] = (unsigned char)(0x22u + index * 0x13u);
        expected[(5u + i) * 3u + 2u] = (unsigned char)(0x33u + index * 0x0du);
    }
    bytes = xwd_build(&spec, palette, pixels, &size);
    check(bytes != NULL, "8bpp palette buffer built");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, size, &image);
        check(status == QW_STATUS_OK, "8bpp 5x2 palette decodes");
        if (status == QW_STATUS_OK) {
            check_rgb(&image, 5u, 2u, expected, "8bpp palette");
            qwimage_pixels_release(&image);
        }
        free(bytes);
    }
    (void)palette;
}

static void test_1bit(void)
{
    unsigned char palette[2 * 12];
    unsigned char pixels[2 * 2];
    unsigned char expected[9 * 2 * 3];
    unsigned char *bytes;
    size_t size = 0u;
    uint32_t order;
    uint32_t x;
    uint32_t y;

    memset(palette, 0, sizeof(palette));
    put_u32_be(palette, 0u, 0u);
    put_u16_be(palette, 4u, 0x0a0au);
    put_u16_be(palette, 6u, 0x1414u);
    put_u16_be(palette, 8u, 0x1e1eu);
    put_u32_be(palette, 12u, 1u);
    put_u16_be(palette, 16u, 0xc8c8u);
    put_u16_be(palette, 18u, 0xd2d2u);
    put_u16_be(palette, 20u, 0xdcdcu);

    for (order = 0u; order < 2u; ++order) {
        XwdSpec spec;
        memset(pixels, 0, sizeof(pixels));
        memset(&spec, 0, sizeof(spec));
        spec.width = 9u;
        spec.height = 2u;
        spec.bpp = 1u;
        spec.bpl = 2u; /* 9 bits need 2 bytes per row */
        spec.byte_order = 1u;
        spec.bit_order = order;
        spec.ncolors = 2u;
        for (y = 0u; y < 2u; ++y) {
            unsigned char *row = pixels + y * 2u;
            for (x = 0u; x < 9u; ++x) {
                uint32_t index = (x + y) & 1u;
                size_t out = ((size_t)y * 9u + x) * 3u;
                if (order == 0u) {
                    row[x >> 3] |= (unsigned char)(index << (x & 7u));
                } else {
                    row[x >> 3] |= (unsigned char)(index << (7u - (x & 7u)));
                }
                expected[out] = index == 0u ? 0x0au : 0xc8u;
                expected[out + 1u] = index == 0u ? 0x14u : 0xd2u;
                expected[out + 2u] = index == 0u ? 0x1eu : 0xdcu;
            }
        }
        bytes = xwd_build(&spec, palette, pixels, &size);
        check(bytes != NULL, "1bpp buffer built");
        if (bytes != NULL) {
            QwImagePixels image;
            QwStatus status;
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode(bytes, size, &image);
            check(status == QW_STATUS_OK, "1bpp 9x2 decodes");
            if (status == QW_STATUS_OK) {
                check_rgb(&image, 9u, 2u, expected,
                          order == 0u ? "1bpp bit_order=LSB" :
                                        "1bpp bit_order=MSB");
                qwimage_pixels_release(&image);
            }
            free(bytes);
        }
    }
}

static void test_malformed(void)
{
    XwdSpec spec;
    unsigned char *pixels;
    unsigned char *bytes;
    unsigned char *copy;
    size_t size = 0u;
    QwImagePixels image;
    QwStatus status;

    /* Valid 24bpp 8x6 (bpl=24), then truncate, extend, or shrink bytes_per_line. */
    pixels = (unsigned char *)calloc(24u * 6u, 1u);
    if (pixels == NULL) {
        check(0, "malformed buffers allocated");
        return;
    }
    memset(&spec, 0, sizeof(spec));
    spec.width = 8u;
    spec.height = 6u;
    spec.bpp = 24u;
    spec.bpl = 24u;
    bytes = xwd_build(&spec, NULL, pixels, &size);
    free(pixels);
    check(bytes != NULL, "malformed base buffer built");
    if (bytes == NULL) return;

    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(bytes, size - 1u, &image);
    check(status != QW_STATUS_OK && image.pixels == NULL,
          "truncated 24bpp row buffer rejected");
    qwimage_pixels_release(&image);

    copy = (unsigned char *)malloc(size + 1u);
    if (copy != NULL) {
        memcpy(copy, bytes, size);
        copy[size] = 0u;
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(copy, size + 1u, &image);
        check(status != QW_STATUS_OK && image.pixels == NULL,
              "24bpp buffer with trailing byte rejected");
        qwimage_pixels_release(&image);
        free(copy);
    }
    free(bytes);

    /* bytes_per_line below width * 3 must be rejected by the probe. */
    spec.bpl = 23u;
    pixels = (unsigned char *)calloc(23u * 6u, 1u);
    if (pixels != NULL) {
        bytes = xwd_build(&spec, NULL, pixels, &size);
        free(pixels);
        if (bytes != NULL) {
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode(bytes, size, &image);
            check(status != QW_STATUS_OK && image.pixels == NULL,
                  "24bpp short bytes_per_line rejected");
            qwimage_pixels_release(&image);
            free(bytes);
        }
    }
}

int main(void)
{
    test_fixture_24bit();
    test_24bit_padding();
    test_16bit();
    test_32bit();
    test_indexed();
    test_1bit();
    test_malformed();
    printf("xwd_codec_test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
