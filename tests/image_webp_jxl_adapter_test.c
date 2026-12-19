/*
 * WebP / JPEG XL standalone-package adapter tests.
 *
 * These tests cover the WebP/JPEG XL migration end to end through Image's public pixel
 * API and provider surface:
 *
 *   WebP (quirewise-webp @ 295c5ea0):
 *     - still RGB24 / RGBA32 decode with transparency preserved (alpha is
 *       never composited onto white by Image; the legacy RGB24-over-white
 *       result is exactly reproducible from the RGBA output);
 *     - static lossless encoding from GRAY8/RGB24/RGBA32 (alpha preserved);
 *     - animated input is rejected by the still verb (frame access lives in
 *       the sequence hooks tested by webp_animation_test);
 *     - malformed/truncated/corrupt input and provider transcode paths.
 *
 *   JPEG XL (quirewise-jxl @ 712f196b):
 *     - lossless Modular decode: bare codestream, jxlc and jxlp containers,
 *       prefix-coded grayscale; expected pixels are the independent libjxl
 *       references committed next to the fixtures;
 *     - unsupported subsets (VarDCT/lossy, alpha, palette) are detected as
 *       JPEG XL but rejected with UNSUPPORTED, never silently mis-decoded;
 *     - the package's real lossless Modular encoder output decodes through
 *       Image; Image exposes no JXL write target (20-target table unchanged).
 */

#include "adapters.h"
#include "image_internal.h"
#include "image_registry.h"
#include "image_sequence.h"

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"
#include "quirewise/jxl/jxl.h"
#include "quirewise/webp/webp.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_IMAGE_ADAPTER_DATA_DIR
#define QUIREWISE_IMAGE_ADAPTER_DATA_DIR "tests/data/formats"
#endif
#ifndef QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR
#define QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "tests/data/webp"
#endif

static int failures = 0;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);               \
            fprintf(stderr, __VA_ARGS__);                                      \
            fprintf(stderr, "\n");                                             \
            failures += 1;                                                     \
        }                                                                      \
    } while (0)

