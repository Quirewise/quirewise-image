/*
 * M8-A2 configuration test: the runtime build capability surface, the Core
 * provider tables and disabled-format rejection must agree with the selected
 * Image profile in every build (Minimal, Basic, Standard, Professional, Full
 * and Custom).
 */

#include "quirewise/image/build.h"
#include "quirewise/image/adapter.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"
#include "image_registry.h"
#if QWIMAGE_CONFIG_SCAN_API
#include "quirewise/image/scan.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QWIMAGE_CONFIG_EXPECTED_PROFILE
#define QWIMAGE_CONFIG_EXPECTED_PROFILE "Full"
#endif
#ifndef QWIMAGE_CONFIG_EXPECTED_FORMATS
#define QWIMAGE_CONFIG_EXPECTED_FORMATS ""
#endif
#ifndef QWIMAGE_CONFIG_TEST_DATA_DIR
#define QWIMAGE_CONFIG_TEST_DATA_DIR ""
#endif

static int failures = 0;

#define CHECK(condition)                                                      \
    do {                                                                      \
        if (!(condition)) {                                                   \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,           \
                    #condition);                                              \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

static const char *const all_formats[] = {
    "png", "jpg", "bmp", "gif", "tiff", "webp", "jp2", "psd", "tga", "qoi",
    "ppm", "hdr", "sgi", "pcx", "dcm", "ico", "dds", "pfm", "ras", "wbmp",
    "xbm", "xpm", "pam", "pnm", "cur", "mng", "psb", "miff", "exr", "jng",
    "fits", "cal", "vicar", "dpx", "avs", "mtv", "dib", "palm", "xwd",
    "sixel", "imtxt", "viff", "otb", "mat", "ff", "dcx", "apng", "aai",
    "wpg", "xv", "cin", "ipl", "pgx", "pdb", "vips", "sf3", "art", "pict",
    "fl32", "avif", "heic", "jxl"};

static const char *const all_targets[] = {
    "png", "bmp", "tiff", "jpg", "webp", "tga", "qoi", "ppm", "gif", "hdr",
    "sgi", "pcx", "pam", "mtv", "avs", "dds", "ff", "aai", "ras", "miff",
    "avif", "heic"};

static int list_contains(const char *const *items, size_t count,
                         const char *value)
{
    size_t i;
    for (i = 0u; i < count; ++i) {
        if (strcmp(items[i], value) == 0) {
            return 1;
        }
    }
    return 0;
}

static int expected_from_macro(const char *id)
{
    const char *expected = QWIMAGE_CONFIG_EXPECTED_FORMATS;
    size_t id_len = strlen(id);
    const char *p = expected;
    while (*p != '\0') {
        const char *comma = strchr(p, ',');
        size_t len = comma != NULL ? (size_t)(comma - p) : strlen(p);
        if (len == id_len && strncmp(p, id, len) == 0) {
            return 1;
        }
        if (comma == NULL) {
            break;
        }
        p = comma + 1;
    }
    return 0;
}

static unsigned char *read_file(const char *name, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    unsigned char *data;
    if (QWIMAGE_CONFIG_TEST_DATA_DIR[0] == '\0' || name == NULL ||
        out_size == NULL) {
        return NULL;
    }
    snprintf(path, sizeof(path), "%s/%s", QWIMAGE_CONFIG_TEST_DATA_DIR, name);
    file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0L, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length <= 0) {
        fclose(file);
        return NULL;
    }
    if (fseek(file, 0L, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = (unsigned char *)malloc((size_t)length);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(data, 1u, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

static void check_fixture(const char *format, const char *name,
                          const char *extension_name)
{
    size_t size = 0u;
    unsigned char *data;
    QwImagePixels image;
    int expected = expected_from_macro(format);
    CHECK((qwimage_pixels_name_is_supported(extension_name) != 0) == expected);
    data = read_file(name, &size);
    if (data == NULL) {
        fprintf(stderr, "FAIL fixture unavailable: %s\n", name);
        ++failures;
        return;
    }
    memset(&image, 0, sizeof(image));
    if (expected) {
        CHECK(qwimage_pixels_probe(data, size) != 0);
        CHECK(qwimage_pixels_decode(data, size, &image) == QW_STATUS_OK);
        if (image.pixels != NULL) {
            qwimage_pixels_release(&image);
        }
    } else {
        CHECK(qwimage_pixels_probe(data, size) == 0);
        CHECK(qwimage_pixels_decode(data, size, &image) != QW_STATUS_OK);
        CHECK(image.pixels == NULL);
    }
    free(data);
}

int main(void)
{
    const QwProvider *provider;
    size_t count = 0u;
    size_t i;
    size_t expected_count = 0u;
    const char *const *provider_formats;
    const QwExtension *extensions;
    const QwMagic *magic;
    size_t extension_count = 0u;
    size_t magic_count = 0u;
    size_t target_count = 0u;

    CHECK(strcmp(qwimage_build_profile(),
                 QWIMAGE_CONFIG_EXPECTED_PROFILE) == 0);
#if QWIMAGE_CONFIG_SCAN_API
    CHECK(qwimage_scan_abi_version() == 1u);
#else
    CHECK(strcmp(QWIMAGE_CONFIG_EXPECTED_SCAN_BACKEND, "Vision") != 0);
#endif
    provider = quirewise_image_provider();
    CHECK(provider != NULL);
    if (provider == NULL) {
        return 1;
    }
    provider_formats = provider->formats;
    CHECK(provider->format_count == qwimage_build_format_count());
    CHECK(qwimage_build_format_count() == qwimage_registry_format_count());
    for (i = 0u; i < sizeof(all_formats) / sizeof(all_formats[0]); ++i) {
        int expected = expected_from_macro(all_formats[i]);
        if (expected) {
            ++expected_count;
        }
        CHECK((qwimage_build_format_enabled(all_formats[i]) != 0) == expected);
        CHECK(list_contains(provider_formats, provider->format_count,
                            all_formats[i]) == expected);
        CHECK(qwimage_build_format_enabled(all_formats[i]) ==
              qwimage_registry_format_is_readable(all_formats[i]));
    }
    CHECK(qwimage_build_format_count() == expected_count);
    for (i = 0u; i < qwimage_build_format_count(); ++i) {
        const char *format = qwimage_build_format_at(i);
        CHECK(format != NULL);
        if (format != NULL) {
            CHECK(qwimage_build_format_enabled(format) != 0);
            CHECK(list_contains(provider_formats, provider->format_count,
                                format) != 0);
        }
    }
    CHECK(qwimage_build_format_at(qwimage_build_format_count()) == NULL);
    CHECK(qwimage_build_target_at(qwimage_build_target_count()) == NULL);
    for (i = 0u; i < sizeof(all_targets) / sizeof(all_targets[0]); ++i) {
        int expected = expected_from_macro(all_targets[i]);
        if (expected) {
            ++target_count;
        }
    }
    CHECK(qwimage_build_target_count() == target_count);
    for (i = 0u; i < qwimage_build_target_count(); ++i) {
        const char *target = qwimage_build_target_at(i);
        CHECK(target != NULL);
        if (target != NULL) {
            CHECK(expected_from_macro(target) != 0);
        }
    }
    /* Extensions and magic rules may only mention enabled formats. */
    extensions = qwimage_registry_extensions(&extension_count);
    for (i = 0u; i < extension_count; ++i) {
        CHECK(extensions[i].format != NULL &&
              qwimage_build_format_enabled(extensions[i].format) != 0);
    }
    magic = qwimage_registry_magic(&magic_count);
    for (i = 0u; i < magic_count; ++i) {
        CHECK(magic[i].format != NULL &&
              qwimage_build_format_enabled(magic[i].format) != 0);
    }
    for (i = 0u; i < sizeof(all_formats) / sizeof(all_formats[0]); ++i) {
        QwImageFormatInfo info;
        int expected = expected_from_macro(all_formats[i]);
        qwimage_format_info_init(&info);
        CHECK((qwimage_format_info(all_formats[i], &info) ==
               QW_STATUS_OK) == expected);
        if (expected) {
            CHECK(strcmp(info.format, all_formats[i]) == 0);
            CHECK((info.flags & QWIMAGE_ADAPTER_PROBE) != 0u);
            CHECK((info.flags & QWIMAGE_ADAPTER_LIMITS) != 0u);
            CHECK(info.max_width ==
                  (uint64_t)QWIMAGE_PIXELS_MAX_DIMENSION);
            CHECK(info.max_height ==
                  (uint64_t)QWIMAGE_PIXELS_MAX_DIMENSION);
            CHECK(info.limits != NULL && info.limits[0] != '\0');
        }
    }
    {
        QwImageFormatInfo info;
        qwimage_format_info_init(&info);
        CHECK((qwimage_format_info_at(0u, &info) == QW_STATUS_OK) ==
              (qwimage_build_format_count() != 0u));
        if (qwimage_build_format_count() != 0u) {
            CHECK(strcmp(info.format, qwimage_build_format_at(0u)) == 0);
        }
    }
    check_fixture("png", "png_gray_alpha_24x16.png", "sheet.png");
    check_fixture("jpg", "jpeg_411_16x12.jpg", "photo.jpg");
    check_fixture("bmp", "bmp_rle4_8x2.bmp", "icon.bmp");
    check_fixture("gif", "gif_dispose_4x4.gif", "anim.gif");
    if (failures != 0) {
        fprintf(stderr, "build config test: %d failure(s)\n", failures);
        return 1;
    }
    printf("image build config ok: profile=%s formats=%zu targets=%zu\n",
           qwimage_build_profile(), qwimage_build_format_count(),
           qwimage_build_target_count());
    return 0;
}
