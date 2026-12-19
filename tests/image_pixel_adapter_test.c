/* Quirewise::Image pixel adapter tests (the pixel adapter).
 *
 * Exercises the private QwImagePixels <-> Quirewise::Pixel (Quirewise Pixel) adapter with
 * hand-computed byte vectors frozen against the independent reference
 * vectors: alpha-straight/premultiplied filtering,
 * semi-transparent edges, rotation, shear/tilt, up/downscaling, large strides,
 * banding/full-page consistency, composite and flatten policies.  Public
 * Image headers plus the private adapter header only; no SDK or sampling-baseline symbols. */

#include "internal/image_pixel_adapter.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_failures;
static int g_checks;

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++g_checks;                                                          \
        if (!(cond)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

#define CHECK_STATUS(got, want)                                              \
    do {                                                                     \
        QwStatus g_ = (got);                                                 \
        QwStatus w_ = (want);                                                \
        ++g_checks;                                                          \
        if (g_ != w_) {                                                      \
            fprintf(stderr, "FAIL %s:%d: status %d want %d\n", __FILE__,     \
                    __LINE__, (int)g_, (int)w_);                             \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

static uint32_t channels(QwImagePixelFormat format) {
    return format == QWIMAGE_PIXEL_GRAY8
               ? 1u
               : (format == QWIMAGE_PIXEL_RGB24
                      ? 3u
                      : (format == QWIMAGE_PIXEL_RGBA32 ? 4u : 0u));
}

static QwImagePixels make_image(const uint8_t *pixels, uint32_t width,
                                uint32_t height, QwImagePixelFormat format) {
    QwImagePixels image;
    memset(&image, 0, sizeof(image));
    image.pixels = (uint8_t *)pixels;
    image.width = width;
    image.height = height;
    image.format = format;
    image.stride = (size_t)width * channels(format);
    image.size = image.stride * (size_t)height;
    return image;
}

static void expect_bytes(const char *label, const QwImagePixels *image,
                         const uint8_t *expected, size_t expected_size) {
    ++g_checks;
    if (image->pixels == NULL ||
        image->stride != (size_t)image->width * channels(image->format) ||
        image->size != expected_size || image->size != image->stride * image->height ||
        memcmp(image->pixels, expected, expected_size) != 0) {
        fprintf(stderr, "FAIL %s: image mismatch\n", label);
        ++g_failures;
    }
}

static void expect_zeroed(const char *label, const QwImagePixels *image) {
    ++g_checks;
    if (image->pixels != NULL || image->size != 0u || image->stride != 0u ||
        image->width != 0u || image->height != 0u || image->format != 0) {
        fprintf(stderr, "FAIL %s: output not zeroed\n", label);
        ++g_failures;
    }
}

static QwStatus sample(const QwImagePixels *src, const QwImagePixelAffine *m,
                       uint32_t width, uint32_t height,
                       QwImagePixelFormat format,
                       QwImagePixelSamplingPolicy policy,
                       QwImagePixelSamplingEdge edge, QwImagePixels *out) {
    QwImagePixelSamplingOptions options;
    qwimage_pixel_sampling_options_init(&options);
    options.policy = policy;
    options.edge = edge;
    return qwimage_pixel_adapter_sample(src, m, width, height, format,
                                        &options, out);
}

/* --- 1. storage validation, stride mapping and conversion ------------- */

static void test_storage_and_convert(void) {
    const uint8_t rgb_strided[32] = {
        10, 20, 30, 40, 50, 60, 70, 80, 90, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE,
        0xEE, 100, 110, 120, 130, 140, 150, 160, 170, 180, 0xEE, 0xEE, 0xEE,
        0xEE, 0xEE, 0xEE, 0xEE,
    };
    const uint8_t rgba_expected[24] = {
        10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255,
        100, 110, 120, 255, 130, 140, 150, 255, 160, 170, 180, 255,
    };
    const uint8_t gray_expected[6] = {18, 48, 78, 108, 138, 168};
    const uint8_t rgb_packed[18] = {
        10, 20, 30, 40, 50, 60, 70, 80, 90,
        100, 110, 120, 130, 140, 150, 160, 170, 180,
    };
    QwImagePixels src;
    QwImagePixels out;
    memset(&out, 0, sizeof(out));

    src = make_image(rgb_strided, 3, 2, QWIMAGE_PIXEL_RGB24);
    src.stride = 16;
    src.size = 32;
    CHECK(qwimage_pixel_adapter_validate(&src) == 1);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGBA32, &out),
                 QW_STATUS_OK);
    expect_bytes("strided RGB -> RGBA32", &out, rgba_expected, 24);
    qwimage_pixels_release(&out);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_GRAY8, &out),
                 QW_STATUS_OK);
    expect_bytes("strided RGB -> GRAY8", &out, gray_expected, 6);
    qwimage_pixels_release(&out);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGB24, &out),
                 QW_STATUS_OK);
    expect_bytes("strided RGB -> RGB24 (padding dropped)",
                 &out, rgb_packed, 18);
    qwimage_pixels_release(&out);

    /* Validation negative cases. */
    CHECK(qwimage_pixel_adapter_validate(NULL) == 0);
    src = make_image(rgb_strided, 3, 2, QWIMAGE_PIXEL_RGB24);
    CHECK(qwimage_pixel_adapter_validate(&src) == 1);
    src.stride = 8;
    CHECK(qwimage_pixel_adapter_validate(&src) == 0);
    src.stride = 9;
    src.size = 17;
    CHECK(qwimage_pixel_adapter_validate(&src) == 0);
    src = make_image(rgb_strided, 3, 2, (QwImagePixelFormat)9);
    CHECK(qwimage_pixel_adapter_validate(&src) == 0);
    src = make_image(NULL, 3, 2, QWIMAGE_PIXEL_RGB24);
    CHECK(qwimage_pixel_adapter_validate(&src) == 0);
    src = make_image(rgb_strided, 0, 2, QWIMAGE_PIXEL_RGB24);
    CHECK(qwimage_pixel_adapter_validate(&src) == 0);

    src = make_image(rgb_packed, 3, 2, QWIMAGE_PIXEL_RGB24);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, (QwImagePixelFormat)0,
                                               &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    expect_zeroed("bad dst_format", &out);
    {
        QwImagePixels bad = make_image(rgb_packed, 3, 2, QWIMAGE_PIXEL_RGB24);
        bad.stride = 4;
        CHECK_STATUS(qwimage_pixel_adapter_convert(&bad, QWIMAGE_PIXEL_RGBA32,
                                                   &out),
                     QW_STATUS_ERR_INVALID_ARGUMENT);
        expect_zeroed("bad source", &out);
    }
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_GRAY8, NULL),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
}

