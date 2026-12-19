/*
 * HEIF/AVIF/HEIC integration regression for the standalone quirewise-heif
 * package.
 *
 * The in-tree AV1/HEVC/HEIF implementations were removed; Image now reaches
 * AVIF through quirewise-heif -> quirewise-av1 and HEIC through
 * quirewise-heif -> quirewise-hevc. This test pins the migration contract:
 *
 *   1. the 14 independent AVIF/HEIC fixtures decode to the registered RGB24
 *      reference byte-for-byte, both through Image and through the HEIF
 *      package, and the HEIF YUV8 output matches the independent YUV
 *      references;
 *   2. the two read-codec entries select the right engine (AVIF vs HEIC),
 *      including the explicit HEIF entry points that reject a mismatched
 *      container;
 *   3. the 15 independent orientation/transform fixtures (irot/imir/clap)
 *      decode to their expected RGB24 and expose the transformed dimensions
 *      through the Core provider;
 *   4. unsupported bit depths, codec subsets, item types and malformed
 *      containers are rejected with recognizable statuses instead of being
 *      silently accepted;
 *   5. Image writes AVIF (lossless, byte-exact) and HEIC (8-bit 4:2:0, QP 26)
 *      and reads them back, and containers written by the HEIF package with
 *      rotation/mirror/clean-aperture attributes are decoded correctly;
 *   6. the new avif/heic write targets work through the provider transcode
 *      path.
 *
 * Fixtures under tests/data/heif/ are copied from quirewise-heif
 * 7a23bfb3e8c461de7578114cd779f9df4f799bde (see tests/data/PROVENANCE.md);
 * the 14 codec fixtures and RGB24 references under tests/data/formats/ are
 * byte-identical to the HEIF repository's known/ copies.
 */

#include <quirewise/image/image.h>
#include <quirewise/image/pixels.h>

#include "adapters.h"

#include "quirewise/heif/heif.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_IMAGE_HEIF_DATA_DIR
#define QUIREWISE_IMAGE_HEIF_DATA_DIR "tests/data/heif"
#endif
#ifndef QUIREWISE_IMAGE_HEIF_FORMAT_DIR
#define QUIREWISE_IMAGE_HEIF_FORMAT_DIR "tests/data/formats"
#endif

static int g_checks;
static int g_failures;