static uint8_t *read_file(const char *dir, const char *name,
                          size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *bytes;
    int written = snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (written < 0 || (size_t)written >= sizeof(path)) return NULL;
    file = fopen(path, "rb");
    if (file == NULL) {
        fprintf(stderr, "adapter_test: cannot open %s\n", path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    bytes = (uint8_t *)malloc((size_t)length);
    if (bytes == NULL || fread(bytes, 1u, (size_t)length, file) !=
                               (size_t)length) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return bytes;
}

static uint64_t checksum(const uint8_t *bytes, size_t size)
{
    uint64_t value = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < size; ++i) {
        value ^= bytes[i];
        value *= UINT64_C(1099511628211);
    }
    return value;
}

static uint8_t *composite_over_white(const uint8_t *rgba, size_t pixels)
{
    uint8_t *rgb = (uint8_t *)malloc(pixels * 3u);
    size_t i;
    if (rgb == NULL) return NULL;
    for (i = 0u; i < pixels; ++i) {
        uint32_t alpha = rgba[i * 4u + 3u];
        size_t channel;
        for (channel = 0u; channel < 3u; ++channel) {
            uint32_t color = rgba[i * 4u + channel];
            rgb[i * 3u + channel] =
                (uint8_t)((color * alpha + 255u * (255u - alpha) + 127u) /
                          255u);
        }
    }
    return rgb;
}

static int decode_file(const char *dir, const char *name, QwImagePixels *image,
                       size_t *out_size)
{
    size_t size = 0u;
    uint8_t *bytes = read_file(dir, name, &size);
    QwStatus status;
    if (bytes == NULL) return -1000;
    memset(image, 0, sizeof(*image));
    status = qwimage_pixels_decode(bytes, size, image);
    free(bytes);
    if (out_size != NULL) *out_size = size;
    return (int)status;
}

/* ------------------------------------------------------------------ WebP -- */

static void test_webp_static_decode(void)
{
    QwImagePixels image;
    QwWebPInfo info;
    uint8_t *bytes = NULL;
    size_t size = 0u;
    int status;

    /* Opaque still: RGB24 with the historical golden. */
    status = decode_file(QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR, "rgb_u1.webp",
                         &image, &size);
    CHECK(status == QW_STATUS_OK && image.width == 31u && image.height == 32u &&
              image.format == QWIMAGE_PIXEL_RGB24 &&
              image.size == 31u * 32u * 3u &&
              image.pixels != NULL &&
              checksum(image.pixels, image.size) ==
                  UINT64_C(5470596801655083028),
          "rgb_u1 static RGB24 golden (status=%d fmt=%d)", status,
          (int)image.format);
    qwimage_pixels_release(&image);

    /* Transparent VP8L still: RGBA32 straight alpha, never flattened. */
    status = decode_file(QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR,
                         "rgba_lossless.webp", &image, &size);
    CHECK(status == QW_STATUS_OK && image.width == 8u && image.height == 4u &&
              image.format == QWIMAGE_PIXEL_RGBA32 &&
              image.size == 8u * 4u * 4u && image.pixels != NULL &&
              checksum(image.pixels, image.size) ==
                  UINT64_C(9196594025185228323),
          "rgba_lossless RGBA32 golden (status=%d fmt=%d)", status,
          (int)image.format);
    if (status == QW_STATUS_OK && image.pixels != NULL) {
        uint8_t *rgb = composite_over_white(image.pixels, 8u * 4u);
        CHECK(rgb != NULL &&
                  checksum(rgb, 8u * 4u * 3u) ==
                      UINT64_C(3875992943014453876),
              "rgba_lossless legacy RGB24-over-white equivalence");
        free(rgb);
    }
    qwimage_pixels_release(&image);

    /* Transparent VP8 + ALPH still: RGBA32. */
    status = decode_file(QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR, "rgba_alpha.webp",
                         &image, &size);
    CHECK(status == QW_STATUS_OK && image.format == QWIMAGE_PIXEL_RGBA32 &&
              image.size == 8u * 4u * 4u && image.pixels != NULL &&
              checksum(image.pixels, image.size) ==
                  UINT64_C(17537331572798803375),
          "rgba_alpha RGBA32 golden (status=%d fmt=%d)", status,
          (int)image.format);
    if (status == QW_STATUS_OK && image.pixels != NULL) {
        uint8_t *rgb = composite_over_white(image.pixels, 8u * 4u);
        CHECK(rgb != NULL &&
                  checksum(rgb, 8u * 4u * 3u) ==
                      UINT64_C(16152885979878361395),
              "rgba_alpha legacy RGB24-over-white equivalence");
        free(rgb);
    }
    qwimage_pixels_release(&image);

    /* Metadata presence (ICCP/EXIF/XMP) is reported by the package and does
     * not affect decoding; payloads are not interpreted. */
    bytes = read_file(QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR, "still_metadata.webp",
                      &size);
    CHECK(bytes != NULL, "still_metadata fixture readable");
    if (bytes != NULL) {
        memset(&info, 0, sizeof(info));
        CHECK(qwwebp_parse(bytes, size, &info) == QW_WEBP_OK &&
                  info.width == 31u && info.height == 32u &&
                  info.frame_count == 1u && info.has_animation == 0u &&
                  info.has_alpha == 0u && info.has_iccp == 1u &&
                  info.has_exif == 1u && info.has_xmp == 1u,
              "still_metadata package metadata");
        memset(&image, 0, sizeof(image));
        CHECK(qwimage_pixels_decode(bytes, size, &image) == QW_STATUS_OK &&
                  image.width == 31u && image.height == 32u &&
                  image.format == QWIMAGE_PIXEL_RGB24 && image.pixels != NULL,
              "still_metadata decodes as still RGB24");
        qwimage_pixels_release(&image);
        free(bytes);
    }

    /* Animated containers are rejected by the still verb. */
    {
        static const char *const animated[] = {
            "rgb_frames_u1.webp", "vp8_context_animation.webp"
        };
        size_t i;
        for (i = 0u; i < sizeof(animated) / sizeof(animated[0]); ++i) {
            QwPageImage page;
            uint8_t *data = read_file(QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR,
                                      animated[i], &size);
            CHECK(data != NULL, "%s readable", animated[i]);
            if (data == NULL) continue;
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode(data, size, &image);
            CHECK(status == QW_STATUS_ERR_UNSUPPORTED && image.pixels == NULL,
                  "%s still decode UNSUPPORTED (status=%d)", animated[i],
                  status);
            qwimage_pixels_release(&image);
            memset(&page, 0, sizeof(page));
            CHECK(qwimage_webp_decode_page(data, size, &page) ==
                          QW_STATUS_ERR_UNSUPPORTED && page.data == NULL,
                  "%s adapter still decode UNSUPPORTED", animated[i]);
            free(data);
        }
    }

    /* Invalid streams report the adapter status contract. */
    {
        static const uint8_t junk[16] = {
            'R', 'I', 'F', 'F', 8u, 0u, 0u, 0u,
            'W', 'E', 'B', 'P', 0u, 0u, 0u, 0u
        };
        QwImagePixels out;
        memset(&out, 0, sizeof(out));
        CHECK(qwimage_pixels_decode(junk, sizeof(junk), &out) ==
                      QW_STATUS_ERR_FORMAT && out.pixels == NULL,
              "empty-chunk WebP reports FORMAT");
        qwimage_pixels_release(&out);
        memset(&out, 0, sizeof(out));
        CHECK(qwimage_pixels_decode(junk, 11u, &out) ==
                      QW_STATUS_ERR_UNSUPPORTED && out.pixels == NULL,
              "short RIFF reports UNSUPPORTED");
        CHECK(qwimage_pixels_decode(NULL, 0u, &out) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "null WebP input rejected");
        /* A container with a valid RIFF/WEBP signature is still probed even
         * when its chunks are malformed (probe contract). */
        CHECK(qwimage_pixels_probe(junk, sizeof(junk)) == 1 &&
                  qwimage_webp_probe(junk, sizeof(junk)) == 1,
              "WebP signature probe");
        CHECK(qwimage_pixels_probe(junk, 11u) == 0,
              "WebP probe rejects short input");
    }

    printf("webp static: RGB24/RGBA32 alpha, metadata presence, UNSUPPORTED animation, malformed status passed\n");
}

static void test_webp_encode(void)
{
    static uint8_t rgba_pixels[3u * 2u * 4u] = {
        10u, 20u, 30u, 0u,   40u, 50u, 60u, 64u,   70u, 80u, 90u, 128u,
        100u, 110u, 120u, 192u, 130u, 140u, 150u, 255u, 160u, 170u, 180u, 13u
    };
    static uint8_t opaque_rgba[2u * 2u * 4u] = {
        1u, 2u, 3u, 255u, 4u, 5u, 6u, 255u, 7u, 8u, 9u, 255u, 10u, 11u, 12u,
        255u
    };
    static uint8_t rgb_pixels[2u * 2u * 3u] = {
        255u, 0u, 0u, 0u, 255u, 0u, 0u, 0u, 255u, 255u, 255u, 255u
    };
    static uint8_t gray_pixels[2u * 2u] = {0u, 85u, 170u, 255u};
    QwImagePixels image;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    QwStatus status;

    /* Transparent RGBA32 -> WebP (VP8L) -> RGBA32 exact round-trip. */
    memset(&image, 0, sizeof(image));
    image.pixels = rgba_pixels;
    image.size = sizeof(rgba_pixels);
    image.stride = 3u * 4u;
    image.width = 3u;
    image.height = 2u;
    image.format = QWIMAGE_PIXEL_RGBA32;
    status = qwimage_pixels_encode(&image, QWIMAGE_ENCODE_WEBP, &encoded,
                                   &encoded_size);
    CHECK(status == QW_STATUS_OK && encoded != NULL && encoded_size > 20u &&
              memcmp(encoded, "RIFF", 4u) == 0 &&
              memcmp(encoded + 8u, "WEBP", 4u) == 0 &&
              memcmp(encoded + 12u, "VP8L", 4u) == 0,
          "RGBA32 WebP encode (status=%d)", (int)status);
    if (status == QW_STATUS_OK && encoded != NULL) {
        QwImagePixels decoded;
        QwWebPInfo info;
        memset(&info, 0, sizeof(info));
        CHECK(qwwebp_parse(encoded, encoded_size, &info) == QW_WEBP_OK &&
                  info.has_alpha == 1u && info.width == 3u &&
                  info.height == 2u,
              "encoded WebP carries alpha flag");
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
                      QW_STATUS_OK &&
                  decoded.width == 3u && decoded.height == 2u &&
                  decoded.format == QWIMAGE_PIXEL_RGBA32 &&
                  decoded.size == sizeof(rgba_pixels) &&
                  memcmp(decoded.pixels, rgba_pixels, sizeof(rgba_pixels)) ==
                      0,
              "RGBA32 WebP round-trip preserves alpha verbatim");
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
        encoded = NULL;
    }

    /* Strided RGBA32 input: row padding is stripped before encoding. */
    {
        uint8_t padded[2u * 7u * 4u];
        size_t row;
        for (row = 0u; row < 2u; ++row) {
            memcpy(padded + row * 7u * 4u, rgba_pixels + row * 3u * 4u,
                   3u * 4u);
            memset(padded + row * 7u * 4u + 3u * 4u, 0xEE, 4u * 4u);
        }
        memset(&image, 0, sizeof(image));
        image.pixels = padded;
        image.size = sizeof(padded);
        image.stride = 7u * 4u;
        image.width = 3u;
        image.height = 2u;
        image.format = QWIMAGE_PIXEL_RGBA32;
        encoded = NULL;
        encoded_size = 0u;
        status = qwimage_pixels_encode(&image, QWIMAGE_ENCODE_WEBP, &encoded,
                                       &encoded_size);
        CHECK(status == QW_STATUS_OK && encoded != NULL, "strided RGBA encode");
        if (status == QW_STATUS_OK && encoded != NULL) {
            QwImagePixels decoded;
            memset(&decoded, 0, sizeof(decoded));
            CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
                          QW_STATUS_OK &&
                      decoded.format == QWIMAGE_PIXEL_RGBA32 &&
                      decoded.size == sizeof(rgba_pixels) &&
                      memcmp(decoded.pixels, rgba_pixels,
                             sizeof(rgba_pixels)) == 0,
                  "strided RGBA WebP round-trip strips row padding");
            qwimage_pixels_release(&decoded);
            qwimage_pixels_buffer_release(encoded);
        }
    }

    /* All-opaque RGBA32: the package encodes no alpha hint, so decode yields
     * RGB24 with identical colour (alpha 255 is semantically opaque). */
    memset(&image, 0, sizeof(image));
    image.pixels = opaque_rgba;
    image.size = sizeof(opaque_rgba);
    image.stride = 2u * 4u;
    image.width = 2u;
    image.height = 2u;
    image.format = QWIMAGE_PIXEL_RGBA32;
    encoded = NULL;
    encoded_size = 0u;
    status = qwimage_pixels_encode(&image, QWIMAGE_ENCODE_WEBP, &encoded,
                                   &encoded_size);
    CHECK(status == QW_STATUS_OK, "opaque RGBA WebP encode");
    if (status == QW_STATUS_OK && encoded != NULL) {
        QwImagePixels decoded;
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
                      QW_STATUS_OK &&
                  decoded.format == QWIMAGE_PIXEL_RGB24 &&
                  decoded.size == 2u * 2u * 3u,
              "all-opaque RGBA WebP normalises to RGB24");
        if (decoded.pixels != NULL && decoded.size == 12u) {
            CHECK(decoded.pixels[0] == 1u && decoded.pixels[1] == 2u &&
                      decoded.pixels[2] == 3u && decoded.pixels[9] == 10u &&
                      decoded.pixels[10] == 11u &&
                      decoded.pixels[11] == 12u,
                  "all-opaque RGBA WebP colours preserved");
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
        encoded = NULL;
    }

    /* RGB24 and GRAY8 round-trips (compatibility with the old encoder). */
    memset(&image, 0, sizeof(image));
    image.pixels = rgb_pixels;
    image.size = sizeof(rgb_pixels);
    image.stride = 2u * 3u;
    image.width = 2u;
    image.height = 2u;
    image.format = QWIMAGE_PIXEL_RGB24;
    encoded = NULL;
    encoded_size = 0u;
    status = qwimage_pixels_encode(&image, QWIMAGE_ENCODE_WEBP, &encoded,
                                   &encoded_size);
    CHECK(status == QW_STATUS_OK && encoded != NULL, "RGB24 WebP encode");
    if (status == QW_STATUS_OK && encoded != NULL) {
        QwImagePixels decoded;
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
                      QW_STATUS_OK &&
                  decoded.format == QWIMAGE_PIXEL_RGB24 &&
                  decoded.size == sizeof(rgb_pixels) &&
                  memcmp(decoded.pixels, rgb_pixels, sizeof(rgb_pixels)) == 0,
              "RGB24 WebP round-trip");
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
        encoded = NULL;
    }

    memset(&image, 0, sizeof(image));
    image.pixels = gray_pixels;
    image.size = sizeof(gray_pixels);
    image.stride = 2u;
    image.width = 2u;
    image.height = 2u;
    image.format = QWIMAGE_PIXEL_GRAY8;
    encoded = NULL;
    encoded_size = 0u;
    status = qwimage_pixels_encode(&image, QWIMAGE_ENCODE_WEBP, &encoded,
                                   &encoded_size);
    CHECK(status == QW_STATUS_OK && encoded != NULL, "GRAY8 WebP encode");
    if (status == QW_STATUS_OK && encoded != NULL) {
        QwImagePixels decoded;
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
                      QW_STATUS_OK &&
                  decoded.format == QWIMAGE_PIXEL_RGB24 &&
                  decoded.size == 2u * 2u * 3u,
              "GRAY8 WebP decodes as RGB24");
        if (decoded.pixels != NULL && decoded.size == 12u) {
            CHECK(decoded.pixels[0] == 0u && decoded.pixels[1] == 0u &&
                      decoded.pixels[2] == 0u && decoded.pixels[3] == 85u &&
                      decoded.pixels[4] == 85u && decoded.pixels[5] == 85u &&
                      decoded.pixels[9] == 255u &&
                      decoded.pixels[10] == 255u &&
                      decoded.pixels[11] == 255u,
                  "GRAY8 WebP replicates gray to R=G=B");
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
    }

    printf("webp encode: RGBA32/RGB24/GRAY8 lossless round-trips and alpha flag passed\n");
}

