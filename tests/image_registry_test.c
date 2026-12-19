/*
 * Registry, layering and capability-alignment regression tests.
 *
 * Uses only public headers plus the private registry header (to check the
 * table invariants directly). Covers:
 *   - format/extension/magic/target/read-codec table consistency;
 *   - extension hints and name_is_supported alignment;
 *   - magic detection fixes (TGA no longer misdetected as CUR, CUR still
 *     detected, DCX/XWD/MAT/ImageMagick-TXT signatures);
 *   - one probe+decode sample for every registered read format;
 *   - provider registration for all 62 formats and 22 write targets;
 *   - negative paths: unregistered/probe-only formats stay unadvertised and
 *     fail explicitly instead of being counted as supported.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"

#include "image_registry.h"

#ifndef QUIREWISE_IMAGE_REGISTRY_DATA_DIR
#define QUIREWISE_IMAGE_REGISTRY_DATA_DIR "tests/data/formats"
#endif
#ifndef QUIREWISE_IMAGE_REGISTRY_WEBP_DIR
#define QUIREWISE_IMAGE_REGISTRY_WEBP_DIR "tests/data/webp"
#endif

static int failures;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, (msg));             \
            failures += 1;                                                     \
        }                                                                      \
    } while (0)

/* The bare-header TGA sample (2x2, 24-bit, top-left origin). */
static const uint8_t tga_2x2[30] = {
    0x00u, 0x00u, 0x02u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x02u, 0x00u, 0x02u, 0x00u, 0x18u, 0x20u,
    0x00u, 0x00u, 0xFFu, 0x00u, 0xFFu, 0x00u, 0xFFu, 0x00u, 0x00u, 0xFFu,
    0xFFu, 0xFFu};
static const uint8_t tga_2x2_expected[12] = {
    0xFFu, 0x00u, 0x00u, 0x00u, 0xFFu, 0x00u,
    0x00u, 0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu};

/* The QOI sample (2x2 RGB). */
static const uint8_t qoi_2x2[38] = {
    0x71u, 0x6Fu, 0x69u, 0x66u, 0x00u, 0x00u, 0x00u, 0x02u, 0x00u, 0x00u,
    0x00u, 0x02u, 0x03u, 0x00u, 0xFEu, 0xFFu, 0x00u, 0x00u, 0xFEu, 0x00u,
    0xFFu, 0x00u, 0xFEu, 0x00u, 0x00u, 0xFFu, 0xFEu, 0xFFu, 0xFFu, 0xFFu,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u};

/* The PPM sample (P6, 2x2). */
static const uint8_t ppm_2x2[23] = {
    0x50u, 0x36u, 0x0Au, 0x32u, 0x20u, 0x32u, 0x0Au, 0x32u, 0x35u, 0x35u,
    0x0Au, 0xFFu, 0x00u, 0x00u, 0x00u, 0xFFu, 0x00u, 0x00u, 0x00u, 0xFFu,
    0xFFu, 0xFFu, 0xFFu};

/* 1x1 opaque red RGBA PNG, used to build a PNG-entry CUR cursor. */
static const uint8_t tiny_png[70] = {
    0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u,
    0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u, 0x00u, 0x00u, 0x00u, 0x01u,
    0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu,
    0x15u, 0xC4u, 0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u,
    0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xCFu, 0xC0u, 0xF0u, 0x1Fu, 0x00u,
    0x05u, 0x00u, 0x01u, 0xFFu, 0x89u, 0x99u, 0x3Du, 0x1Du, 0x00u, 0x00u,
    0x00u, 0x00u, 0x49u, 0x45u, 0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u};

static uint8_t cur_png_entry[22 + sizeof(tiny_png)];