static void check(int condition, const char *what)
{
    ++g_checks;
    if (!condition) {
        ++g_failures;
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

static uint8_t *read_file(const char *dir, const char *name, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *data;
    if (out_size != NULL) {
        *out_size = 0u;
    }
    if (snprintf(path, sizeof(path), "%s/%s", dir, name) <= 0) {
        return NULL;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = (uint8_t *)malloc((size_t)length ? (size_t)length : 1u);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    if (length > 0 && fread(data, 1, (size_t)length, file) !=
                          (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    if (out_size != NULL) {
        *out_size = (size_t)length;
    }
    return data;
}

static int read_file_into(const char *dir, const char *name, uint8_t **out,
                          size_t *out_size)
{
    *out = read_file(dir, name, out_size);
    return *out != NULL;
}

static void on_fail(const char *name, const char *what)
{
    ++g_checks;
    ++g_failures;
    fprintf(stderr, "FAIL: %s: %s\n", name, what);
}

static unsigned char clamp_byte(int value)
{
    if (value < 0) return 0;
    if (value > 255) return 255;
    return (unsigned char)value;
}

/* Same deterministic patterns used by the HEIF repository's round-trip tests
 * (kind 0 = smooth gradient). */
static void make_pattern(uint8_t *rgb, uint32_t width, uint32_t height, int kind)
{
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            uint8_t *p = rgb + ((size_t)y * width + x) * 3u;
            if (kind == 0) {
                p[0] = clamp_byte((int)((x * 255u) /
                                        (width > 1u ? width - 1u : 1u)));
                p[1] = clamp_byte((int)((y * 255u) /
                                        (height > 1u ? height - 1u : 1u)));
                p[2] = clamp_byte((int)(((x + y) * 255u) /
                                        (width + height > 2u
                                             ? width + height - 2u
                                             : 1u)));
            } else {
                p[0] = clamp_byte((int)((x * 255u) /
                                        (width > 1u ? width - 1u : 1u)));
                p[1] = clamp_byte((int)(255u -
                                        (x * 255u) /
                                            (width > 1u ? width - 1u : 1u)));
                p[2] = clamp_byte((int)((y * 255u) /
                                        (height > 1u ? height - 1u : 1u)));
            }
        }
    }
}

static int max_abs_diff(const uint8_t *a, const uint8_t *b, size_t count,
                        size_t *out_first)
{
    size_t index;
    int worst = 0;
    for (index = 0u; index < count; ++index) {
        int diff = (int)a[index] - (int)b[index];
        if (diff < 0) {
            diff = -diff;
        }
        if (diff > worst) {
            worst = diff;
            if (out_first != NULL) {
                *out_first = index;
            }
        }
    }
    return worst;
}

static void check_heic_shape_roundtrip(uint32_t width, uint32_t height,
                                       int tolerance, const char *label)
{
    size_t byte_count = (size_t)width * height * 3u;
    uint8_t *pattern = (uint8_t *)malloc(byte_count);
    QwImagePixels image;
    QwImagePixels decoded;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    QwStatus encode_status;
    QwStatus decode_status;
    int worst = 999;
    char message[200];

    if (pattern == NULL) {
        check(0, "HEIC shape fixture allocated");
        return;
    }
    make_pattern(pattern, width, height, 0);
    memset(&image, 0, sizeof(image));
    image.pixels = pattern;
    image.size = byte_count;
    image.stride = (size_t)width * 3u;
    image.width = width;
    image.height = height;
    image.format = QWIMAGE_PIXEL_RGB24;
    encode_status = qwimage_pixels_encode(&image, QWIMAGE_ENCODE_HEIC,
                                          &encoded, &encoded_size);
    memset(&decoded, 0, sizeof(decoded));
    decode_status = QW_STATUS_ERR_FORMAT;
    if (encode_status == QW_STATUS_OK && encoded != NULL && encoded_size > 16u) {
        decode_status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        if (decode_status == QW_STATUS_OK &&
            decoded.format == QWIMAGE_PIXEL_RGB24 &&
            decoded.width == width && decoded.height == height &&
            decoded.size == byte_count && decoded.pixels != NULL) {
            worst = max_abs_diff(decoded.pixels, pattern, byte_count, NULL);
        }
    }
    snprintf(message, sizeof(message),
             "HEIC %s %ux%u preserves visible size and QP26 diff %d <= %d",
             label, (unsigned)width, (unsigned)height, worst, tolerance);
    check(encode_status == QW_STATUS_OK && decode_status == QW_STATUS_OK &&
              worst <= tolerance,
          message);
    qwimage_pixels_release(&decoded);
    qwimage_pixels_buffer_release(encoded);
    free(pattern);
}

/* ------------------------------------------------------- known fixtures --- */

typedef struct QwKnownCase {
    const char *file;
    uint32_t width;
    uint32_t height;
    int is_heic;
} QwKnownCase;

static const QwKnownCase kKnownCases[] = {
    {"avif_lossless_32x24.avif", 32u, 24u, 0},
    {"avif_plain_32x24.avif", 32u, 24u, 0},
    {"avif_420_matrix6_32x24.avif", 32u, 24u, 0},
    {"avif_cdef_fi_32x24.avif", 32u, 24u, 0},
    {"avif_sgr_96x96.avif", 96u, 96u, 0},
    {"avif_lr_64x64.avif", 64u, 64u, 0},
    {"avif_svt_64x64.avif", 64u, 64u, 0},
    {"avif_svt_128x96.avif", 128u, 96u, 0},
    {"avif_rav1e_128x96.avif", 128u, 96u, 0},
    {"avif_ramp_256x256.avif", 256u, 256u, 0},
    {"avif_aom444_64x48.avif", 64u, 48u, 0},
    {"avif_rav1e420_64x48.avif", 64u, 48u, 0},
    {"heic_intra_32x24.heic", 32u, 24u, 1},
    {"heic_rows_128x96.heic", 128u, 96u, 1},
};

static void check_yuv_reference(const QwKnownCase *test, const uint8_t *codec,
                                size_t codec_size, const uint8_t *yuv_ref,
                                size_t yuv_ref_size)
{
    QwHeifDecodeOptions options;
    QwHeifDecodedImage image;
    uint8_t *joined;
    size_t total = 0u;
    size_t offset = 0u;
    int plane;
    char message[160];
    QwHeifStatus status;
    memset(&image, 0, sizeof(image));
    qwheif_decode_options_init(&options);
    options.output_format = QWHEIF_OUTPUT_YUV8;
    status = test->is_heic
                 ? qwheif_decode_heic(codec, codec_size, &options, &image)
                 : qwheif_decode_avif(codec, codec_size, &options, &image);
    snprintf(message, sizeof(message), "%s: HEIF YUV8 decode", test->file);
    check(status == QWHEIF_OK, message);
    if (status != QWHEIF_OK) {
        qwheif_image_free(&image);
        return;
    }
    for (plane = 0; plane < 3; ++plane) {
        total += (size_t)image.plane_width[plane] *
                 (size_t)image.plane_height[plane];
    }
    snprintf(message, sizeof(message), "%s: YUV8 byte count", test->file);
    check(total == yuv_ref_size && image.rgb == NULL, message);
    if (total != yuv_ref_size) {
        qwheif_image_free(&image);
        return;
    }
    joined = (uint8_t *)malloc(total ? total : 1u);
    check(joined != NULL, "YUV join allocation");
    if (joined == NULL) {
        qwheif_image_free(&image);
        return;
    }
    for (plane = 0; plane < 3; ++plane) {
        uint32_t row;
        for (row = 0u; row < image.plane_height[plane]; ++row) {
            size_t row_bytes = image.plane_width[plane];
            memcpy(joined + offset, image.planes[plane] +
                                        (size_t)row * image.strides[plane],
                   row_bytes);
            offset += row_bytes;
        }
    }
    snprintf(message, sizeof(message),
             "%s: YUV8 matches independent reference", test->file);
    check(memcmp(joined, yuv_ref, total) == 0, message);
    free(joined);
    qwheif_image_free(&image);
}

static void test_known_fixtures(void)
{
    size_t index;
    for (index = 0u; index < sizeof(kKnownCases) / sizeof(kKnownCases[0]);
         ++index) {
        const QwKnownCase *test = &kKnownCases[index];
        char rgb_name[160];
        char yuv_name[176];
        uint8_t *codec = NULL;
        uint8_t *rgb_ref = NULL;
        uint8_t *yuv_ref = NULL;
        size_t codec_size = 0u;
        size_t rgb_size = 0u;
        size_t yuv_size = 0u;
        QwImagePixels decoded;
        QwHeifDecodedImage image;
        QwHeifDecodeOptions options;
        QwStatus status;
        QwHeifStatus heif_status;
        char message[200];
        int engine_ok;
        snprintf(rgb_name, sizeof(rgb_name), "%s.rgb24", test->file);
        {
            /* YUV references are named after the stem: <name>.yuv. */
            const char *dot = strrchr(test->file, '.');
            size_t stem = dot != NULL ? (size_t)(dot - test->file)
                                      : strlen(test->file);
            memcpy(yuv_name, test->file, stem);
            memcpy(yuv_name + stem, ".yuv", 5u);
            memmove(yuv_name + 4u, yuv_name, stem + 5u);
            memcpy(yuv_name, "yuv/", 4u);
        }
        if (!read_file_into(QUIREWISE_IMAGE_HEIF_FORMAT_DIR, test->file,
                            &codec, &codec_size) ||
            !read_file_into(QUIREWISE_IMAGE_HEIF_FORMAT_DIR, rgb_name,
                            &rgb_ref, &rgb_size) ||
            !read_file_into(QUIREWISE_IMAGE_HEIF_DATA_DIR, yuv_name,
                            &yuv_ref, &yuv_size)) {
            on_fail(test->file, "fixtures readable");
            free(codec);
            free(rgb_ref);
            free(yuv_ref);
            continue;
        }
        snprintf(message, sizeof(message), "%s: reference size", test->file);
        check(rgb_size == (size_t)test->width * test->height * 3u, message);
        /* Engine selection in the adapter probes and the public probe. */
        if (test->is_heic) {
            engine_ok = qwimage_heic_probe(codec, codec_size) == 1 &&
                        qwimage_avif_probe(codec, codec_size) == 0;
        } else {
            engine_ok = qwimage_avif_probe(codec, codec_size) == 1 &&
                        qwimage_heic_probe(codec, codec_size) == 0;
        }
        snprintf(message, sizeof(message),
                 "%s: read-codec probe selects the right engine", test->file);
        check(engine_ok, message);
        snprintf(message, sizeof(message), "%s: public probe", test->file);
        check(qwimage_pixels_probe(codec, codec_size) == 1, message);
        /* Image public decode -> RGB24 reference. */
        memset(&decoded, 0, sizeof(decoded));
        status = qwimage_pixels_decode(codec, codec_size, &decoded);
        snprintf(message, sizeof(message), "%s: Image decode", test->file);
        check(status == QW_STATUS_OK, message);
        if (status == QW_STATUS_OK) {
            snprintf(message, sizeof(message),
                     "%s: Image RGB24 geometry and pixels", test->file);
            check(decoded.format == QWIMAGE_PIXEL_RGB24 &&
                      decoded.width == test->width &&
                      decoded.height == test->height &&
                      decoded.stride == (size_t)test->width * 3u &&
                      decoded.size == rgb_size &&
                      memcmp(decoded.pixels, rgb_ref, rgb_size) == 0,
                  message);
        }
        qwimage_pixels_release(&decoded);
        /* HEIF package decode -> RGB24: same bytes as Image and reference. */
        memset(&image, 0, sizeof(image));
        qwheif_decode_options_init(&options);
        heif_status = test->is_heic
                          ? qwheif_decode_heic(codec, codec_size, &options,
                                               &image)
                          : qwheif_decode_avif(codec, codec_size, &options,
                                               &image);
        snprintf(message, sizeof(message), "%s: HEIF package RGB decode",
                 test->file);
        check(heif_status == QWHEIF_OK, message);
        if (heif_status == QWHEIF_OK) {
            snprintf(message, sizeof(message),
                     "%s: HEIF RGB24 matches reference", test->file);
            check(image.rgb != NULL && image.format == QWHEIF_OUTPUT_RGB24 &&
                      image.width == test->width &&
                      image.height == test->height &&
                      memcmp(image.rgb, rgb_ref, rgb_size) == 0,
                  message);
        }
        qwheif_image_free(&image);
        /* Engine isolation: the explicit entry point for the other codec must
         * refuse the container instead of decoding it. */
        memset(&image, 0, sizeof(image));
        heif_status = test->is_heic
                          ? qwheif_decode_avif(codec, codec_size, NULL, &image)
                          : qwheif_decode_heic(codec, codec_size, NULL, &image);
        snprintf(message, sizeof(message),
                 "%s: wrong explicit engine returns UNSUPPORTED_ITEM",
                 test->file);
        check(heif_status == QWHEIF_ERR_UNSUPPORTED_ITEM, message);
        qwheif_image_free(&image);
        check_yuv_reference(test, codec, codec_size, yuv_ref, yuv_size);
        free(codec);
        free(rgb_ref);
        free(yuv_ref);
    }
}

/* --------------------------------------------------- orientation (15) ---- */

typedef struct QwOrientationCase {
    const char *name;
    const char *base;
    uint32_t width;
    uint32_t height;
    int rotation;
    int mirror;
    int clap;
    int is_heic;
} QwOrientationCase;

static const QwOrientationCase kOrientationCases[] = {
    {"orient_avif_irot90", "avif_plain_32x24.avif", 24u, 32u, 90, 0, 0, 0},
    {"orient_avif_irot180", "avif_plain_32x24.avif", 32u, 24u, 180, 0, 0, 0},
    {"orient_avif_irot270", "avif_plain_32x24.avif", 24u, 32u, 270, 0, 0, 0},
    {"orient_avif_imir0", "avif_plain_32x24.avif", 32u, 24u, 0, 1, 0, 0},
    {"orient_avif_imir1", "avif_plain_32x24.avif", 32u, 24u, 0, 2, 0, 0},
    {"orient_avif_clap_center", "avif_plain_32x24.avif", 16u, 12u, 0, 0, 1, 0},
    {"orient_avif_clap_offset", "avif_plain_32x24.avif", 16u, 12u, 0, 0, 1, 0},
    {"orient_avif_combo", "avif_plain_32x24.avif", 12u, 16u, 90, 1, 1, 0},
    {"orient_heic_irot90", "heic_intra_32x24.heic", 24u, 32u, 90, 0, 0, 1},
    {"orient_heic_irot180", "heic_intra_32x24.heic", 32u, 24u, 180, 0, 0, 1},
    {"orient_heic_irot270", "heic_intra_32x24.heic", 24u, 32u, 270, 0, 0, 1},
    {"orient_heic_imir0", "heic_intra_32x24.heic", 32u, 24u, 0, 1, 0, 1},
    {"orient_heic_imir1", "heic_intra_32x24.heic", 32u, 24u, 0, 2, 0, 1},
    {"orient_heic_clap_center", "heic_intra_32x24.heic", 16u, 12u, 0, 0, 1, 1},
    {"orient_heic_combo", "heic_intra_32x24.heic", 12u, 16u, 90, 2, 1, 1},
};

/* Applies clap -> irot -> imir (MIAF property order used by the HEIF writer)
 * to a tightly packed RGB24 image. Expected values are computed independently
 * here from the baseline decode. */
static uint8_t *apply_orientation(const uint8_t *rgb, uint32_t width,
                                  uint32_t height, int rotation, int mirror,
                                  uint32_t *out_width, uint32_t *out_height)
{
    uint32_t cw = width;
    uint32_t ch = height;
    uint32_t x;
    uint32_t y;
    uint8_t *current;
    uint8_t *next;
    current = (uint8_t *)malloc((size_t)cw * ch * 3u);
    if (current == NULL) {
        return NULL;
    }
    memcpy(current, rgb, (size_t)cw * ch * 3u);
    if (rotation != 0) {
        uint32_t rw = (rotation == 90 || rotation == 270) ? ch : cw;
        uint32_t rh = (rotation == 90 || rotation == 270) ? cw : ch;
        next = (uint8_t *)malloc((size_t)rw * rh * 3u);
        if (next == NULL) {
            free(current);
            return NULL;
        }
        for (y = 0u; y < ch; ++y) {
            for (x = 0u; x < cw; ++x) {
                uint32_t nx;
                uint32_t ny;
                if (rotation == 90) { /* counter-clockwise */
                    nx = y;
                    ny = cw - 1u - x;
                } else if (rotation == 180) {
                    nx = cw - 1u - x;
                    ny = ch - 1u - y;
                } else { /* 270 counter-clockwise */
                    nx = ch - 1u - y;
                    ny = x;
                }
                memcpy(next + ((size_t)ny * rw + nx) * 3u,
                       current + ((size_t)y * cw + x) * 3u, 3u);
            }
        }
        free(current);
        current = next;
        cw = rw;
        ch = rh;
    }
    if (mirror == 1 || mirror == 2) {
        next = (uint8_t *)malloc((size_t)cw * ch * 3u);
        if (next == NULL) {
            free(current);
            return NULL;
        }
        for (y = 0u; y < ch; ++y) {
            for (x = 0u; x < cw; ++x) {
                uint32_t nx = mirror == 1 ? cw - 1u - x : x;
                uint32_t ny = mirror == 2 ? ch - 1u - y : y;
                memcpy(next + ((size_t)ny * cw + nx) * 3u,
                       current + ((size_t)y * cw + x) * 3u, 3u);
            }
        }
        free(current);
        current = next;
    }
    *out_width = cw;
    *out_height = ch;
    return current;
}

static void test_orientation_fixtures(void)
{
    size_t index;
    for (index = 0u;
         index < sizeof(kOrientationCases) / sizeof(kOrientationCases[0]);
         ++index) {
        const QwOrientationCase *test = &kOrientationCases[index];
        char codec_name[128];
        char ref_name[128];
        char path[1024];
        uint8_t *codec = NULL;
        uint8_t *rgb_ref = NULL;
        uint8_t *base_ref = NULL;
        size_t codec_size = 0u;
        size_t rgb_size = 0u;
        size_t base_size = 0u;
        QwImagePixels decoded;
        QwHeifDecodeOptions options;
        QwHeifDecodedImage image;
        QwStatus status;
        QwHeifStatus heif_status;
        char message[200];
        snprintf(codec_name, sizeof(codec_name), "%s.%s", test->name,
                 test->is_heic ? "heic" : "avif");
        snprintf(ref_name, sizeof(ref_name), "%s.rgb24", test->name);
        {
            char rel_codec[160];
            char rel_ref[160];
            snprintf(rel_codec, sizeof(rel_codec), "orientation/%s",
                     codec_name);
            snprintf(rel_ref, sizeof(rel_ref), "orientation/%s", ref_name);
            if (!read_file_into(QUIREWISE_IMAGE_HEIF_DATA_DIR, rel_codec,
                                &codec, &codec_size) ||
                !read_file_into(QUIREWISE_IMAGE_HEIF_DATA_DIR, rel_ref,
                                &rgb_ref, &rgb_size)) {
                on_fail(test->name, "orientation fixtures readable");
                free(codec);
                free(rgb_ref);
                continue;
            }
        }
        {
            char base_name[176];
            snprintf(base_name, sizeof(base_name), "%s.rgb24", test->base);
            if (!read_file_into(QUIREWISE_IMAGE_HEIF_FORMAT_DIR, base_name,
                                &base_ref, &base_size)) {
                on_fail(test->name, "base fixture readable");
                free(codec);
                free(rgb_ref);
                continue;
            }
        }
        if (test->is_heic) {
            check(qwimage_heic_probe(codec, codec_size) == 1 &&
                      qwimage_avif_probe(codec, codec_size) == 0,
                  "orientation: HEIC engine selected");
        } else {
            check(qwimage_avif_probe(codec, codec_size) == 1 &&
                      qwimage_heic_probe(codec, codec_size) == 0,
                  "orientation: AVIF engine selected");
        }
        memset(&decoded, 0, sizeof(decoded));
        status = qwimage_pixels_decode(codec, codec_size, &decoded);
        snprintf(message, sizeof(message), "%s: Image decode", test->name);
        check(status == QW_STATUS_OK, message);
        if (status == QW_STATUS_OK) {
            snprintf(message, sizeof(message),
                     "%s: transformed RGB24 matches independent reference",
                     test->name);
            check(decoded.format == QWIMAGE_PIXEL_RGB24 &&
                      decoded.width == test->width &&
                      decoded.height == test->height &&
                      decoded.size == rgb_size &&
                      memcmp(decoded.pixels, rgb_ref, rgb_size) == 0,
                  message);
        }
        qwimage_pixels_release(&decoded);
        /* The HEIF package reports the applied metadata and its coded-pixel
         * path returns the untransformed baseline. */
        memset(&image, 0, sizeof(image));
        qwheif_decode_options_init(&options);
        heif_status = test->is_heic
                          ? qwheif_decode_heic(codec, codec_size, &options,
                                               &image)
                          : qwheif_decode_avif(codec, codec_size, &options,
                                               &image);
        snprintf(message, sizeof(message), "%s: HEIF oriented decode",
                 test->name);
        check(heif_status == QWHEIF_OK, message);
        if (heif_status == QWHEIF_OK) {
            snprintf(message, sizeof(message),
                     "%s: HEIF transform metadata", test->name);
            check(image.width == test->width && image.height == test->height &&
                      image.rotation == test->rotation &&
                      image.mirror == test->mirror &&
                      image.clap_applied == test->clap && image.rgb != NULL &&
                      memcmp(image.rgb, rgb_ref, rgb_size) == 0,
                  message);
        }
        qwheif_image_free(&image);
        memset(&image, 0, sizeof(image));
        qwheif_decode_options_init(&options);
        options.ignore_transforms = 1;
        heif_status = test->is_heic
                          ? qwheif_decode_heic(codec, codec_size, &options,
                                               &image)
                          : qwheif_decode_avif(codec, codec_size, &options,
                                               &image);
        snprintf(message, sizeof(message), "%s: ignore_transforms decode",
                 test->name);
        check(heif_status == QWHEIF_OK && image.rgb != NULL &&
                  (size_t)image.width * image.height * 3u == base_size &&
                  memcmp(image.rgb, base_ref, base_size) == 0,
              message);
        qwheif_image_free(&image);
        /* Provider read exposes the transformed pixel dimensions and the
         * container media type; the default image is the only page. */
        snprintf(path, sizeof(path), "%s/orientation/%s",
                 QUIREWISE_IMAGE_HEIF_DATA_DIR, codec_name);
        {
            QwReadOptions read_options;
            QwDocument *document = NULL;
            const QwFixedView *fixed;
            QwStatus read_status;
            size_t frame_count = 0u;
            qw_read_options_init(&read_options);
            read_options.format_hint =
                test->is_heic ? "heic" : "avif";
            read_options.source_path = path;
            read_status = qw_read_path(path, &read_options, &document, NULL);
            snprintf(message, sizeof(message), "%s: provider read", test->name);
            check(read_status == QW_STATUS_OK && document != NULL, message);
            if (read_status == QW_STATUS_OK && document != NULL) {
                fixed = qw_document_fixed(document);
                snprintf(message, sizeof(message),
                         "%s: provider page/media metadata", test->name);
                check(fixed != NULL && fixed->page_count == 1u &&
                          fixed->pages[0].block_count == 1u &&
                          fixed->pages[0].blocks[0].kind == QW_FIXED_IMAGE &&
                          fixed->pages[0].blocks[0].image.media_type != NULL &&
                          strcmp(fixed->pages[0].blocks[0].image.media_type,
                                 test->is_heic ? "image/heic" : "image/avif") ==
                              0 &&
                          fixed->pages[0].blocks[0].image.pixel_width ==
                              test->width &&
                          fixed->pages[0].blocks[0].image.pixel_height ==
                              test->height,
                      message);
                qw_document_free(document);
            }
            snprintf(message, sizeof(message), "%s: frame_count is 1",
                     test->name);
            check(qwimage_pixels_frame_count(codec, codec_size,
                                             &frame_count) == QW_STATUS_OK &&
                      frame_count == 1u,
                  message);
        }
        free(codec);
        free(rgb_ref);
        free(base_ref);
    }
}

/* ---------------------------------------------------------- negatives ---- */

typedef struct QwNegativeCase {
    const char *file;
    int expected_status;
} QwNegativeCase;

static const QwNegativeCase kContainerNegatives[] = {
    {"empty_iinf.avif", QW_STATUS_ERR_FORMAT},
    {"duplicate_pitm.avif", QW_STATUS_ERR_FORMAT},
    {"primary_missing.avif", QW_STATUS_ERR_FORMAT},
    {"bad_iref_target.avif", QW_STATUS_ERR_FORMAT},
    {"bad_iref_from.avif", QW_STATUS_ERR_FORMAT},
    {"bad_ipma_prop.avif", QW_STATUS_ERR_FORMAT},
    {"bad_ipma_item.avif", QW_STATUS_ERR_FORMAT},
    {"bad_ipma_flag.avif", QW_STATUS_ERR_FORMAT},
    {"iloc_oob.avif", QW_STATUS_ERR_FORMAT},
    {"iloc_no_extents.avif", QW_STATUS_ERR_FORMAT},
    {"iloc_ext_ref.avif", QW_STATUS_ERR_FORMAT},
    {"iloc_method2.avif", QW_STATUS_ERR_UNSUPPORTED},
    {"iloc_bad_size.avif", QW_STATUS_ERR_FORMAT},
    {"protected_item.avif", QW_STATUS_ERR_UNSUPPORTED},
    {"missing_ispe.avif", QW_STATUS_ERR_FORMAT},
    {"missing_av1c.avif", QW_STATUS_ERR_FORMAT},
    {"missing_hvcc.heic", QW_STATUS_ERR_FORMAT},
    {"bad_ispe_zero.avif", QW_STATUS_ERR_FORMAT},
    {"ispe_mismatch.avif", QW_STATUS_ERR_FORMAT},
    {"bad_av1c_marker.avif", QW_STATUS_ERR_FORMAT},
    {"bad_av1c_version.avif", QW_STATUS_ERR_FORMAT},
    {"av1c_chroma_mismatch.avif", QW_STATUS_ERR_FORMAT},
    {"bad_hvcc_version.heic", QW_STATUS_ERR_FORMAT},
    {"hvcc_trunc_array.heic", QW_STATUS_ERR_FORMAT},
    {"avif_pixi_10bit.avif", QW_STATUS_ERR_UNSUPPORTED},
    {"bad_irot.avif", QW_STATUS_ERR_FORMAT},
    {"bad_imir.avif", QW_STATUS_ERR_FORMAT},
    {"bad_clap_den.avif", QW_STATUS_ERR_FORMAT},
    {"clap_oob.avif", QW_STATUS_ERR_FORMAT},
    {"clap_nonintegral.avif", QW_STATUS_ERR_UNSUPPORTED},
    {"duplicate_ispe.avif", QW_STATUS_ERR_FORMAT},
    {"unknown_essential.avif", QW_STATUS_ERR_UNSUPPORTED},
    {"avif_trunc_payload.avif", QW_STATUS_ERR_FORMAT},
    {"heic_trunc_nal.heic", QW_STATUS_ERR_FORMAT},
    {"tenbit.avif", QW_STATUS_ERR_UNSUPPORTED},
    {"hevc_10bit.heic", QW_STATUS_ERR_UNSUPPORTED},
    {"hevc_444.heic", QW_STATUS_ERR_UNSUPPORTED},
    {"hevc_pslice.heic", QW_STATUS_ERR_UNSUPPORTED},
    {"hevc_two_pictures.heic", QW_STATUS_ERR_UNSUPPORTED},
};

/* Inputs that the HEIF package does not even recognise structurally. Image's
 * ordered probes reject them as a group; no codec reaches decode. */
static const char *const kUnrecognisedInputs[] = {
    "tiny.bin",           "garbage.bin",       "trunc_ftyp.avif",
    "trunc_meta.avif",    "trunc_mdat.avif",   "trailing_bytes.avif",
    "bad_box_size.avif",  "no_ftyp.avif",      "bad_brand.avif",
    "no_meta.avif",       "no_mdat.avif",      "bad_meta_version.avif",
    "bad_hdlr.avif",      "no_iinf.avif",      "no_iprp.avif",
    "no_iloc.avif",       "no_hdlr.avif",      "missing_pitm.avif",
};

static void test_negative_fixtures(void)
{
    size_t index;
    for (index = 0u;
         index < sizeof(kContainerNegatives) / sizeof(kContainerNegatives[0]);
         ++index) {
        const QwNegativeCase *test = &kContainerNegatives[index];
        uint8_t *data = NULL;
        size_t size = 0u;
        QwImagePixels image;
        int status;
        char message[200];
        {
            char rel[160];
            snprintf(rel, sizeof(rel), "negative/%s", test->file);
            if (!read_file_into(QUIREWISE_IMAGE_HEIF_DATA_DIR, rel, &data,
                                &size)) {
                on_fail(test->file, "negative fixture readable");
                continue;
            }
        }
        snprintf(message, sizeof(message), "%s: recognised as HEIF", test->file);
        check(qwimage_pixels_probe(data, size) == 1 &&
                  (qwimage_avif_probe(data, size) == 1 ||
                   qwimage_heic_probe(data, size) == 1),
              message);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(data, size, &image);
        snprintf(message, sizeof(message),
                 "%s: decode status %d expected %d", test->file, status,
                 test->expected_status);
        check(status == test->expected_status, message);
        snprintf(message, sizeof(message),
                 "%s: failure leaves output zeroed", test->file);
        check(image.pixels == NULL && image.size == 0u &&
                  image.width == 0u && image.height == 0u,
              message);
        qwimage_pixels_release(&image);
        free(data);
    }
    /* Empty input is rejected as an argument error by the public API. */
    {
        uint8_t dummy = 0u;
        QwImagePixels image;
        memset(&image, 0, sizeof(image));
        check(qwimage_pixels_decode(&dummy, 0u, &image) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "empty input reports INVALID_ARGUMENT");
    }
    for (index = 0u; index < sizeof(kUnrecognisedInputs) /
                              sizeof(kUnrecognisedInputs[0]);
         ++index) {
        uint8_t *data = NULL;
        size_t size = 0u;
        QwImagePixels image;
        int status;
        char message[200];
        {
            char rel[160];
            snprintf(rel, sizeof(rel), "negative/%s",
                     kUnrecognisedInputs[index]);
            if (!read_file_into(QUIREWISE_IMAGE_HEIF_DATA_DIR, rel, &data,
                                &size)) {
                on_fail(kUnrecognisedInputs[index], "fixture readable");
                continue;
            }
        }
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(data, size, &image);
        snprintf(message, sizeof(message), "%s: rejected",
                 kUnrecognisedInputs[index]);
        check(status != QW_STATUS_OK && image.pixels == NULL &&
                  image.size == 0u,
              message);
        qwimage_pixels_release(&image);
        free(data);
    }
    /* Derived image items are recognised but not decodable as a primary
     * image; the multi-item / idat / multi-extent variants decode to the
     * known baseline pixels through the AVIF/HEIC engines. */
    {
        static const struct {
            const char *file;
            int kind; /* 0 = avif baseline, 1 = heic baseline */
            int expected; /* 0 = unsupported, 1 = decodes to baseline */
        } cases[] = {
            {"synthetic/grid_primary.avif", 0, 0},
            {"synthetic/iovl_primary.avif", 0, 0},
            {"synthetic/multi_avif.avif", 0, 1},
            {"synthetic/multi_extent_avif.avif", 0, 1},
            {"synthetic/idat_avif.avif", 0, 1},
            {"synthetic/variant_v1v3.avif", 0, 1},
            {"synthetic/unknown_nonessential.avif", 0, 1},
            {"synthetic/multi_heic.heic", 1, 1},
        };
        static const char *const refs[] = {"avif_plain_32x24.avif.rgb24",
                                          "heic_intra_32x24.heic.rgb24"};
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            uint8_t *data = NULL;
            uint8_t *ref = NULL;
            size_t size = 0u;
            size_t ref_size = 0u;
            QwImagePixels image;
            int status;
            char message[200];
            if (!read_file_into(QUIREWISE_IMAGE_HEIF_DATA_DIR, cases[index].file,
                                &data, &size) ||
                !read_file_into(QUIREWISE_IMAGE_HEIF_FORMAT_DIR,
                                refs[cases[index].kind], &ref, &ref_size)) {
                on_fail(cases[index].file, "synthetic fixture readable");
                free(data);
                free(ref);
                continue;
            }
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode(data, size, &image);
            if (cases[index].expected == 0) {
                snprintf(message, sizeof(message),
                         "%s: derived primary item is UNSUPPORTED",
                         cases[index].file);
                check(status == QW_STATUS_ERR_UNSUPPORTED, message);
            } else {
                snprintf(message, sizeof(message),
                         "%s: primary decodes to baseline pixels",
                         cases[index].file);
                check(status == QW_STATUS_OK &&
                          image.size == ref_size &&
                          memcmp(image.pixels, ref, ref_size) == 0,
                      message);
            }
            qwimage_pixels_release(&image);
            free(data);
            free(ref);
        }
    }
}

/* ------------------------------------------------------------- writes ---- */

static int ftyp_has_brand(const uint8_t *data, size_t size, const char *brand)
{
    uint32_t box_size;
    size_t offset;
    if (size < 16u || memcmp(data + 4u, "ftyp", 4u) != 0) {
        return 0;
    }
    box_size = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
               ((uint32_t)data[2] << 8) | (uint32_t)data[3];
    if (box_size < 16u || box_size > size) {
        return 0;
    }
    for (offset = 8u; offset + 4u <= (size_t)box_size; offset += 4u) {
        if (memcmp(data + offset, brand, 4u) == 0) {
            return 1;
        }
    }
    return 0;
}

static void test_encode_roundtrip(void)
{
    uint8_t *pattern;
    uint8_t *odd_pattern;
    uint8_t *gray;
    QwImagePixels rgb;
    QwImagePixels odd;
    QwImagePixels gray_image;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    QwStatus status;
    QwImagePixels decoded;
    char message[160];
    pattern = (uint8_t *)malloc(32u * 24u * 3u);
    odd_pattern = (uint8_t *)malloc(17u * 13u * 3u);
    gray = (uint8_t *)malloc(8u * 8u);
    check(pattern != NULL && odd_pattern != NULL && gray != NULL,
          "encode test buffers allocated");
    if (pattern == NULL || odd_pattern == NULL || gray == NULL) {
        free(pattern);
        free(odd_pattern);
        free(gray);
        return;
    }
    make_pattern(pattern, 32u, 24u, 0);
    make_pattern(odd_pattern, 17u, 13u, 0);
    {
        size_t i;
        for (i = 0u; i < 64u; ++i) {
            gray[i] = (uint8_t)(i * 4u);
        }
    }
    memset(&rgb, 0, sizeof(rgb));
    rgb.pixels = pattern;
    rgb.size = 32u * 24u * 3u;
    rgb.stride = 32u * 3u;
    rgb.width = 32u;
    rgb.height = 24u;
    rgb.format = QWIMAGE_PIXEL_RGB24;
    memset(&odd, 0, sizeof(odd));
    odd.pixels = odd_pattern;
    odd.size = 17u * 13u * 3u;
    odd.stride = 17u * 3u;
    odd.width = 17u;
    odd.height = 13u;
    odd.format = QWIMAGE_PIXEL_RGB24;
    memset(&gray_image, 0, sizeof(gray_image));
    gray_image.pixels = gray;
    gray_image.size = 64u;
    gray_image.stride = 8u;
    gray_image.width = 8u;
    gray_image.height = 8u;
    gray_image.format = QWIMAGE_PIXEL_GRAY8;
    /* AVIF: lossless, byte-exact RGB24 round trip. */
    status = qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_AVIF, &encoded,
                                   &encoded_size);
    check(status == QW_STATUS_OK && encoded != NULL && encoded_size > 16u &&
              ftyp_has_brand(encoded, encoded_size, "avif"),
          "AVIF encode produces an avif container");
    if (status == QW_STATUS_OK) {
        memset(&decoded, 0, sizeof(decoded));
        status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        check(status == QW_STATUS_OK &&
                  decoded.format == QWIMAGE_PIXEL_RGB24 &&
                  decoded.width == 32u && decoded.height == 24u &&
                  decoded.size == rgb.size &&
                  memcmp(decoded.pixels, pattern, rgb.size) == 0,
              "AVIF lossless RGB24 round trip is byte-exact");
        check(qwimage_avif_probe(encoded, encoded_size) == 1 &&
                  qwimage_heic_probe(encoded, encoded_size) == 0,
              "written AVIF is routed to the AVIF engine");
        qwimage_pixels_release(&decoded);
    }
    qwimage_pixels_buffer_release(encoded);
    encoded = NULL;
    encoded_size = 0u;
    /* AVIF odd dimensions are supported by the lossless 4:4:4 subset. */
    status = qwimage_pixels_encode(&odd, QWIMAGE_ENCODE_AVIF, &encoded,
                                   &encoded_size);
    check(status == QW_STATUS_OK && encoded != NULL,
          "AVIF odd-size lossless encode succeeds");
    if (status == QW_STATUS_OK) {
        memset(&decoded, 0, sizeof(decoded));
        status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        check(status == QW_STATUS_OK && decoded.width == 17u &&
                  decoded.height == 13u && decoded.size == odd.size &&
                  memcmp(decoded.pixels, odd_pattern, odd.size) == 0,
              "AVIF odd-size round trip is byte-exact");
        qwimage_pixels_release(&decoded);
    }
    qwimage_pixels_buffer_release(encoded);
    encoded = NULL;
    encoded_size = 0u;
    /* AVIF from GRAY8 (expanded to replicated RGB24). */
    status = qwimage_pixels_encode(&gray_image, QWIMAGE_ENCODE_AVIF, &encoded,
                                   &encoded_size);
    check(status == QW_STATUS_OK && encoded != NULL,
          "AVIF Gray8 encode succeeds");
    if (status == QW_STATUS_OK) {
        size_t i;
        int gray_ok = 1;
        memset(&decoded, 0, sizeof(decoded));
        status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        if (status != QW_STATUS_OK || decoded.format != QWIMAGE_PIXEL_RGB24 ||
            decoded.width != 8u || decoded.height != 8u) {
            gray_ok = 0;
        } else {
            for (i = 0u; i < 64u; ++i) {
                if (decoded.pixels[i * 3u + 0u] != gray[i] ||
                    decoded.pixels[i * 3u + 1u] != gray[i] ||
                    decoded.pixels[i * 3u + 2u] != gray[i]) {
                    gray_ok = 0;
                    break;
                }
            }
        }
        check(gray_ok, "AVIF Gray8 round trip is byte-exact");
        qwimage_pixels_release(&decoded);
    }
    qwimage_pixels_buffer_release(encoded);
    encoded = NULL;
    encoded_size = 0u;
    /* HEIC: 8-bit 4:2:0 lossy at the package default QP 26; the HEIF-package-registered
     * bound for a 32x24 gradient at QP 26 is max per-sample difference 48. */
    status = qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_HEIC, &encoded,
                                   &encoded_size);
    check(status == QW_STATUS_OK && encoded != NULL && encoded_size > 16u &&
              ftyp_has_brand(encoded, encoded_size, "heic"),
          "HEIC encode produces a heic container");
    if (status == QW_STATUS_OK) {
        size_t first = 0u;
        int worst;
        memset(&decoded, 0, sizeof(decoded));
        status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        check(status == QW_STATUS_OK &&
                  decoded.format == QWIMAGE_PIXEL_RGB24 &&
                  decoded.width == 32u && decoded.height == 24u,
              "HEIC decode succeeds after Image encode");
        worst = (status == QW_STATUS_OK)
                    ? max_abs_diff(decoded.pixels, pattern, rgb.size, &first)
                    : 999;
        snprintf(message, sizeof(message),
                 "HEIC QP26 gradient max diff %d <= 48 (first at byte %zu)",
                 worst, first);
        check(worst <= 48, message);
        check(qwimage_heic_probe(encoded, encoded_size) == 1 &&
                  qwimage_avif_probe(encoded, encoded_size) == 0,
              "written HEIC is routed to the HEIC engine");
        qwimage_pixels_release(&decoded);
    }
    qwimage_pixels_buffer_release(encoded);
    encoded = NULL;
    encoded_size = 0u;
    /* HEIC from GRAY8: 8x8 constant ramp; registered QP26 8x8 bound is 64. */
    status = qwimage_pixels_encode(&gray_image, QWIMAGE_ENCODE_HEIC, &encoded,
                                   &encoded_size);
    check(status == QW_STATUS_OK && encoded != NULL,
          "HEIC Gray8 encode succeeds");
    if (status == QW_STATUS_OK) {
        size_t i;
        int worst = 0;
        memset(&decoded, 0, sizeof(decoded));
        status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        check(status == QW_STATUS_OK && decoded.width == 8u &&
                  decoded.height == 8u,
              "HEIC Gray8 decode succeeds");
        if (status == QW_STATUS_OK) {
            for (i = 0u; i < 64u; ++i) {
                int diff = (int)decoded.pixels[i * 3u] - (int)gray[i];
                if (diff < 0) diff = -diff;
                if (diff > worst) worst = diff;
            }
        }
        snprintf(message, sizeof(message),
                 "HEIC Gray8 QP26 max diff %d <= 64", worst);
        check(status == QW_STATUS_OK && worst <= 64, message);
        qwimage_pixels_release(&decoded);
    }
    qwimage_pixels_buffer_release(encoded);
    encoded = NULL;
    encoded_size = 0u;
    /* Unsupported inputs and shapes keep explicit statuses. */
    {
        uint8_t rgba_pixels[8u * 8u * 4u];
        QwImagePixels rgba;
        memset(rgba_pixels, 0x80, sizeof(rgba_pixels));
        memset(&rgba, 0, sizeof(rgba));
        rgba.pixels = rgba_pixels;
        rgba.size = sizeof(rgba_pixels);
        rgba.stride = 8u * 4u;
        rgba.width = 8u;
        rgba.height = 8u;
        rgba.format = QWIMAGE_PIXEL_RGBA32;
        encoded = (uint8_t *)0x1;
        encoded_size = 77u;
        check(qwimage_pixels_encode(&rgba, QWIMAGE_ENCODE_AVIF, &encoded,
                                    &encoded_size) == QW_STATUS_ERR_UNSUPPORTED &&
                  encoded == NULL && encoded_size == 0u,
              "RGBA32 to AVIF is UNSUPPORTED and resets outputs");
        encoded = (uint8_t *)0x1;
        encoded_size = 77u;
        check(qwimage_pixels_encode(&rgba, QWIMAGE_ENCODE_HEIC, &encoded,
                                    &encoded_size) == QW_STATUS_ERR_UNSUPPORTED &&
                  encoded == NULL && encoded_size == 0u,
              "RGBA32 to HEIC is UNSUPPORTED and resets outputs");
    }
    {
        static const struct {
            uint32_t width;
            uint32_t height;
            int tolerance;
            const char *label;
        } shapes[] = {
            {1u, 1u, 0, "minimum"},
            {2u, 2u, 8, "tiny-even"},
            {3u, 2u, 48, "tiny-odd-width"},
            {4u, 3u, 80, "small-odd-height"},
            {5u, 4u, 60, "small-odd-width"},
            {6u, 8u, 40, "small-width"},
            {7u, 8u, 40, "small-odd-width"},
            {8u, 4u, 48, "small-height"},
            {8u, 6u, 40, "small-height"},
            {8u, 8u, 40, "minimum-coded"},
            {17u, 13u, 32, "odd-both"},
            {32u, 24u, 48, "regular"},
            {257u, 128u, 24, "wide-odd"},
            {794u, 595u, 16, "odp-raster-size"},
            {1600u, 1125u, 16, "dxf-raster-size"},
        };
        size_t index;
        for (index = 0u; index < sizeof(shapes) / sizeof(shapes[0]); ++index) {
            check_heic_shape_roundtrip(shapes[index].width,
                                       shapes[index].height,
                                       shapes[index].tolerance,
                                       shapes[index].label);
        }
    }
    {
        uint8_t *wide = (uint8_t *)malloc(4097u * 8u * 3u);
        QwImagePixels oversized;
        check(wide != NULL, "AVIF dimension-limit fixture allocated");
        if (wide != NULL) {
            size_t i;
            for (i = 0u; i < 4097u * 8u * 3u; ++i) wide[i] = 0u;
            memset(&oversized, 0, sizeof(oversized));
            oversized.pixels = wide;
            oversized.size = 4097u * 8u * 3u;
            oversized.stride = 4097u * 3u;
            oversized.width = 4097u;
            oversized.height = 8u;
            oversized.format = QWIMAGE_PIXEL_RGB24;
            encoded = (uint8_t *)0x1;
            encoded_size = 77u;
            check(qwimage_pixels_encode(&oversized, QWIMAGE_ENCODE_AVIF,
                                        &encoded, &encoded_size) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT &&
                      encoded == NULL && encoded_size == 0u,
                  "AVIF width > 4096 maps HEIF LIMIT_EXCEEDED to RESOURCE_LIMIT");
        }
        free(wide);
    }
    free(pattern);
    free(odd_pattern);
    free(gray);
}