/* ------------------------------------------------------------------- JXL -- */

static void test_jxl_decode(void)
{
    static const struct {
        const char *file;
        const char *reference;
        uint32_t width;
        uint32_t height;
    } cases[] = {
        {"jxl_lossless_32x24.jxl", "jxl_lossless_32x24.jxl.rgb24", 32u, 24u},
        {"jxl_lossless_32x24_jxlc.jxl", "jxl_lossless_32x24.jxl.rgb24", 32u,
         24u},
        {"jxl_lossless_32x24_jxlp.jxl", "jxl_lossless_32x24.jxl.rgb24", 32u,
         24u},
        {"jxl_gray_16x16_random.jxl", "jxl_gray_16x16_random.jxl.rgb24", 16u,
         16u}
    };
    size_t i;

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        QwImagePixels image;
        uint8_t *data = NULL;
        uint8_t *reference = NULL;
        size_t data_size = 0u;
        size_t reference_size = 0u;
        int status;

        data = read_file(QUIREWISE_IMAGE_ADAPTER_DATA_DIR, cases[i].file,
                         &data_size);
        reference = read_file(QUIREWISE_IMAGE_ADAPTER_DATA_DIR,
                              cases[i].reference, &reference_size);
        CHECK(data != NULL && reference != NULL, "%s fixtures", cases[i].file);
        if (data == NULL || reference == NULL) {
            free(data);
            free(reference);
            continue;
        }
        CHECK(qwimage_pixels_probe(data, data_size) == 1,
              "%s probe", cases[i].file);
        CHECK(qwimage_jxl_probe(data, data_size) == 1, "%s adapter probe",
              cases[i].file);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(data, data_size, &image);
        CHECK(status == QW_STATUS_OK && image.width == cases[i].width &&
                  image.height == cases[i].height &&
                  image.format == QWIMAGE_PIXEL_RGB24 &&
                  image.size == reference_size && image.pixels != NULL &&
                  memcmp(image.pixels, reference, reference_size) == 0,
              "%s matches libjxl reference (status=%d)", cases[i].file,
              status);
        qwimage_pixels_release(&image);
        free(data);
        free(reference);
    }
    printf("jxl decode: bare/jxlc/jxlp/gray fixtures byte-identical to libjxl references passed\n");
}