static void test_convert_alpha_policy(void) {
    const uint8_t opaque_rgba[8] = {255, 0, 0, 255, 0, 255, 0, 255};
    const uint8_t opaque_rgb[6] = {255, 0, 0, 0, 255, 0};
    const uint8_t opaque_gray[2] = {77, 149};
    const uint8_t partial_rgba[8] = {10, 20, 30, 255, 40, 50, 60, 128};
    const uint8_t gray_src[2] = {10, 200};
    const uint8_t gray_rgb[6] = {10, 10, 10, 200, 200, 200};
    const uint8_t gray_rgba[8] = {10, 10, 10, 255, 200, 200, 200, 255};
    QwImagePixels src;
    QwImagePixels out;
    memset(&out, 0, sizeof(out));

    src = make_image(opaque_rgba, 2, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_GRAY8, &out),
                 QW_STATUS_OK);
    expect_bytes("all-opaque RGBA -> GRAY8", &out, opaque_gray, 2);
    qwimage_pixels_release(&out);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGB24, &out),
                 QW_STATUS_OK);
    expect_bytes("all-opaque RGBA -> RGB24", &out, opaque_rgb, 6);
    qwimage_pixels_release(&out);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGBA32, &out),
                 QW_STATUS_OK);
    expect_bytes("RGBA32 -> RGBA32 copy", &out, opaque_rgba, 8);
    qwimage_pixels_release(&out);

    src = make_image(partial_rgba, 2, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGB24, &out),
                 QW_STATUS_ERR_UNSUPPORTED);
    expect_zeroed("partial alpha -> RGB24 rejected", &out);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_GRAY8, &out),
                 QW_STATUS_ERR_UNSUPPORTED);
    expect_zeroed("partial alpha -> GRAY8 rejected", &out);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGBA32, &out),
                 QW_STATUS_OK);
    expect_bytes("partial alpha straight copy", &out, partial_rgba, 8);
    qwimage_pixels_release(&out);

    src = make_image(gray_src, 2, 1, QWIMAGE_PIXEL_GRAY8);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGB24, &out),
                 QW_STATUS_OK);
    expect_bytes("GRAY8 -> RGB24", &out, gray_rgb, 6);
    qwimage_pixels_release(&out);
    CHECK_STATUS(qwimage_pixel_adapter_convert(&src, QWIMAGE_PIXEL_RGBA32, &out),
                 QW_STATUS_OK);
    expect_bytes("GRAY8 -> RGBA32", &out, gray_rgba, 8);
    qwimage_pixels_release(&out);
}

/* --- 2. white flatten (legacy page-raster policy) --------------------- */