static void build_cur_png_entry(void)
{
    uint32_t size = (uint32_t)sizeof(tiny_png);
    cur_png_entry[0] = 0x00u;
    cur_png_entry[1] = 0x00u;
    cur_png_entry[2] = 0x02u; /* CUR */
    cur_png_entry[3] = 0x00u;
    cur_png_entry[4] = 0x01u; /* one entry */
    cur_png_entry[5] = 0x00u;
    cur_png_entry[6] = 0x01u; /* width 1 */
    cur_png_entry[7] = 0x01u; /* height 1 */
    cur_png_entry[8] = 0x00u; /* palette count */
    cur_png_entry[9] = 0x00u; /* reserved */
    cur_png_entry[10] = 0x00u; /* hotspot x */
    cur_png_entry[11] = 0x00u;
    cur_png_entry[12] = 0x00u; /* hotspot y */
    cur_png_entry[13] = 0x00u;
    cur_png_entry[14] = (uint8_t)(size & 0xFFu);
    cur_png_entry[15] = (uint8_t)((size >> 8) & 0xFFu);
    cur_png_entry[16] = (uint8_t)((size >> 16) & 0xFFu);
    cur_png_entry[17] = (uint8_t)((size >> 24) & 0xFFu);
    cur_png_entry[18] = 22u;
    cur_png_entry[19] = 0x00u;
    cur_png_entry[20] = 0x00u;
    cur_png_entry[21] = 0x00u;
    memcpy(cur_png_entry + 22, tiny_png, sizeof(tiny_png));
}