/* Writes containers through the HEIF package with orientation/attribute
 * options and verifies Image decodes the transformed pixels. The expected
 * transform is computed independently from the untransformed container. */
static void test_orientation_write_roundtrip(void)
{
    static const struct {
        int is_heic;
        int rotation;
        int mirror;
        int clap;
        uint32_t clap_w;
        uint32_t clap_h;
    } cases[] = {
        {0, 90, 0, 0, 0u, 0u},
        {0, 0, 1, 0, 0u, 0u},
        {0, 0, 2, 0, 0u, 0u},
        {0, 0, 0, 1, 24u, 16u},
        {0, 90, 1, 1, 24u, 16u},
        {1, 90, 0, 0, 0u, 0u},
        {1, 0, 1, 0, 0u, 0u},
        {1, 0, 0, 1, 24u, 16u},
        {1, 90, 2, 1, 24u, 16u},
    };
    uint8_t *pattern = (uint8_t *)malloc(32u * 24u * 3u);
    size_t index;
    check(pattern != NULL, "orientation write pattern allocated");
    if (pattern == NULL) {
        return;
    }
    make_pattern(pattern, 32u, 24u, 0);
    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        QwHeifEncodeOptions options;
        uint8_t *baseline = NULL;
        size_t baseline_size = 0u;
        uint8_t *oriented = NULL;
        size_t oriented_size = 0u;
        QwHeifStatus heif_status;
        QwImagePixels baseline_pixels;
        QwImagePixels oriented_pixels;
        uint8_t *expected;
        uint32_t expected_width = 0u;
        uint32_t expected_height = 0u;
        QwStatus status;
        char message[200];
        qwheif_encode_options_init(&options);
        if (cases[index].is_heic) {
            /* HEIC has no lossless mode; pin QP 10 so the baseline and the
             * oriented container use identical coded pixels. */
            options.quality = 10;
        } else {
            options.quality = 0; /* AVIF lossless */
        }
        heif_status = cases[index].is_heic
                          ? qwheif_encode_heic(pattern, 32u * 24u * 3u, 32u,
                                               24u, &options, &baseline,
                                               &baseline_size)
                          : qwheif_encode_avif(pattern, 32u * 24u * 3u, 32u,
                                               24u, &options, &baseline,
                                               &baseline_size);
        check(heif_status == QWHEIF_OK && baseline != NULL,
              "orientation: baseline container written");
        if (heif_status != QWHEIF_OK) {
            qwheif_free(baseline);
            continue;
        }
        qwheif_encode_options_init(&options);
        options.quality = cases[index].is_heic ? 10 : 0;
        options.rotation = cases[index].rotation;
        options.mirror = cases[index].mirror;
        if (cases[index].clap) {
            options.clap_enabled = 1;
            options.clap_width = cases[index].clap_w;
            options.clap_height = cases[index].clap_h;
        }
        heif_status = cases[index].is_heic
                          ? qwheif_encode_heic(pattern, 32u * 24u * 3u, 32u,
                                               24u, &options, &oriented,
                                               &oriented_size)
                          : qwheif_encode_avif(pattern, 32u * 24u * 3u, 32u,
                                               24u, &options, &oriented,
                                               &oriented_size);
        snprintf(message, sizeof(message),
                 "orientation write #%zu: oriented container written", index);
        check(heif_status == QWHEIF_OK && oriented != NULL, message);
        if (heif_status != QWHEIF_OK) {
            qwheif_free(baseline);
            qwheif_free(oriented);
            continue;
        }
        memset(&baseline_pixels, 0, sizeof(baseline_pixels));
        memset(&oriented_pixels, 0, sizeof(oriented_pixels));
        status = qwimage_pixels_decode(baseline, baseline_size,
                                       &baseline_pixels);
        snprintf(message, sizeof(message),
                 "orientation write #%zu: baseline Image decode", index);
        check(status == QW_STATUS_OK, message);
        status = qwimage_pixels_decode(oriented, oriented_size,
                                       &oriented_pixels);
        snprintf(message, sizeof(message),
                 "orientation write #%zu: oriented Image decode", index);
        check(status == QW_STATUS_OK, message);
        if (status == QW_STATUS_OK && baseline_pixels.pixels != NULL) {
            uint32_t cw = cases[index].clap ? 24u : 32u;
            uint32_t ch = cases[index].clap ? 16u : 24u;
            uint32_t left = (32u - cw) / 2u;
            uint32_t top = (24u - ch) / 2u;
            uint8_t *cropped = (uint8_t *)malloc((size_t)cw * ch * 3u);
            size_t y;
            check(cropped != NULL, "orientation: crop buffer");
            if (cropped == NULL) {
                qwimage_pixels_release(&baseline_pixels);
                qwimage_pixels_release(&oriented_pixels);
                qwheif_free(baseline);
                qwheif_free(oriented);
                continue;
            }
            for (y = 0u; y < ch; ++y) {
                memcpy(cropped + y * cw * 3u,
                       baseline_pixels.pixels +
                           ((y + top) * 32u + left) * 3u,
                       (size_t)cw * 3u);
            }
            expected = apply_orientation(cropped, cw, ch,
                                         (int)cases[index].rotation,
                                         (int)cases[index].mirror,
                                         &expected_width, &expected_height);
            free(cropped);
            snprintf(message, sizeof(message),
                     "orientation write #%zu: transformed pixels", index);
            check(expected != NULL &&
                      oriented_pixels.width == expected_width &&
                      oriented_pixels.height == expected_height &&
                      oriented_pixels.size ==
                          (size_t)expected_width * expected_height * 3u &&
                      memcmp(oriented_pixels.pixels, expected,
                             oriented_pixels.size) == 0,
                  message);
            free(expected);
        }
        qwimage_pixels_release(&baseline_pixels);
        qwimage_pixels_release(&oriented_pixels);
        qwheif_free(baseline);
        qwheif_free(oriented);
    }
    free(pattern);
}