static void test_flatten_white(void) {
    static uint8_t rgba[256u * 256u * 4u];
    uint8_t asymmetric_src[8] = {200, 100, 50, 128, 1, 2, 3, 0};
    const uint8_t asymmetric_rgb[6] = {227, 177, 152, 255, 255, 255};
    const uint8_t gray_src[2] = {0, 255};
    const uint8_t gray_rgb[6] = {0, 0, 0, 255, 255, 255};
    const uint8_t rgb_src[6] = {10, 20, 30, 40, 50, 60};
    QwImagePixels src;
    QwImagePixels out;
    uint32_t c;
    uint32_t a;
    memset(&out, 0, sizeof(out));

    for (a = 0u; a < 256u; ++a) {
        for (c = 0u; c < 256u; ++c) {
            uint8_t *p = rgba + ((size_t)a * 256u + c) * 4u;
            p[0] = (uint8_t)c;
            p[1] = (uint8_t)c;
            p[2] = (uint8_t)c;
            p[3] = (uint8_t)a;
        }
    }
    src = make_image(rgba, 256, 256, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(qwimage_pixel_adapter_flatten_white(&src, &out), QW_STATUS_OK);
    CHECK(out.width == 256u && out.height == 256u &&
          out.format == QWIMAGE_PIXEL_RGB24);
    {
        int mismatches = 0;
        for (a = 0u; a < 256u; ++a) {
            for (c = 0u; c < 256u; ++c) {
                size_t off = ((size_t)a * 256u + c) * 3u;
                unsigned expected =
                    (unsigned)(((unsigned)c * a + 255u * (255u - a) + 127u) /
                               255u);
                if (out.pixels[off] != (uint8_t)expected ||
                    out.pixels[off + 1u] != (uint8_t)expected ||
                    out.pixels[off + 2u] != (uint8_t)expected) {
                    ++mismatches;
                }
            }
        }
        ++g_checks;
        CHECK(mismatches == 0);
        if (mismatches != 0) {
            fprintf(stderr, "FAIL flatten exhaustive: %d mismatches\n",
                    mismatches);
        }
    }
    qwimage_pixels_release(&out);

    src = make_image(asymmetric_src, 2, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(qwimage_pixel_adapter_flatten_white(&src, &out), QW_STATUS_OK);
    expect_bytes("flatten white asymmetric", &out, asymmetric_rgb, 6);
    qwimage_pixels_release(&out);

    src = make_image(gray_src, 2, 1, QWIMAGE_PIXEL_GRAY8);
    CHECK_STATUS(qwimage_pixel_adapter_flatten_white(&src, &out), QW_STATUS_OK);
    expect_bytes("flatten white GRAY8", &out, gray_rgb, 6);
    qwimage_pixels_release(&out);
    src = make_image(rgb_src, 2, 1, QWIMAGE_PIXEL_RGB24);
    CHECK_STATUS(qwimage_pixel_adapter_flatten_white(&src, &out), QW_STATUS_OK);
    expect_bytes("flatten white RGB24", &out, rgb_src, 6);
    qwimage_pixels_release(&out);
    CHECK_STATUS(qwimage_pixel_adapter_flatten_white(NULL, &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    expect_zeroed("flatten bad source", &out);
}

/* --- 3. hand-computed affine sampling vectors ------------------------- */

static const uint8_t SQ_RGBA[16] = {
    255, 0,   0,   255, 0,   255, 0,   255,
    0,   0,   255, 255, 255, 255, 255, 255,
};
static const uint8_t UP2_NEAREST[64] = {
    255, 0, 0, 255, 255, 0, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 255, 0, 0,
    255, 255, 0, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 0, 0,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 255, 255, 0, 0,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
};
static const uint8_t UP2_BILINEAR[64] = {
    255, 0, 0, 255, 191, 64, 0, 255, 64, 191, 0, 255, 0, 255, 0, 255, 191, 0,
    64, 255, 159, 64, 64, 255, 96, 191, 64, 255, 64, 255, 64, 255, 64, 0, 191,
    255, 96, 64, 191, 255, 159, 191, 191, 255, 191, 255, 191, 255, 0, 0, 255,
    255, 64, 64, 255, 255, 191, 191, 255, 255, 255, 255, 255, 255,
};
static const uint8_t UP2_AREA[64] = {
    255, 0, 0, 255, 255, 0, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 255, 0, 0,
    255, 255, 0, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 0, 0,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 255, 255, 0, 0,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
};

static const QwImagePixelAffine M_IDENTITY = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0};
static const QwImagePixelAffine M_UP2 = {0.5, 0.0, 0.0, 0.0, 0.5, 0.0};
static const QwImagePixelAffine M_ROT90 = {0.0, 1.0, 0.0, -1.0, 0.0, 2.0};
static const QwImagePixelAffine M_SHEAR = {1.0, 0.5, 0.0, 0.0, 1.0, 0.0};
static const QwImagePixelAffine M_DOWN2 = {2.0, 0.0, 0.0, 0.0, 2.0, 0.0};
static const QwImagePixelAffine M_X2 = {2.0, 0.0, 0.0, 0.0, 1.0, 0.0};
static const QwImagePixelAffine M_X15 = {1.5, 0.0, 0.0, 0.0, 1.0, 0.0};
static const QwImagePixelAffine M_X05 = {0.5, 0.0, 0.0, 0.0, 1.0, 0.0};
static const QwImagePixelAffine M_TRANSLATE_X1 = {1.0, 0.0, 1.0, 0.0, 1.0, 0.0};

static void test_sampling_hand_vectors(void) {
    QwImagePixels src;
    QwImagePixels dst;
    const uint8_t rot90_out[16] = {
        0, 0, 255, 255, 255, 0, 0, 255, 255, 255, 255, 255, 0, 255, 0, 255,
    };
    const uint8_t shear_bilinear_t[16] = {
        191, 64, 0, 255, 0, 255, 0, 255, 191, 191, 255, 255, 0, 0, 0, 0,
    };
    const uint8_t shear_bilinear_c[16] = {
        191, 64, 0, 255, 0, 255, 0, 255, 191, 191, 255, 255, 255, 255, 255, 255,
    };
    const uint8_t shear_nearest_t[16] = {
        255, 0, 0, 255, 0, 255, 0, 255, 255, 255, 255, 255, 0, 0, 0, 0,
    };
    const uint8_t shear_nearest_c[16] = {
        255, 0, 0, 255, 0, 255, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    };
    const uint8_t alpha_sq[16] = {
        255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 0, 255, 255, 255, 255,
    };
    const uint8_t alpha_down[4] = {255, 128, 128, 128};
    const uint8_t bw_sq[16] = {
        0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 0, 255,
    };
    const uint8_t bw_down[4] = {128, 128, 128, 255};
    const uint8_t rgb4[12] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120};
    const uint8_t rgb4_down[6] = {25, 35, 45, 85, 95, 105};
    const uint8_t gray3[3] = {0, 100, 200};
    const uint8_t gray3_down[2] = {33, 167};
    const uint8_t alpha_row[8] = {200, 0, 0, 255, 200, 0, 0, 0};
    const uint8_t edge_up4[16] = {
        200, 0, 0, 255, 200, 0, 0, 191, 200, 0, 0, 64, 0, 0, 0, 0,
    };
    const uint8_t trans_src[8] = {1, 2, 3, 255, 4, 5, 6, 255};
    const uint8_t trans_out[8] = {4, 5, 6, 255, 0, 0, 0, 0};
    const uint8_t clamp_out[8] = {4, 5, 6, 255, 4, 5, 6, 255};
    const uint8_t rgb2[6] = {10, 20, 30, 40, 50, 60};
    const uint8_t rgb2_rgba[8] = {10, 20, 30, 255, 40, 50, 60, 255};
    const uint8_t edge1[4] = {200, 0, 0, 255};
    const uint8_t edge1_out[8] = {200, 0, 0, 255, 0, 0, 0, 0};
    const uint8_t zero_out[4] = {0, 0, 0, 0};
    QwImagePixelSamplingOptions zero_options;
    int mode;

    src = make_image(SQ_RGBA, 2, 2, QWIMAGE_PIXEL_RGBA32);
    for (mode = 0; mode < 3; ++mode) {
        QwImagePixelSamplingPolicy policy =
            mode == 0 ? QWIMAGE_PIXEL_SAMPLING_EQUIVALENT
                      : (mode == 1 ? QWIMAGE_PIXEL_SAMPLING_BILINEAR
                                   : QWIMAGE_PIXEL_SAMPLING_NEAREST);
        CHECK_STATUS(sample(&src, &M_IDENTITY, 2, 2, QWIMAGE_PIXEL_RGBA32,
                            policy, QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                     QW_STATUS_OK);
        expect_bytes("identity 2x2 all policies", &dst, SQ_RGBA, 16);
        qwimage_pixels_release(&dst);
        CHECK_STATUS(sample(&src, &M_ROT90, 2, 2, QWIMAGE_PIXEL_RGBA32,
                            policy, QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                     QW_STATUS_OK);
        expect_bytes("rot90 all policies", &dst, rot90_out, 16);
        qwimage_pixels_release(&dst);
    }
    CHECK_STATUS(sample(&src, &M_UP2, 4, 4, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_CLAMP, &dst),
                 QW_STATUS_OK);
    expect_bytes("up2 area-equivalent (AREA) clamp", &dst, UP2_AREA, 64);
    qwimage_pixels_release(&dst);
    CHECK_STATUS(sample(&src, &M_UP2, 4, 4, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_BILINEAR,
                        QWIMAGE_PIXEL_EDGE_CLAMP, &dst),
                 QW_STATUS_OK);
    expect_bytes("up2 bilinear clamp", &dst, UP2_BILINEAR, 64);
    qwimage_pixels_release(&dst);
    CHECK_STATUS(sample(&src, &M_UP2, 4, 4, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_NEAREST,
                        QWIMAGE_PIXEL_EDGE_CLAMP, &dst),
                 QW_STATUS_OK);
    expect_bytes("up2 nearest clamp", &dst, UP2_NEAREST, 64);
    qwimage_pixels_release(&dst);

    CHECK_STATUS(sample(&src, &M_SHEAR, 2, 2, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_BILINEAR,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("shear bilinear transparent", &dst, shear_bilinear_t, 16);
    qwimage_pixels_release(&dst);
    CHECK_STATUS(sample(&src, &M_SHEAR, 2, 2, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_BILINEAR,
                        QWIMAGE_PIXEL_EDGE_CLAMP, &dst),
                 QW_STATUS_OK);
    expect_bytes("shear bilinear clamp", &dst, shear_bilinear_c, 16);
    qwimage_pixels_release(&dst);
    CHECK_STATUS(sample(&src, &M_SHEAR, 2, 2, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_NEAREST,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("shear nearest transparent", &dst, shear_nearest_t, 16);
    qwimage_pixels_release(&dst);
    CHECK_STATUS(sample(&src, &M_SHEAR, 2, 2, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_NEAREST,
                        QWIMAGE_PIXEL_EDGE_CLAMP, &dst),
                 QW_STATUS_OK);
    expect_bytes("shear nearest clamp", &dst, shear_nearest_c, 16);
    qwimage_pixels_release(&dst);

    src = make_image(alpha_sq, 2, 2, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(sample(&src, &M_DOWN2, 1, 1, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("2x2 -> 1x1 area alpha weighting", &dst, alpha_down, 4);
    qwimage_pixels_release(&dst);
    src = make_image(bw_sq, 2, 2, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(sample(&src, &M_DOWN2, 1, 1, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("2x2 -> 1x1 area average", &dst, bw_down, 4);
    qwimage_pixels_release(&dst);
    src = make_image(rgb4, 4, 1, QWIMAGE_PIXEL_RGB24);
    CHECK_STATUS(sample(&src, &M_X2, 2, 1, QWIMAGE_PIXEL_RGB24,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("4x1 RGB -> 2x1 area", &dst, rgb4_down, 6);
    qwimage_pixels_release(&dst);
    src = make_image(gray3, 3, 1, QWIMAGE_PIXEL_GRAY8);
    CHECK_STATUS(sample(&src, &M_X15, 2, 1, QWIMAGE_PIXEL_GRAY8,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("3x1 GRAY -> 2x1 area", &dst, gray3_down, 2);
    qwimage_pixels_release(&dst);

    src = make_image(alpha_row, 2, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(sample(&src, &M_X05, 4, 1, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_BILINEAR,
                        QWIMAGE_PIXEL_EDGE_CLAMP, &dst),
                 QW_STATUS_OK);
    expect_bytes("bilinear upscale semi-transparent edge",
                 &dst, edge_up4, 16);
    qwimage_pixels_release(&dst);

    src = make_image(trans_src, 2, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(sample(&src, &M_TRANSLATE_X1, 2, 1, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_NEAREST,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("translate nearest transparent", &dst, trans_out, 8);
    qwimage_pixels_release(&dst);
    CHECK_STATUS(sample(&src, &M_TRANSLATE_X1, 2, 1, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_NEAREST,
                        QWIMAGE_PIXEL_EDGE_CLAMP, &dst),
                 QW_STATUS_OK);
    expect_bytes("translate nearest clamp", &dst, clamp_out, 8);
    qwimage_pixels_release(&dst);

    src = make_image(rgb2, 2, 1, QWIMAGE_PIXEL_RGB24);
    CHECK_STATUS(sample(&src, &M_IDENTITY, 2, 1, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_OK);
    expect_bytes("RGB24 -> RGBA32 sampling (opaque)", &dst, rgb2_rgba, 8);
    qwimage_pixels_release(&dst);

    /* Zeroed options: default policy area-equivalent, transparent edge. */
    src = make_image(edge1, 1, 1, QWIMAGE_PIXEL_RGBA32);
    memset(&zero_options, 0, sizeof(zero_options));
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 2, 1,
                                              QWIMAGE_PIXEL_RGBA32,
                                              &zero_options, &dst),
                 QW_STATUS_OK);
    expect_bytes("zero options default transparent edge", &dst, edge1_out, 8);
    qwimage_pixels_release(&dst);

    /* Alpha source to non-alpha destination is always unsupported. */
    src = make_image(edge1, 1, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(sample(&src, &M_IDENTITY, 1, 1, QWIMAGE_PIXEL_RGB24,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                 QW_STATUS_ERR_UNSUPPORTED);
    expect_zeroed("alpha source -> RGB24", &dst);

    /* Degenerate zero footprint -> zero output. */
    src = make_image(SQ_RGBA, 2, 2, QWIMAGE_PIXEL_RGBA32);
    {
        const QwImagePixelAffine zero_matrix = {0, 0, 0, 0, 0, 0};
        CHECK_STATUS(sample(&src, &zero_matrix, 1, 1, QWIMAGE_PIXEL_RGBA32,
                            QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &dst),
                     QW_STATUS_OK);
        expect_bytes("zero footprint -> zero", &dst, zero_out, 4);
        qwimage_pixels_release(&dst);
    }
}

/* --- 4. no black/white fringes under rotation and shear/tilt ---------- */

static void fringe_source(uint8_t *buf, uint8_t tr, uint8_t tg, uint8_t tb) {
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < 8u; ++y) {
        for (x = 0u; x < 8u; ++x) {
            uint8_t *p = buf + ((size_t)y * 8u + x) * 4u;
            int center = x >= 2u && x <= 5u && y >= 2u && y <= 5u;
            p[0] = center ? 200u : tr;
            p[1] = center ? 30u : tg;
            p[2] = center ? 30u : tb;
            p[3] = center ? 255u : 0u;
        }
    }
}

static void check_fringe_invariants(const char *label,
                                    const QwImagePixels *image,
                                    int assert_corners) {
    const uint8_t *p = image->pixels;
    size_t n = (size_t)image->width * image->height;
    size_t i;
    int opaque = 0;
    int partial = 0;
    int transparent = 0;
    for (i = 0u; i < n; ++i) {
        const uint8_t *q = p + i * 4u;
        if (q[3] == 0u) {
            ++transparent;
            continue;
        }
        if (q[3] == 255u) {
            ++opaque;
        } else {
            ++partial;
        }
        ++g_checks;
        if (q[0] < 199u || q[0] > 201u || q[1] < 29u || q[1] > 31u ||
            q[2] < 29u || q[2] > 31u) {
            fprintf(stderr, "FAIL %s: fringe colour (%u,%u,%u) at %zu\n",
                    label, q[0], q[1], q[2], i);
            ++g_failures;
            return;
        }
    }
    CHECK(opaque > 0);
    CHECK(partial > 0);
    CHECK(transparent > 0);
    if (assert_corners) {
        CHECK(p[3] == 0u);
        CHECK(p[(image->width - 1u) * 4u + 3u] == 0u);
        CHECK(p[((size_t)(image->height - 1u) * image->width) * 4u + 3u] == 0u);
        CHECK(p[((size_t)image->height * image->width - 1u) * 4u + 3u] == 0u);
    }
}

static void test_no_black_white_fringes(void) {
    uint8_t black_src[256];
    uint8_t white_src[256];
    const double c30 = 0.86602540378443864676;
    const double s30 = 0.5;
    QwImagePixelAffine rotate = {
        c30, -s30, 4.0 - (c30 * 6.0 - s30 * 6.0),
        s30, c30, 4.0 - (s30 * 6.0 + c30 * 6.0),
    };
    QwImagePixelAffine shear = {
        1.0, 0.35, 4.0 - (6.0 + 0.35 * 6.0),
        0.0, 1.0, 4.0 - 6.0,
    };
    QwImagePixels a;
    QwImagePixels b;
    QwImagePixels out_a;
    QwImagePixels out_b;
    int policy;

    fringe_source(black_src, 0u, 0u, 0u);
    fringe_source(white_src, 255u, 255u, 255u);
    a = make_image(black_src, 8, 8, QWIMAGE_PIXEL_RGBA32);
    b = make_image(white_src, 8, 8, QWIMAGE_PIXEL_RGBA32);
    for (policy = 0; policy < 2; ++policy) {
        QwImagePixelSamplingPolicy p =
            policy == 0 ? QWIMAGE_PIXEL_SAMPLING_EQUIVALENT
                        : QWIMAGE_PIXEL_SAMPLING_BILINEAR;
        CHECK_STATUS(sample(&a, &rotate, 12, 12, QWIMAGE_PIXEL_RGBA32, p,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &out_a),
                     QW_STATUS_OK);
        CHECK_STATUS(sample(&b, &rotate, 12, 12, QWIMAGE_PIXEL_RGBA32, p,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &out_b),
                     QW_STATUS_OK);
        CHECK(out_a.size == out_b.size && out_a.size == 12u * 12u * 4u);
        CHECK(memcmp(out_a.pixels, out_b.pixels, out_a.size) == 0);
        check_fringe_invariants(policy == 0 ? "rotate area" : "rotate bilinear",
                                &out_a, 1);
        qwimage_pixels_release(&out_a);
        qwimage_pixels_release(&out_b);

        CHECK_STATUS(sample(&a, &shear, 12, 12, QWIMAGE_PIXEL_RGBA32, p,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &out_a),
                     QW_STATUS_OK);
        CHECK_STATUS(sample(&b, &shear, 12, 12, QWIMAGE_PIXEL_RGBA32, p,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &out_b),
                     QW_STATUS_OK);
        CHECK(memcmp(out_a.pixels, out_b.pixels, out_a.size) == 0);
        check_fringe_invariants(policy == 0 ? "shear area" : "shear bilinear",
                                &out_a, 0);
        qwimage_pixels_release(&out_a);
        qwimage_pixels_release(&out_b);
    }
}

/* --- 5. banding/full-page consistency, large stride and 32x24 page ---- */

static void fill_gradient_rgb(uint8_t *buf, uint32_t width, uint32_t height,
                              size_t stride) {
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < height; ++y) {
        uint8_t *row = buf + (size_t)y * stride;
        for (x = 0u; x < width; ++x) {
            uint8_t *p = row + (size_t)x * 3u;
            p[0] = (uint8_t)(x * 7u + y * 3u);
            p[1] = (uint8_t)(200u - x * 4u + y * 5u);
            p[2] = (uint8_t)(x * 5u + y * 9u + 17u);
        }
    }
}

static void compare_bands(const QwImagePixels *src, const QwImagePixelAffine *m,
                          uint32_t width, uint32_t height,
                          QwImagePixelSamplingPolicy policy, const char *label) {
    QwImagePixels full;
    QwImagePixels band;
    uint32_t y0;
    uint32_t y1;
    uint32_t x0;
    uint32_t x1;
    size_t row_bytes = (size_t)width * 4u;
    if (sample(src, m, width, height, QWIMAGE_PIXEL_RGBA32, policy,
               QWIMAGE_PIXEL_EDGE_TRANSPARENT, &full) != QW_STATUS_OK) {
        CHECK(0);
        return;
    }
    for (y0 = 0u; y0 < height; y0 = y1) {
        QwImagePixelAffine bm = *m;
        uint32_t rows;
        y1 = y0 + 2u < height ? y0 + 2u : height;
        rows = y1 - y0;
        bm.m02 += m->m01 * (double)y0;
        bm.m12 += m->m11 * (double)y0;
        CHECK_STATUS(sample(src, &bm, width, rows, QWIMAGE_PIXEL_RGBA32, policy,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &band),
                     QW_STATUS_OK);
        CHECK(band.size == (size_t)rows * row_bytes);
        CHECK(memcmp(band.pixels, full.pixels + (size_t)y0 * row_bytes,
                     band.size) == 0);
        qwimage_pixels_release(&band);
    }
    for (x0 = 0u; x0 < width; x0 = x1) {
        QwImagePixelAffine bm = *m;
        uint32_t cols;
        uint32_t y;
        int ok = 1;
        x1 = x0 + 3u < width ? x0 + 3u : width;
        cols = x1 - x0;
        bm.m02 += m->m00 * (double)x0;
        bm.m12 += m->m10 * (double)x0;
        CHECK_STATUS(sample(src, &bm, cols, height, QWIMAGE_PIXEL_RGBA32,
                            policy, QWIMAGE_PIXEL_EDGE_TRANSPARENT, &band),
                     QW_STATUS_OK);
        for (y = 0u; y < height && ok; ++y) {
            if (memcmp(band.pixels + (size_t)y * cols * 4u,
                       full.pixels + (size_t)y * row_bytes + (size_t)x0 * 4u,
                       (size_t)cols * 4u) != 0) {
                ok = 0;
            }
        }
        ++g_checks;
        if (!ok) {
            fprintf(stderr, "FAIL %s: vertical band seam\n", label);
            ++g_failures;
        }
        qwimage_pixels_release(&band);
    }
    qwimage_pixels_release(&full);
}

static void test_banding_and_page(void) {
    uint8_t src_small[128];
    uint8_t src_packed[60];
    uint8_t src_large[32u * 24u * 3u + 24u * 7u];
    QwImagePixels src;
    QwImagePixels small_out;
    QwImagePixels packed_out;
    QwImagePixels large_out;
    /* Dyadic coefficients keep shifted-band matrices bit-identical to the
     * full-image matrix (no floating-order seam); the non-dyadic rotation /
     * shear cases are covered by the hand vectors and fringe tests above. */
    QwImagePixelAffine m_small = {0.75, 0.25, -0.25, -0.25, 0.75, 0.25};
    QwImagePixelAffine m_page = {0.75, 0.125, 5.875, -0.125, 0.75, 6.75};
    int policy;

    fill_gradient_rgb(src_small, 5, 4, 19);
    src = make_image(src_small, 5, 4, QWIMAGE_PIXEL_RGB24);
    src.stride = 19;
    src.size = 76;
    for (policy = 0; policy < 2; ++policy) {
        compare_bands(&src, &m_small, 7, 5,
                      policy == 0 ? QWIMAGE_PIXEL_SAMPLING_EQUIVALENT
                                  : QWIMAGE_PIXEL_SAMPLING_BILINEAR,
                      policy == 0 ? "small bands area" : "small bands bilinear");
    }
    /* Large input stride must produce the same bytes as a packed source. */
    fill_gradient_rgb(src_packed, 5, 4, 15);
    fill_gradient_rgb(src_small, 5, 4, 19);
    src.stride = 19;
    src.size = 76;
    {
        QwImagePixels packed = make_image(src_packed, 5, 4, QWIMAGE_PIXEL_RGB24);
        CHECK_STATUS(sample(&src, &m_small, 9, 7, QWIMAGE_PIXEL_RGBA32,
                            QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &small_out),
                     QW_STATUS_OK);
        CHECK_STATUS(sample(&packed, &m_small, 9, 7, QWIMAGE_PIXEL_RGBA32,
                            QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                            QWIMAGE_PIXEL_EDGE_TRANSPARENT, &packed_out),
                     QW_STATUS_OK);
        CHECK(small_out.size == packed_out.size);
        CHECK(memcmp(small_out.pixels, packed_out.pixels, small_out.size) == 0);
        qwimage_pixels_release(&small_out);
        qwimage_pixels_release(&packed_out);
    }

    /* Full page (32x24 source, stride 103) vs 2-row/3-column bands. */
    fill_gradient_rgb(src_large, 32, 24, 103);
    src = make_image(src_large, 32, 24, QWIMAGE_PIXEL_RGB24);
    src.stride = 103;
    src.size = 24u * 103u;
    compare_bands(&src, &m_page, 24, 18, QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                  "page bands area");
    CHECK_STATUS(sample(&src, &m_page, 24, 18, QWIMAGE_PIXEL_RGBA32,
                        QWIMAGE_PIXEL_SAMPLING_EQUIVALENT,
                        QWIMAGE_PIXEL_EDGE_TRANSPARENT, &large_out),
                 QW_STATUS_OK);
    CHECK(large_out.width == 24u && large_out.height == 18u &&
          large_out.size == 24u * 18u * 4u);
    qwimage_pixels_release(&large_out);
}

/* --- 6. composite (source-over, offsets, opacity, GRAY) --------------- */

static int cancel_always(void *context) {
    int *calls = (int *)context;
    ++*calls;
    return 1;
}

static void test_composite(void) {
    uint8_t dst_buf[6];
    const uint8_t dst_rgb[6] = {0, 0, 255, 10, 20, 30};
    const uint8_t src_red[4] = {255, 0, 0, 128};
    const uint8_t over_blue[6] = {128, 0, 127, 10, 20, 30};
    const uint8_t dst_rgba[8] = {0, 0, 255, 255, 0, 0, 255, 128};
    const uint8_t src_green[4] = {0, 255, 0, 128};
    const uint8_t straight_over[8] = {128, 0, 127, 255, 0, 170, 85, 192};
    const uint8_t white_half[4] = {255, 255, 255, 128};
    const uint8_t gray_expected[1] = {178};
    const uint8_t opaque_red[3] = {255, 0, 0};
    const uint8_t gray_opaque_expected[1] = {77};
    QwImagePixels dst;
    QwImagePixels src;
    QwImagePixelCompositeOptions options;
    int calls = 0;

    memcpy(dst_buf, dst_rgb, 6);
    dst = make_image(dst_buf, 2, 1, QWIMAGE_PIXEL_RGB24);
    src = make_image(src_red, 1, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0, NULL),
                 QW_STATUS_OK);
    expect_bytes("RGBA over RGB24 white-flatten hand vector", &dst, over_blue, 6);

    dst = make_image(dst_rgba, 2, 1, QWIMAGE_PIXEL_RGBA32);
    src = make_image(src_red, 1, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0, NULL),
                 QW_STATUS_OK);
    src = make_image(src_green, 1, 1, QWIMAGE_PIXEL_RGBA32);
    CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 1, 0, NULL),
                 QW_STATUS_OK);
    expect_bytes("straight source-over hand vectors", &dst, straight_over, 8);

    /* Transparent source (non-zero RGB) leaves destination bit-exact. */
    {
        uint8_t dst_copy[6];
        uint8_t transparent[4] = {255, 255, 255, 0};
        memcpy(dst_copy, dst_rgb, 6);
        dst = make_image(dst_copy, 2, 1, QWIMAGE_PIXEL_RGB24);
        src = make_image(transparent, 1, 1, QWIMAGE_PIXEL_RGBA32);
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0, NULL),
                     QW_STATUS_OK);
        CHECK(memcmp(dst_copy, dst_rgb, 6) == 0);
    }

    /* Opacity 128 scales an opaque red source to half over blue. */
    {
        uint8_t dst_copy[6];
        memcpy(dst_copy, dst_rgb, 6);
        dst = make_image(dst_copy, 2, 1, QWIMAGE_PIXEL_RGB24);
        src = make_image(opaque_red, 1, 1, QWIMAGE_PIXEL_RGB24);
        qwimage_pixel_composite_options_init(&options);
        options.opacity = 128;
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0,
                                                     &options),
                     QW_STATUS_OK);
        CHECK(dst_copy[0] == 128 && dst_copy[1] == 0 && dst_copy[2] == 127);
        CHECK(dst_copy[3] == 10 && dst_copy[4] == 20 && dst_copy[5] == 30);
    }

    /* Offsets clip: (-1,0) no-op, (1,0) hits only pixel 1, (2,0) no-op. */
    {
        uint8_t dst_copy[6];
        uint8_t opaque_green[3] = {0, 255, 0};
        memcpy(dst_copy, dst_rgb, 6);
        dst = make_image(dst_copy, 2, 1, QWIMAGE_PIXEL_RGB24);
        src = make_image(opaque_green, 1, 1, QWIMAGE_PIXEL_RGB24);
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, -1, 0, NULL),
                     QW_STATUS_OK);
        CHECK(memcmp(dst_copy, dst_rgb, 6) == 0);
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 2, 0, NULL),
                     QW_STATUS_OK);
        CHECK(memcmp(dst_copy, dst_rgb, 6) == 0);
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 1, 0, NULL),
                     QW_STATUS_OK);
        CHECK(dst_copy[0] == 0 && dst_copy[1] == 0 && dst_copy[2] == 255);
        CHECK(dst_copy[3] == 0 && dst_copy[4] == 255 && dst_copy[5] == 0);
    }

    /* GRAY8 destination and luma reduction. */
    {
        uint8_t g[1];
        g[0] = 100;
        dst = make_image(g, 1, 1, QWIMAGE_PIXEL_GRAY8);
        src = make_image(white_half, 1, 1, QWIMAGE_PIXEL_RGBA32);
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0, NULL),
                     QW_STATUS_OK);
        expect_bytes("RGBA white half over GRAY 100", &dst, gray_expected, 1);
        g[0] = 100;
        dst = make_image(g, 1, 1, QWIMAGE_PIXEL_GRAY8);
        src = make_image(opaque_red, 1, 1, QWIMAGE_PIXEL_RGB24);
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0, NULL),
                     QW_STATUS_OK);
        expect_bytes("RGB red over GRAY 100", &dst, gray_opaque_expected, 1);
    }

    /* Cancellation, overlap and invalid options. */
    {
        uint8_t dst_copy[6];
        memcpy(dst_copy, dst_rgb, 6);
        dst = make_image(dst_copy, 2, 1, QWIMAGE_PIXEL_RGB24);
        src = make_image(src_red, 1, 1, QWIMAGE_PIXEL_RGBA32);
        qwimage_pixel_composite_options_init(&options);
        options.cancel = cancel_always;
        options.cancel_context = &calls;
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0,
                                                     &options),
                     QW_STATUS_ERR_CANCELLED);
        CHECK(calls > 0);
        CHECK(memcmp(dst_copy, dst_rgb, 6) == 0);
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &dst, 0, 0, NULL),
                     QW_STATUS_ERR_INVALID_ARGUMENT);
        qwimage_pixel_composite_options_init(&options);
        options.struct_size = 1;
        CHECK_STATUS(qwimage_pixel_adapter_composite(&dst, &src, 0, 0,
                                                     &options),
                     QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK_STATUS(qwimage_pixel_adapter_composite(NULL, &src, 0, 0, NULL),
                     QW_STATUS_ERR_INVALID_ARGUMENT);
    }
}