static uint8_t *read_file(const char *dir, const char *name, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *data;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    file = fopen(path, "rb");
    if (!file) {
        printf("registry test: cannot open %s\n", path);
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
    if (data && length > 0 && fread(data, 1u, (size_t)length, file) !=
                                  (size_t)length) {
        free(data);
        data = NULL;
    }
    fclose(file);
    if (data) {
        *out_size = (size_t)length;
    }
    return data;
}

static void test_registry_tables(void)
{
    const char *const *formats;
    const QwExtension *extensions;
    const QwMagic *magic;
    const char *const *targets;
    const QwImageReadCodec *codecs;
    size_t format_count;
    size_t extension_count;
    size_t magic_count;
    size_t target_count;
    size_t codec_count;
    size_t i;
    size_t j;
    size_t registered_codecs = 0u;
    size_t probe_only = 0u;
    size_t experimental = 0u;
    unsigned write_mask = 0u;

    formats = qwimage_registry_formats(&format_count);
    extensions = qwimage_registry_extensions(&extension_count);
    magic = qwimage_registry_magic(&magic_count);
    targets = qwimage_registry_targets(&target_count);
    codecs = qwimage_read_codecs(&codec_count);

    CHECK(formats != NULL && extensions != NULL && magic != NULL &&
              targets != NULL && codecs != NULL,
          "registry tables are non-NULL");
    CHECK(format_count == 62u && format_count == QWIMAGE_REGISTRY_FORMAT_COUNT &&
              format_count == qwimage_registry_format_count(),
          "registered format count is 62");
    CHECK(extension_count == QWIMAGE_REGISTRY_EXTENSION_COUNT,
          "extension table count matches header constant");
    CHECK(magic_count == QWIMAGE_REGISTRY_MAGIC_COUNT,
          "magic table count matches header constant");
    CHECK(target_count == 22u && target_count == QWIMAGE_REGISTRY_TARGET_COUNT,
          "write target count is 22");
    CHECK(codec_count == 63u, "read-codec table has 63 ordered entries");

    for (i = 0u; i < format_count; ++i) {
        const char *mime = qwimage_registry_mime(formats[i]);
        CHECK(formats[i] != NULL && formats[i][0] != '\0',
              "format id is non-empty");
        CHECK(mime != NULL && strcmp(mime, "application/octet-stream") != 0,
              "registered format has a MIME type");
        CHECK(qwimage_registry_format_is_readable(formats[i]),
              "registered format is readable");
        for (j = i + 1u; j < format_count; ++j) {
            CHECK(strcmp(formats[i], formats[j]) != 0,
                  "format ids are unique");
        }
    }
    CHECK(!qwimage_registry_format_is_readable("raw"),
          "raw is not advertised as readable");
    CHECK(!qwimage_registry_format_is_readable("xcf"),
          "xcf is not advertised as readable");
    CHECK(!qwimage_registry_format_is_readable("pic"),
          "pic is not advertised as readable");
    CHECK(!qwimage_registry_format_is_readable("icns"),
          "icns is not advertised as readable");
    CHECK(!qwimage_registry_format_is_readable("pcd"),
          "pcd is not advertised as readable");

    for (i = 0u; i < extension_count; ++i) {
        CHECK(extensions[i].extension != NULL &&
                  extensions[i].extension[0] == '.',
              "extension starts with a dot");
        CHECK(extensions[i].format != NULL &&
                  qwimage_registry_format_is_readable(extensions[i].format),
              "extension maps to a registered format");
        for (j = i + 1u; j < extension_count; ++j) {
            CHECK(strcmp(extensions[i].extension, extensions[j].extension) !=
                      0,
                  "extensions are unique");
        }
    }
    CHECK(!qwimage_registry_extension_is_supported("x.pic"),
          "unsupported extension (.pic) is not advertised");
    CHECK(!qwimage_registry_extension_is_supported("x.icns"),
          "unsupported extension (.icns) is not advertised");
    CHECK(!qwimage_registry_extension_is_supported("x.xcf"),
          "unsupported extension (.xcf) is not advertised");
    CHECK(!qwimage_registry_extension_is_supported("x.pcd"),
          "unsupported extension (.pcd) is not advertised");

    for (i = 0u; i < magic_count; ++i) {
        CHECK(magic[i].bytes != NULL && magic[i].length > 0u,
              "magic rule has bytes");
        CHECK(magic[i].format != NULL &&
                  qwimage_registry_format_is_readable(magic[i].format),
              "magic rule maps to a registered format");
        /* The provider descriptor contract caps magic confidence at 100. */
        CHECK(magic[i].confidence > 0 && magic[i].confidence <= 100,
              "magic confidence in provider-schema range 1..100");
        CHECK(magic[i].offset + magic[i].length <= 132u,
              "magic rule fits the Core prefix window");
        for (j = i + 1u; j < magic_count; ++j) {
            if (magic[i].offset == magic[j].offset &&
                magic[i].length == magic[j].length &&
                memcmp(magic[i].bytes, magic[j].bytes, magic[i].length) == 0) {
                CHECK(strcmp(magic[i].format, magic[j].format) == 0,
                      "duplicate magic rule agrees on format");
            }
        }
    }

    for (i = 0u; i < target_count; ++i) {
        int format = qwimage_registry_encode_format(targets[i]);
        CHECK(targets[i] != NULL && format != 0,
              "target maps to an encode format");
        CHECK(qwimage_registry_target_is_supported(targets[i]),
              "target is supported");
        CHECK((size_t)format >= 1u && (size_t)format <= 22u,
              "encode format enum in range");
        for (j = i + 1u; j < target_count; ++j) {
            CHECK(strcmp(targets[i], targets[j]) != 0,
                  "targets are unique");
        }
    }
    for (i = 1u; i <= 22u; ++i) {
        size_t matches = 0u;
        for (j = 0u; j < target_count; ++j) {
            if ((size_t)qwimage_registry_encode_format(targets[j]) == i) {
                ++matches;
            }
        }
        CHECK(matches == 1u, "each encode enum has exactly one target");
        write_mask |= 1u << (i - 1u);
    }
    CHECK(write_mask == 0x3FFFFFu, "all 22 encode enum values are covered");
    CHECK(qwimage_registry_encode_format("tif") == QWIMAGE_ENCODE_TIFF,
          "legacy target alias tif maps to TIFF");
    CHECK(qwimage_registry_encode_format("jpeg") == QWIMAGE_ENCODE_JPEG,
          "legacy target alias jpeg maps to JPEG");
    CHECK(qwimage_registry_encode_format("pnm") == QWIMAGE_ENCODE_PPM,
          "legacy target alias pnm maps to PPM");
    CHECK(qwimage_registry_encode_format("farbfeld") ==
              QWIMAGE_ENCODE_FARBFELD,
          "legacy target alias farbfeld maps to farbfeld");
    CHECK(qwimage_registry_encode_format("sun") == QWIMAGE_ENCODE_RAS,
          "legacy target alias sun maps to RAS");
    CHECK(qwimage_registry_encode_format("avif") == QWIMAGE_ENCODE_AVIF,
          "HEIF target avif maps to QWIMAGE_ENCODE_AVIF");
    CHECK(qwimage_registry_encode_format("heic") == QWIMAGE_ENCODE_HEIC,
          "HEIF target heic maps to QWIMAGE_ENCODE_HEIC");
    CHECK(qwimage_registry_encode_format("jxl") == 0,
          "unsupported target jxl maps to 0");
    CHECK(!qwimage_registry_target_is_supported("raw"),
          "raw is not a write target");

    CHECK(strcmp(codecs[0].format, "png") == 0,
          "read-codec table starts with png");
    CHECK(strcmp(codecs[codec_count - 1u].format, "jpg") == 0,
          "read-codec table ends with the JPEG fallback");
    for (i = 0u; i < codec_count; ++i) {
        CHECK(codecs[i].format != NULL && codecs[i].probe != NULL &&
                  codecs[i].decode != NULL,
              "read-codec entry is complete");
        if ((codecs[i].flags & QWIMAGE_CODEC_REGISTERED) != 0u) {
            ++registered_codecs;
            CHECK((codecs[i].flags & (QWIMAGE_CODEC_PROBE_ONLY |
                                      QWIMAGE_CODEC_EXPERIMENTAL)) == 0u,
                  "registered codec has no experimental/probe-only flag");
            for (j = 0u; j < codec_count; ++j) {
                if (j != i &&
                    strcmp(codecs[j].format, codecs[i].format) == 0) {
                    CHECK(0, "registered codec format is unique");
                }
            }
        } else if ((codecs[i].flags & QWIMAGE_CODEC_PROBE_ONLY) != 0u) {
            ++probe_only;
        } else if ((codecs[i].flags & QWIMAGE_CODEC_EXPERIMENTAL) != 0u) {
            ++experimental;
        } else {
            CHECK(0, "unclassified read-codec entry");
        }
    }
    CHECK(registered_codecs == 60u,
          "60 registered codec entries cover 62 formats (pnm entry covers ppm/pam)");
    CHECK(probe_only == 1u, "exactly one probe-only entry (raw)");
    CHECK(experimental == 2u, "exactly two experimental entries (xcf, pic)");
    for (i = 0u; i < format_count; ++i) {
        int covered = (strcmp(formats[i], "ppm") == 0 ||
                       strcmp(formats[i], "pam") == 0);
        for (j = 0u; j < codec_count && !covered; ++j) {
            if ((codecs[j].flags & QWIMAGE_CODEC_REGISTERED) != 0u &&
                strcmp(codecs[j].format, formats[i]) == 0) {
                covered = 1;
            }
        }
        CHECK(covered, "every registered format has a decode codec entry");
    }
}

typedef struct QwProbeCase {
    const char *format;
    int dir_kind; /* 0 = formats, 1 = webp */
    const char *file;
    const uint8_t *bytes;
    size_t size;
} QwProbeCase;

static void test_probe_and_decode_cases(void)
{
    static const QwProbeCase cases[] = {
        {"png", 0, "png_rgb16_24x16.png", NULL, 0},
        {"jpg", 0, "cmyk_32x24.jpg", NULL, 0},
        {"bmp", 0, "bmp_rle8_16x12.bmp", NULL, 0},
        {"tiff", 0, "tiff_multipage_24x16.tif", NULL, 0},
        {"gif", 0, "gif_frames_16x12.gif", NULL, 0},
        {"webp", 1, "rgb_u1.webp", NULL, 0},
        {"jp2", 0, "sample32x24.jp2", NULL, 0},
        {"psd", 0, "psd-layered.psd", NULL, 0},
        {"tga", 2, NULL, tga_2x2, sizeof(tga_2x2)},
        {"qoi", 2, NULL, qoi_2x2, sizeof(qoi_2x2)},
        {"ppm", 2, NULL, ppm_2x2, sizeof(ppm_2x2)},
        {"hdr", 0, "hdr_rle_24x16.hdr", NULL, 0},
        {"sgi", 0, "sgi_rgba_24x16.sgi", NULL, 0},
        {"pcx", 0, "pcx_1bit_24x16.pcx", NULL, 0},
        {"dcm", 0, "dcm_2frame_native_24x16.dcm", NULL, 0},
        {"ico", 0, "ico_png_entry_16x16.ico", NULL, 0},
        {"dds", 0, "sample32x24.dds", NULL, 0},
        {"pfm", 0, "sample32x24.pfm", NULL, 0},
        {"ras", 0, "sample32x24.ras", NULL, 0},
        {"wbmp", 0, "sample32x24.wbmp", NULL, 0},
        {"xbm", 0, "sample32x24.xbm", NULL, 0},
        {"xpm", 0, "sample32x24.xpm", NULL, 0},
        {"pam", 0, "sample32x24.pam", NULL, 0},
        {"pnm", 0, "sample32x24.pnm", NULL, 0},
        {"cur", 2, NULL, cur_png_entry, sizeof(cur_png_entry)},
        {"mng", 0, "sample32x24.mng", NULL, 0},
        {"psb", 0, "psb16_16x16.psb", NULL, 0},
        {"miff", 0, "miff_bzip_24x16.miff", NULL, 0},
        {"exr", 0, "exr_b44_24x16.exr", NULL, 0},
        {"jng", 0, "jng_rgb_8x6.jng", NULL, 0},
        {"fits", 0, "fits_16bit_8x6.fits", NULL, 0},
        {"cal", 0, "cals_64x48.cal", NULL, 0},
        {"vicar", 0, "vicar_16x12.vic", NULL, 0},
        {"dpx", 0, "dpx_8bit_16x12.dpx", NULL, 0},
        {"avs", 0, "avs_8x6.avs", NULL, 0},
        {"mtv", 0, "mtv_8x6.mtv", NULL, 0},
        {"dib", 0, "dib_24bit_8x6.dib", NULL, 0},
        {"palm", 0, "palm_8x6.palm", NULL, 0},
        {"xwd", 0, "xwd_8bit_8x6.xwd", NULL, 0},
        {"sixel", 0, "sixel_16x12.sixel", NULL, 0},
        {"imtxt", 0, "txt_8bit_5x4.imtxt", NULL, 0},
        {"viff", 0, "viff_rgb_24x16.viff", NULL, 0},
        {"otb", 0, "otb_bilevel_16x8.otb", NULL, 0},
        {"mat", 0, "mat_rgb_24x16.mat", NULL, 0},
        {"ff", 0, "farbfeld_rgba16_24x16.ff", NULL, 0},
        {"dcx", 0, "dcx_2page_8x4.dcx", NULL, 0},
        {"apng", 0, "apng_3frame_16x8.apng", NULL, 0},
        {"aai", 0, "aai_rgb_24x16.aai", NULL, 0},
        {"wpg", 0, "wpg_rgb_24x16.wpg", NULL, 0},
        {"xv", 0, "xv_rgb_24x16.xv", NULL, 0},
        {"cin", 0, "cineon_10bit_8x4.cin", NULL, 0},
        {"ipl", 0, "ipl_16x12.ipl", NULL, 0},
        {"pgx", 0, "pgx_gray_24x16.pgx", NULL, 0},
        {"pdb", 0, "pdb_8x4.pdb", NULL, 0},
        {"vips", 0, "vips_gray_24x16.vips", NULL, 0},
        {"sf3", 0, "sf3_rgb16_24x16.sf3", NULL, 0},
        {"art", 0, "art_mono_24x16.art", NULL, 0},
        {"pict", 0, "pict_rgb_24x16.pict", NULL, 0},
        {"fl32", 0, "fl32_rgb_24x16.fl32", NULL, 0},
        {"avif", 0, "avif_plain_32x24.avif", NULL, 0},
        {"heic", 0, "heic_intra_32x24.heic", NULL, 0},
        {"jxl", 0, "jxl_lossless_32x24.jxl", NULL, 0}};
    size_t i;

    CHECK(sizeof(cases) / sizeof(cases[0]) == 62u,
          "probe/decode case table covers all 62 formats");
    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        uint8_t *owned = NULL;
        const uint8_t *data;
        size_t size = 0u;
        QwImagePixels image;
        QwStatus status;
        char message[128];

        if (cases[i].dir_kind == 2) {
            data = cases[i].bytes;
            size = cases[i].size;
        } else {
            owned = read_file(cases[i].dir_kind == 1
                                  ? QUIREWISE_IMAGE_REGISTRY_WEBP_DIR
                                  : QUIREWISE_IMAGE_REGISTRY_DATA_DIR,
                              cases[i].file, &size);
            CHECK(owned != NULL, "fixture readable");
            if (owned == NULL) {
                continue;
            }
            data = owned;
        }
        snprintf(message, sizeof(message), "probe recognises %s",
                 cases[i].format);
        CHECK(qwimage_pixels_probe(data, size) == 1, message);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(data, size, &image);
        snprintf(message, sizeof(message), "decode succeeds for %s",
                 cases[i].format);
        CHECK(status == QW_STATUS_OK, message);
        if (status == QW_STATUS_OK) {
            snprintf(message, sizeof(message),
                     "decoded %s has pixels and dimensions",
                     cases[i].format);
            CHECK(image.pixels != NULL && image.width > 0u &&
                      image.height > 0u &&
                      image.size == image.stride * image.height,
                  message);
            if (strcmp(cases[i].format, "tga") == 0) {
                CHECK(image.format == QWIMAGE_PIXEL_RGB24 &&
                          image.size == 12u &&
                          memcmp(image.pixels, tga_2x2_expected, 12u) == 0,
                      "TGA decodes to the expected 2x2 BGR->RGB pixels");
            }
            if (strcmp(cases[i].format, "cur") == 0) {
                CHECK(image.width == 1u && image.height == 1u &&
                          image.format == QWIMAGE_PIXEL_RGBA32 &&
                          image.size == 4u && image.pixels[0] == 255u &&
                          image.pixels[1] == 0u && image.pixels[2] == 0u &&
                          image.pixels[3] == 255u,
                      "PNG-entry CUR decodes to 1x1 RGBA32");
            }
        }
        qwimage_pixels_release(&image);
        free(owned);
    }
    CHECK(qwimage_pixels_probe(NULL, 0u) == 0, "probe rejects NULL");
    CHECK(qwimage_pixels_probe(ppm_2x2, 0u) == 0, "probe rejects empty");
}