static void test_jxl_unsupported(void)
{
    static const struct {
        const char *file;
        int expect_flag_xyb;
        int expect_alpha;
    } cases[] = {
        {"jxl_vardct_lossy_32x24.jxl", 1, 0},
        {"jxl_alpha_rgba_16x16.jxl", 0, 1},
        {"jxl_palette_checker_16x16.jxl", 0, 0}
    };
    size_t i;

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        size_t size = 0u;
        uint8_t *data = read_file(QUIREWISE_IMAGE_ADAPTER_DATA_DIR,
                                  cases[i].file, &size);
        QwImagePixels image;
        QwPageImage page;
        QwJxlInfo info;
        int status;

        CHECK(data != NULL, "%s fixture", cases[i].file);
        if (data == NULL) continue;
        /* Detected as JPEG XL (probe=1) but outside the decodable subset. */
        CHECK(qwimage_pixels_probe(data, size) == 1,
              "%s is still detected as jxl", cases[i].file);
        memset(&info, 0, sizeof(info));
        CHECK(qwjxl_inspect(data, size, &info) == QWJXL_OK &&
                  info.decodable == 0 &&
                  info.xyb_encoded == cases[i].expect_flag_xyb &&
                  info.has_alpha == cases[i].expect_alpha,
              "%s inspect flags (decodable=%d xyb=%d alpha=%d)",
              cases[i].file, info.decodable, info.xyb_encoded,
              info.has_alpha);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(data, size, &image);
        CHECK(status == QW_STATUS_ERR_UNSUPPORTED && image.pixels == NULL &&
                  image.size == 0u,
              "%s decode UNSUPPORTED (status=%d)", cases[i].file, status);
        qwimage_pixels_release(&image);
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_jxl_decode_page(data, size, &page) ==
                      QW_STATUS_ERR_UNSUPPORTED && page.data == NULL,
              "%s adapter UNSUPPORTED", cases[i].file);
        qwimage_release_page(&page);
        free(data);
    }

    /* Truncated supported streams fail cleanly (never crash or return a
     * partial image). */
    {
        static const size_t divisors[] = {4u, 3u, 2u, 8u};
        size_t size = 0u;
        uint8_t *data = read_file(QUIREWISE_IMAGE_ADAPTER_DATA_DIR,
                                  "jxl_lossless_32x24.jxl", &size);
        size_t k;
        CHECK(data != NULL, "jxl fixture readable");
        if (data != NULL) {
            for (k = 0u; k < sizeof(divisors) / sizeof(divisors[0]); ++k) {
                size_t cut = size * (divisors[k] - 1u) / divisors[k];
                QwImagePixels image;
                int status;
                if (cut >= size) cut = size - 1u;
                memset(&image, 0, sizeof(image));
                status = qwimage_pixels_decode(data, cut, &image);
                CHECK(status != QW_STATUS_OK && image.pixels == NULL &&
                          image.size == 0u,
                      "truncated jxl %zu bytes status=%d", cut, status);
                qwimage_pixels_release(&image);
            }
            free(data);
        }
    }
    printf("jxl unsupported: VarDCT/alpha/palette detected and rejected, truncation clean passed\n");
}