/* --- 7. budgets, cancellation, invalid options and matrices ----------- */

static void test_budget_cancel_errors(void) {
    uint8_t src_buf[8 * 8 * 4];
    QwImagePixels src;
    QwImagePixels out;
    QwImagePixelSamplingOptions options;
    QwImagePixelAffine bad;
    int calls = 0;
    uint32_t i;
    for (i = 0u; i < 8u * 8u; ++i) {
        src_buf[i * 4u] = (uint8_t)(i & 255u);
        src_buf[i * 4u + 1u] = 10u;
        src_buf[i * 4u + 2u] = 20u;
        src_buf[i * 4u + 3u] = 255u;
    }
    src = make_image(src_buf, 8, 8, QWIMAGE_PIXEL_RGBA32);
    memset(&out, 0, sizeof(out));
    qwimage_pixel_sampling_options_init(&options);
    options.max_pixels = 10;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 8, 8,
                                              QWIMAGE_PIXEL_RGBA32, &options,
                                              &out),
                 QW_STATUS_ERR_RESOURCE_LIMIT);
    expect_zeroed("max_pixels budget", &out);
    qwimage_pixel_sampling_options_init(&options);
    options.max_bytes = 16;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 8, 8,
                                              QWIMAGE_PIXEL_RGBA32, &options,
                                              &out),
                 QW_STATUS_ERR_RESOURCE_LIMIT);
    expect_zeroed("max_bytes budget", &out);
    qwimage_pixel_sampling_options_init(&options);
    options.cancel = cancel_always;
    options.cancel_context = &calls;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 8, 8,
                                              QWIMAGE_PIXEL_RGBA32, &options,
                                              &out),
                 QW_STATUS_ERR_CANCELLED);
    CHECK(calls > 0);
    expect_zeroed("cancelled sample output", &out);

    qwimage_pixel_sampling_options_init(&options);
    options.struct_size = 1;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 8, 8,
                                              QWIMAGE_PIXEL_RGBA32, &options,
                                              &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    expect_zeroed("bad struct_size", &out);
    qwimage_pixel_sampling_options_init(&options);
    options.policy = (QwImagePixelSamplingPolicy)99;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 8, 8,
                                              QWIMAGE_PIXEL_RGBA32, &options,
                                              &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    qwimage_pixel_sampling_options_init(&options);
    options.edge = (QwImagePixelSamplingEdge)99;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 8, 8,
                                              QWIMAGE_PIXEL_RGBA32, &options,
                                              &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);

    bad = M_IDENTITY;
    bad.m02 = NAN;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &bad, 2, 2,
                                              QWIMAGE_PIXEL_RGBA32, NULL, &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    expect_zeroed("NaN matrix", &out);
    bad = M_IDENTITY;
    bad.m00 = INFINITY;
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &bad, 2, 2,
                                              QWIMAGE_PIXEL_RGBA32, NULL, &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, NULL, 2, 2,
                                              QWIMAGE_PIXEL_RGBA32, NULL, &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    CHECK_STATUS(qwimage_pixel_adapter_sample(&src, &M_IDENTITY, 0, 2,
                                              QWIMAGE_PIXEL_RGBA32, NULL, &out),
                 QW_STATUS_ERR_INVALID_ARGUMENT);
    expect_zeroed("zero destination width", &out);
}

int main(void) {
    test_storage_and_convert();
    test_convert_alpha_policy();
    test_flatten_white();
    test_sampling_hand_vectors();
    test_no_black_white_fringes();
    test_banding_and_page();
    test_composite();
    test_budget_cancel_errors();
    if (g_failures != 0) {
        fprintf(stderr, "pixel adapter: %d failures (%d checks)\n", g_failures,
                g_checks);
        return 1;
    }
    printf("pixel adapter checks passed (%d checks)\n", g_checks);
    return 0;
}