static void test_magic_and_name_hints(void)
{
    char detected[64];
    QwStatus status;
    uint8_t raw_like[80];
    QwImagePixels image;

    status = qw_registry_detect_bytes(tga_2x2, sizeof(tga_2x2), detected,
                                      sizeof(detected));
    CHECK(status == QW_STATUS_OK && strcmp(detected, "tga") == 0,
          "bare truecolor TGA header is detected as tga, not cur");

    status = qw_registry_detect_bytes(cur_png_entry, sizeof(cur_png_entry),
                                      detected, sizeof(detected));
    CHECK(status == QW_STATUS_OK && strcmp(detected, "cur") == 0,
          "PNG-entry CUR is detected as cur");

    status = qw_registry_detect_bytes(ppm_2x2, sizeof(ppm_2x2), detected,
                                      sizeof(detected));
    CHECK(status == QW_STATUS_OK && strcmp(detected, "pnm") == 0,
          "P6 PPM is detected as pnm");

    status = qw_registry_detect_bytes(qoi_2x2, sizeof(qoi_2x2), detected,
                                      sizeof(detected));
    CHECK(status == QW_STATUS_OK && strcmp(detected, "qoi") == 0,
          "QOI signature is detected");

    {
        static const char *const files[] = {
            "dcx_2page_8x4.dcx", "xwd_8bit_8x6.xwd", "mat_rgb_24x16.mat",
            "txt_8bit_5x4.imtxt", "png_rgb16_24x16.png", "cmyk_32x24.jpg",
            "sample32x24.jp2", "tiff_multipage_24x16.tif", "gif_frames_16x12.gif",
            "heic_intra_32x24.heic", "avif_plain_32x24.avif",
            "jxl_lossless_32x24.jxl"};
        static const char *const expected[] = {
            "dcx", "xwd", "mat", "imtxt", "png", "jpg", "jp2", "tiff", "gif",
            "heic", "avif", "jxl"};
        size_t i;
        for (i = 0u; i < sizeof(files) / sizeof(files[0]); ++i) {
            size_t size = 0u;
            uint8_t *data = read_file(QUIREWISE_IMAGE_REGISTRY_DATA_DIR,
                                      files[i], &size);
            CHECK(data != NULL, "magic fixture readable");
            if (data == NULL) {
                continue;
            }
            status = qw_registry_detect_bytes(data, size, detected,
                                              sizeof(detected));
            CHECK(status == QW_STATUS_OK &&
                      strcmp(detected, expected[i]) == 0,
                  "fixture magic detection matches expected format");
            free(data);
        }
    }

    {
        static const struct {
            const char *path;
            const char *format;
        } extensions[] = {
            {"a/photo.TGA", "tga"},        {"a/cursor.cur", "cur"},
            {"a/x.xwd", "xwd"},            {"a/x.mat", "mat"},
            {"a/x.imtxt", "imtxt"},        {"a/x.sixel", "sixel"},
            {"a/x.viff", "viff"},          {"a/x.otb", "otb"},
            {"a/x.avs", "avs"},            {"a/x.mtv", "mtv"},
            {"a/x.j2c", "jp2"},            {"a/x.dicom", "dcm"},
            {"a/x.farbfeld", "ff"},        {"a/x.apng", "apng"},
            {"a/x.pnm", "pnm"},            {"a/x.pam", "pam"},
            {"a/x.webp", "webp"},          {"a/x.jpeg", "jpg"}};
        size_t i;
        for (i = 0u; i < sizeof(extensions) / sizeof(extensions[0]); ++i) {
            status = qw_registry_format_from_extension(extensions[i].path,
                                                       detected,
                                                       sizeof(detected));
            CHECK(status == QW_STATUS_OK &&
                      strcmp(detected, extensions[i].format) == 0,
                  "extension hint maps to the registered format");
            CHECK(qwimage_pixels_name_is_supported(extensions[i].path) == 1,
                  "name_is_supported agrees with registered extension");
        }
        CHECK(qwimage_pixels_name_is_supported("a/x.pic") == 0,
              "name_is_supported rejects unregistered .pic");
        CHECK(qwimage_pixels_name_is_supported("a/x.icns") == 0,
              "name_is_supported rejects unwired .icns");
        CHECK(qwimage_pixels_name_is_supported("a/x.xcf") == 0,
              "name_is_supported rejects unregistered .xcf");
        CHECK(qwimage_pixels_name_is_supported("a/x.pcd") == 0,
              "name_is_supported rejects removed .pcd placeholder");
        CHECK(qwimage_pixels_name_is_supported("a/x.unknown") == 0,
              "name_is_supported rejects unknown extension");
        CHECK(qwimage_pixels_name_is_supported("noextension") == 0,
              "name_is_supported rejects names without extension");
        CHECK(qwimage_pixels_name_is_supported(NULL) == 0,
              "name_is_supported rejects NULL");
    }

    /* RAW is recognised for diagnostics but is not a supported format: probe
     * must not accept it and decode must fail explicitly, not report success. */
    memset(raw_like, 0, sizeof(raw_like));
    memcpy(raw_like, "FUJIFILMCCD-RAW", 15u);
    CHECK(qwimage_pixels_probe(raw_like, sizeof(raw_like)) == 0,
          "probe does not count probe-only RAW as supported");
    memset(&image, 0, sizeof(image));
    CHECK(qwimage_pixels_decode(raw_like, sizeof(raw_like), &image) ==
              QW_STATUS_ERR_UNSUPPORTED,
          "probe-only RAW decode reports UNSUPPORTED");
    CHECK(image.pixels == NULL && image.size == 0u,
          "probe-only RAW failure leaves output zeroed");

    /* PCD was a pure placeholder and was removed: it is neither registered
     * nor decodable. */
    CHECK(qwimage_pixels_decode("PCD!", 4u, &image) ==
              QW_STATUS_ERR_UNSUPPORTED,
          "removed PCD placeholder has no decoder");
    CHECK(qwimage_pixels_decode("garbage-bytes", 13u, &image) ==
              QW_STATUS_ERR_UNSUPPORTED,
          "garbage decode reports UNSUPPORTED");
    CHECK(image.pixels == NULL && image.size == 0u,
          "garbage failure leaves output zeroed");
}