static void test_jxl_encode_via_package(void)
{
    /* Image exposes no JXL write target (the 20-target table is unchanged),
     * but the package's real lossless encoder output must decode through the
     * Image adapter byte-exactly. */
    uint8_t rgb[32u * 24u * 3u];
    uint8_t gray[17u * 13u];
    size_t i;
    uint8_t *stream;
    size_t bound;
    size_t stream_size = 0u;
    QwJxlImage input;
    QwImagePixels decoded;

    for (i = 0u; i < sizeof(rgb); ++i) rgb[i] = (uint8_t)(i * 7u + 3u);
    for (i = 0u; i < sizeof(gray); ++i) gray[i] = (uint8_t)(i * 13u + 5u);

    CHECK(qwimage_registry_target_is_supported("jxl") == 0 &&
              qwimage_registry_encode_format("jxl") == 0,
          "Image has no JXL write target");
    CHECK(qwimage_registry_target_is_supported("webp") == 1,
          "Image keeps the webp write target");

    /* RGB8 32x24 -> JXL-package encoder -> Image decode -> identical pixels. */
    bound = qwjxl_encode_bound(32u, 24u, 3u, 8u);
    CHECK(bound > 0u, "jxl encode bound");
    stream = (uint8_t *)malloc(bound);
    CHECK(stream != NULL, "jxl encode buffer");
    if (stream != NULL) {
        memset(&input, 0, sizeof(input));
        input.data = rgb;
        input.size = sizeof(rgb);
        input.width = 32u;
        input.height = 24u;
        input.channels = 3u;
        input.bits_per_sample = 8u;
        input.stride = 32u * 3u;
        input.format = QWJXL_PIXEL_RGB8;
        CHECK(qwjxl_encode(&input, stream, bound, &stream_size) == QWJXL_OK &&
                  stream_size > 0u,
              "JXL RGB8 encode");
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(stream, stream_size, &decoded) ==
                      QW_STATUS_OK &&
                  decoded.width == 32u && decoded.height == 24u &&
                  decoded.format == QWIMAGE_PIXEL_RGB24 &&
                  decoded.size == sizeof(rgb) &&
                  memcmp(decoded.pixels, rgb, sizeof(rgb)) == 0,
              "Image decodes JXL RGB8 output byte-exactly");
        qwimage_pixels_release(&decoded);
        free(stream);
    }

    /* GRAY8 17x13 -> JXL-package encoder -> Image decode -> RGB24 with R=G=B. */
    bound = qwjxl_encode_bound(17u, 13u, 1u, 8u);
    stream = (uint8_t *)malloc(bound);
    CHECK(bound > 0u && stream != NULL, "jxl gray encode buffer");
    if (stream != NULL) {
        size_t p;
        memset(&input, 0, sizeof(input));
        input.data = gray;
        input.size = sizeof(gray);
        input.width = 17u;
        input.height = 13u;
        input.channels = 1u;
        input.bits_per_sample = 8u;
        input.stride = 17u;
        input.format = QWJXL_PIXEL_GRAY8;
        stream_size = 0u;
        CHECK(qwjxl_encode(&input, stream, bound, &stream_size) == QWJXL_OK,
              "JXL GRAY8 encode");
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(stream, stream_size, &decoded) ==
                      QW_STATUS_OK &&
                  decoded.format == QWIMAGE_PIXEL_RGB24 &&
                  decoded.size == 17u * 13u * 3u,
              "Image decodes JXL GRAY8 output as RGB24");
        if (decoded.pixels != NULL && decoded.size == 17u * 13u * 3u) {
            for (p = 0u; p < 17u * 13u; ++p) {
                if (decoded.pixels[p * 3u] != gray[p] ||
                    decoded.pixels[p * 3u + 1u] != gray[p] ||
                    decoded.pixels[p * 3u + 2u] != gray[p]) {
                    CHECK(0, "JXL GRAY8 output pixel %zu changed", p);
                    break;
                }
            }
        }
        qwimage_pixels_release(&decoded);
        free(stream);
    }

    printf("jxl encode: the JXL package lossless encoder output decodes through Image; no Image JXL write target passed\n");
}