/* --------------------------------------------------------- provider ------- */

static void test_provider_transcode_and_budget(void)
{
    char png_path[1024];
    uint8_t *png_bytes = NULL;
    uint8_t *avif_bytes = NULL;
    uint8_t *heic_bytes = NULL;
    size_t png_size = 0u;
    size_t avif_size = 0u;
    size_t heic_size = 0u;
    QwImagePixels png_pixels;
    QwImagePixels avif_pixels;
    QwImagePixels heic_pixels;
    QwConvertOptions convert_options;
    QwBuffer converted;
    QwSink sink;
    QwStatus status;
    char message[200];
    /* Transcode a PNG through the provider to each new target and read the
     * result back through the registry/provider. */
    snprintf(png_path, sizeof(png_path), "%s/png_rgb16_24x16.png",
             QUIREWISE_IMAGE_HEIF_FORMAT_DIR);
    /* Use in-memory conversion: qw_convert_path writes to a sink, so the
     * converted bytes never touch the source tree. */
    if (!read_file_into(QUIREWISE_IMAGE_HEIF_FORMAT_DIR,
                        "png_rgb16_24x16.png", &png_bytes, &png_size)) {
        on_fail("provider transcode", "PNG fixture readable");
        return;
    }
    memset(&png_pixels, 0, sizeof(png_pixels));
    status = qwimage_pixels_decode(png_bytes, png_size, &png_pixels);
    check(status == QW_STATUS_OK, "provider transcode: PNG baseline decode");
    qw_convert_options_init(&convert_options);
    qw_buffer_init(&converted);
    status = qw_sink_memory(&converted, &sink);
    check(status == QW_STATUS_OK, "provider transcode: memory sink (avif)");
    if (status == QW_STATUS_OK) {
        status = qw_convert_path(png_path, "avif", &convert_options, &sink,
                                 NULL);
        snprintf(message, sizeof(message), "provider transcode PNG->avif: %d",
                 (int)status);
        check(status == QW_STATUS_OK && converted.size > 16u &&
                  ftyp_has_brand(converted.data, converted.size, "avif"),
              message);
        if (status == QW_STATUS_OK) {
            avif_bytes = (uint8_t *)malloc(converted.size);
            if (avif_bytes != NULL) {
                memcpy(avif_bytes, converted.data, converted.size);
                avif_size = converted.size;
            }
        }
        qw_sink_close(&sink);
    }
    qw_buffer_free(&converted);
    qw_buffer_init(&converted);
    status = qw_sink_memory(&converted, &sink);
    if (status == QW_STATUS_OK) {
        status = qw_convert_path(png_path, "heic", &convert_options, &sink,
                                 NULL);
        snprintf(message, sizeof(message), "provider transcode PNG->heic: %d",
                 (int)status);
        check(status == QW_STATUS_OK && converted.size > 16u &&
                  ftyp_has_brand(converted.data, converted.size, "heic"),
              message);
        if (status == QW_STATUS_OK) {
            heic_bytes = (uint8_t *)malloc(converted.size);
            if (heic_bytes != NULL) {
                memcpy(heic_bytes, converted.data, converted.size);
                heic_size = converted.size;
            }
        }
        qw_sink_close(&sink);
    }
    qw_buffer_free(&converted);
    if (avif_size > 0u) {
        memset(&avif_pixels, 0, sizeof(avif_pixels));
        status = qwimage_pixels_decode(avif_bytes, avif_size, &avif_pixels);
        check(status == QW_STATUS_OK && avif_pixels.width == 24u &&
                  avif_pixels.height == 16u && avif_pixels.size == png_pixels.size &&
                  memcmp(avif_pixels.pixels, png_pixels.pixels,
                         png_pixels.size) == 0,
              "provider transcode PNG->AVIF is lossless byte-exact");
        qwimage_pixels_release(&avif_pixels);
    }
    if (heic_size > 0u) {
        memset(&heic_pixels, 0, sizeof(heic_pixels));
        status = qwimage_pixels_decode(heic_bytes, heic_size, &heic_pixels);
        check(status == QW_STATUS_OK && heic_pixels.width == 24u &&
                  heic_pixels.height == 16u,
              "provider transcode PNG->HEIC decodes back");
        {
            uint32_t w = 24u;
            uint32_t h = 16u;
            size_t i;
            int worst = 0;
            size_t n = (size_t)w * h * 3u;
            for (i = 0u; i < n && status == QW_STATUS_OK; ++i) {
                int diff = (int)heic_pixels.pixels[i] -
                           (int)png_pixels.pixels[i];
                if (diff < 0) diff = -diff;
                if (diff > worst) worst = diff;
            }
            snprintf(message, sizeof(message),
                     "provider transcode PNG->HEIC max diff %d <= 64", worst);
            check(status == QW_STATUS_OK && worst <= 64, message);
        }
        qwimage_pixels_release(&heic_pixels);
    }
    qwimage_pixels_release(&png_pixels);
    free(png_bytes);
    free(avif_bytes);
    free(heic_bytes);
    /* Public decode budget and cancellation on a HEIC fixture. */
    {
        uint8_t *codec = NULL;
        size_t codec_size = 0u;
        QwImagePixels image;
        QwImagePixelsDecodeOptions options;
        QwStatus decode_status;
        if (read_file_into(QUIREWISE_IMAGE_HEIF_FORMAT_DIR,
                           "heic_intra_32x24.heic", &codec, &codec_size)) {
            qwimage_pixels_decode_options_init(&options);
            options.max_pixels = 10u;
            memset(&image, 0, sizeof(image));
            decode_status = qwimage_pixels_decode_ex(codec, codec_size, &image,
                                                     &options);
            check(decode_status == QW_STATUS_ERR_RESOURCE_LIMIT &&
                      image.pixels == NULL,
                  "HEIC decode respects the public pixel budget");
            qwimage_pixels_release(&image);
            qwimage_pixels_decode_options_init(&options);
            memset(&image, 0, sizeof(image));
            decode_status = qwimage_pixels_decode_frame(codec, codec_size, 1u,
                                                        &image);
            check(decode_status == QW_STATUS_ERR_INVALID_ARGUMENT &&
                      image.pixels == NULL,
                  "HEIC frame index outside 0..0 is INVALID_ARGUMENT");
            qwimage_pixels_release(&image);
            free(codec);
        }
    }
}

int main(void)
{
    QwError error;
    memset(&error, 0, sizeof(error));
    check(quirewise_image_register(&error) == QW_STATUS_OK,
          "provider registration");
    test_known_fixtures();
    test_orientation_fixtures();
    test_negative_fixtures();
    test_encode_roundtrip();
    test_orientation_write_roundtrip();
    test_provider_transcode_and_budget();
    qw_registry_clear();
    if (g_failures != 0) {
        printf("image_heif_integration_test: %d failure(s), %d checks\n",
               g_failures, g_checks);
        return 1;
    }
    printf("image_heif_integration_test: ok (%d checks)\n", g_checks);
    return 0;
}