static void test_provider_binding(void)
{
    static const struct {
        const char *name;
        const uint8_t *bytes;
        size_t size;
        const char *format;
        const char *mime;
        uint32_t width;
        uint32_t height;
    } read_cases[] = {
        {"tga", tga_2x2, sizeof(tga_2x2), "tga", "image/x-tga", 2u, 2u},
        {"cur", cur_png_entry, sizeof(cur_png_entry), "cur", "image/x-icon",
         1u, 1u}};
    const char *const *formats;
    const char *const *targets;
    const QwProvider *provider;
    size_t format_count;
    size_t target_count;
    size_t i;

    provider = quirewise_image_provider();
    CHECK(provider != NULL && strcmp(provider->id, "image") == 0,
          "provider descriptor id is image");
    CHECK(provider->format_count == 62u &&
              provider->format_count == QWIMAGE_REGISTRY_FORMAT_COUNT,
          "provider advertises 62 formats");
    CHECK(provider->extension_count == QWIMAGE_REGISTRY_EXTENSION_COUNT,
          "provider advertises the registry extension table");
    CHECK(provider->magic_count == QWIMAGE_REGISTRY_MAGIC_COUNT,
          "provider advertises the registry magic table");
    CHECK(provider->read.run != NULL, "provider has a read verb");

    formats = qwimage_registry_formats(&format_count);
    for (i = 0u; i < format_count; ++i) {
        const QwProvider *reader =
            qw_registry_find_reader_for_format(formats[i]);
        CHECK(reader != NULL && strcmp(reader->id, "image") == 0,
              "registry routes every readable format to image");
    }
    targets = qwimage_registry_targets(&target_count);
    for (i = 0u; i < target_count; ++i) {
        const QwProvider *writer =
            qw_registry_find_writer_for_target(targets[i]);
        CHECK(writer != NULL && strncmp(writer->id, "image", 5) == 0,
              "registry routes every write target to the image writer");
    }
    CHECK(qw_registry_find_reader_for_format("raw") == NULL,
          "probe-only RAW is not dispatchable through the provider");
    CHECK(qw_registry_find_reader_for_format("xcf") == NULL,
          "experimental XCF is not dispatchable through the provider");
    CHECK(qw_registry_find_reader_for_format("icns") == NULL,
          "unwired ICNS is not dispatchable through the provider");
    CHECK(qw_registry_find_reader_for_format("pcd") == NULL,
          "removed PCD is not dispatchable through the provider");
    CHECK(qw_registry_find_writer_for_target("avif") != NULL,
          "avif is dispatchable through the image writer");
    CHECK(qw_registry_find_writer_for_target("heic") != NULL,
          "heic is dispatchable through the image writer");
    CHECK(qw_registry_find_writer_for_target("jxl") == NULL,
          "unsupported target jxl is not dispatchable");

    for (i = 0u; i < sizeof(read_cases) / sizeof(read_cases[0]); ++i) {
        QwSource source;
        QwReadOptions options;
        QwDocument *document = NULL;
        const QwFixedView *fixed;
        QwStatus status;

        CHECK(qw_source_memory(read_cases[i].bytes, read_cases[i].size,
                               &source) == QW_STATUS_OK,
              "memory source creation");
        qw_read_options_init(&options);
        status = qw_read(&source, &options, &document, NULL);
        CHECK(status == QW_STATUS_OK && document != NULL,
              "provider read succeeds without a format hint");
        if (status == QW_STATUS_OK && document != NULL) {
            fixed = qw_document_fixed(document);
            CHECK(fixed != NULL && fixed->page_count == 1u &&
                      fixed->pages[0].block_count == 1u &&
                      fixed->pages[0].blocks[0].kind == QW_FIXED_IMAGE,
                  "read produces one Fixed image block");
            if (fixed != NULL && fixed->page_count == 1u &&
                fixed->pages[0].block_count == 1u) {
                const QwFixedBlock *block = &fixed->pages[0].blocks[0];
                CHECK(block->image.media_type != NULL &&
                          strcmp(block->image.media_type,
                                 read_cases[i].mime) == 0,
                      "media type follows the detected format");
                CHECK(block->image.pixel_width == read_cases[i].width &&
                          block->image.pixel_height == read_cases[i].height,
                      "detected format dimensions match");
            }
            qw_document_free(document);
        }
        qw_source_close(&source);
    }

    /* Unknown bytes with no hint must fail, not be accepted as an image. */
    {
        static const uint8_t garbage[24] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
                                            8u, 9u, 10u, 11u, 12u, 13u, 14u,
                                            15u, 16u, 17u, 18u, 19u, 20u,
                                            21u, 22u, 23u};
        QwSource source;
        QwReadOptions options;
        QwDocument *document = NULL;
        CHECK(qw_source_memory(garbage, sizeof(garbage), &source) ==
                  QW_STATUS_OK,
              "garbage memory source created");
        qw_read_options_init(&options);
        CHECK(qw_read(&source, &options, &document, NULL) != QW_STATUS_OK,
              "provider read rejects unrecognised bytes");
        CHECK(document == NULL, "failed read leaves no document");
        qw_source_close(&source);
    }

    /* RAW is not provider-readable even with an explicit hint. */
    {
        uint8_t raw_like[80];
        QwSource source;
        QwReadOptions options;
        QwDocument *document = NULL;
        memset(raw_like, 0, sizeof(raw_like));
        memcpy(raw_like, "FUJIFILMCCD-RAW", 15u);
        CHECK(qw_source_memory(raw_like, sizeof(raw_like), &source) ==
                  QW_STATUS_OK,
              "RAW memory source created");
        qw_read_options_init(&options);
        options.format_hint = "raw";
        CHECK(qw_read(&source, &options, &document, NULL) != QW_STATUS_OK,
              "provider read rejects probe-only RAW");
        qw_source_close(&source);
    }

}

int main(void)
{
    QwError error;
    memset(&error, 0, sizeof(error));
    if (quirewise_image_register(&error) != QW_STATUS_OK) {
        puts("image_registry_test: cannot register provider");
        return 1;
    }
    build_cur_png_entry();
    test_registry_tables();
    test_probe_and_decode_cases();
    test_magic_and_name_hints();
    test_provider_binding();
    qw_registry_clear();
    if (failures != 0) {
        printf("image_registry_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("image_registry_test: ok");
    return 0;
}