/* --------------------------------------------------------------- provider -- */

static void test_provider_surface(void)
{
    QwError error;
    QwReadOptions options;
    QwDocument *document = NULL;
    QwBuffer converted;
    QwSink sink;
    const QwFixedView *fixed;
    QwStatus status;
    size_t page_count = 0u;

    memset(&error, 0, sizeof(error));
    CHECK(quirewise_image_register(&error) == QW_STATUS_OK,
          "image provider registers");

    /* Static WebP read through the provider (no hint; magic detection). */
    qw_read_options_init(&options);
    options.source_path = QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "/rgb_u1.webp";
    document = NULL;
    status = qw_read_path(options.source_path, &options, &document, NULL);
    CHECK(status == QW_STATUS_OK && document != NULL,
          "provider reads rgb_u1.webp (status=%d)", (int)status);
    if (document != NULL) {
        fixed = qw_document_fixed(document);
        CHECK(fixed != NULL && fixed->page_count == 1u &&
                  fixed->pages[0].block_count == 1u &&
                  fixed->pages[0].blocks[0].kind == QW_FIXED_IMAGE &&
                  fixed->pages[0].blocks[0].image.media_type != NULL &&
                  strcmp(fixed->pages[0].blocks[0].image.media_type,
                         "image/webp") == 0,
              "WebP provider document shape/media");
        qw_document_free(document);
    }

    /* Alpha WebP -> PNG through provider transcode keeps straight alpha. */
    {
        QwConvertOptions convert_options;
        qw_convert_options_init(&convert_options);
        qw_buffer_init(&converted);
        status = qw_sink_memory(&converted, &sink);
        CHECK(status == QW_STATUS_OK, "memory sink");
        if (status == QW_STATUS_OK) {
            status = qw_convert_path(
                QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "/rgba_lossless.webp",
                "png", &convert_options, &sink, NULL);
            CHECK(status == QW_STATUS_OK && converted.size > 8u,
                  "provider converts alpha WebP to PNG (status=%d)",
                  (int)status);
            if (status == QW_STATUS_OK) {
                QwImagePixels png;
                memset(&png, 0, sizeof(png));
                CHECK(qwimage_pixels_decode(converted.data, converted.size,
                                            &png) == QW_STATUS_OK &&
                          png.format == QWIMAGE_PIXEL_RGBA32 &&
                          png.size == 8u * 4u * 4u &&
                          checksum(png.pixels, png.size) ==
                              UINT64_C(9196594025185228323),
                      "alpha WebP->PNG transcode preserves straight RGBA");
                qwimage_pixels_release(&png);
            }
            qw_sink_close(&sink);
        }
        qw_buffer_free(&converted);
    }

    /* JPEG XL read through the provider (no hint; magic detection). */
    qw_read_options_init(&options);
    options.source_path = QUIREWISE_IMAGE_ADAPTER_DATA_DIR
                          "/jxl_lossless_32x24.jxl";
    document = NULL;
    status = qw_read_path(options.source_path, &options, &document, NULL);
    CHECK(status == QW_STATUS_OK && document != NULL,
          "provider reads jxl_lossless_32x24.jxl (status=%d)", (int)status);
    if (document != NULL) {
        fixed = qw_document_fixed(document);
        CHECK(fixed != NULL && fixed->page_count == 1u &&
                  fixed->pages[0].block_count == 1u &&
                  fixed->pages[0].blocks[0].kind == QW_FIXED_IMAGE &&
                  fixed->pages[0].blocks[0].image.media_type != NULL &&
                  strcmp(fixed->pages[0].blocks[0].image.media_type,
                         "image/jxl") == 0,
              "JXL provider document shape/media");
        qw_document_free(document);
    }

    /* Historical observation (recorded, not asserted as a deliverable of this
     * migration): at this point provider page count stayed 1 for animated WebP
     * and the still read path reported UNSUPPORTED; the multi-frame work later
     * wired sequence frame access and the provider pages. */
    {
        size_t an_size = 0u;
        uint8_t *an = read_file(QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR,
                                "rgb_frames_u1.webp", &an_size);
        QwDocument *an_doc = NULL;
        status = qwimage_pixels_frame_count(an, an_size, &page_count);
        qw_read_options_init(&options);
        options.source_path = QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR
                              "/rgb_frames_u1.webp";
        status = qw_read_path(options.source_path, &options, &an_doc, NULL);
        printf("webp animation provider status (observation): "
               "frame_count=%zu read_path=%d\n",
               page_count, (int)status);
        if (an_doc != NULL) qw_document_free(an_doc);
        free(an);
    }

    qw_registry_clear();
    printf("provider: static WebP/JXL read and alpha-preserving WebP->PNG passed\n");
}

int main(void)
{
    test_webp_static_decode();
    test_webp_encode();
    test_jxl_decode();
    test_jxl_unsupported();
    test_jxl_encode_via_package();
    test_provider_surface();
    if (failures != 0) {
        fprintf(stderr, "image_webp_jxl_adapter_test: %d check(s) failed\n",
                failures);
        return 1;
    }
    puts("image_webp_jxl_adapter_test: ok");
    return 0;
}
