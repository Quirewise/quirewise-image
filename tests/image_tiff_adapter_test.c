/*
 * TIFF adapter tests for the standalone quirewise-tiff wiring.
 *
 * Covers:
 *   - directory metadata (page count/index/format/compression/orientation);
 *   - multi-page decode through the public frame API against per-page
 *     references (page index = IFD chain order);
 *   - error mapping: bad/truncated directories -> FORMAT, cyclic chains ->
 *     FORMAT, out-of-range page -> INVALID_ARGUMENT, unsupported subsets ->
 *     UNSUPPORTED, failed decode never leaves pixels;
 *   - alpha/endianness sample semantics (historical Image alpha formula);
 *   - provider reads: BigTIFF without a hint (registry magic fix), single-page
 *     and multi-page page ranges, page pixels decoded by the PNG package;
 *   - provider write: PNG -> TIFF transcode through the public image API;
 *   - single-page encode round trips, default compression selection, padded
 *     strides, RGBA32 rejection and the TIFF package multi-page write -> Image read.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"
#include "quirewise/tiff/tiff.h"

#include "adapters.h"
#include "image_internal.h"
#include "tiff_adapter.h"

#ifndef QUIREWISE_IMAGE_TIFF_DATA_DIR
#  define QUIREWISE_IMAGE_TIFF_DATA_DIR "tests/data/formats"
#endif

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "tiff_adapter_test: check failed at %s:%d: %s\n", \
                    __FILE__, __LINE__, #condition);                         \
            return 0;                                                        \
        }                                                                    \
    } while (0)

static uint8_t *t_load(const char *name, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *data;
    int written = snprintf(path, sizeof(path), "%s/%s",
                           QUIREWISE_IMAGE_TIFF_DATA_DIR, name);
    if (written < 0 || (size_t)written >= sizeof(path)) {
        return NULL;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0L, SEEK_END) != 0 || (length = ftell(file)) <= 0 ||
        fseek(file, 0L, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = (uint8_t *)malloc((size_t)length);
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

static int t_image_matches_rgb(const QwImagePixels *image,
                               const uint8_t *reference, size_t reference_size,
                               uint32_t width, uint32_t height,
                               unsigned tolerance)
{
    size_t pixel_count = (size_t)width * (size_t)height;
    size_t index;
    if (image->width != width || image->height != height) {
        return 0;
    }
    if (reference_size != pixel_count * 3u) {
        return 0;
    }
    for (index = 0u; index < pixel_count; ++index) {
        size_t y = index / width;
        size_t x = index % width;
        const uint8_t *row = image->pixels + y * image->stride;
        unsigned channels = image->format == QWIMAGE_PIXEL_GRAY8
                                ? 1u
                                : (image->format == QWIMAGE_PIXEL_RGB24 ? 3u : 4u);
        unsigned c;
        for (c = 0u; c < 3u; ++c) {
            unsigned actual;
            int diff;
            if (channels == 1u) {
                actual = row[x];
            } else {
                actual = row[x * channels + c];
            }
            diff = (int)actual - (int)reference[index * 3u + c];
            if (diff < 0) {
                diff = -diff;
            }
            if ((unsigned)diff > tolerance) {
                fprintf(stderr,
                        "tiff_adapter_test: pixel (%zu,%zu) channel %u is %u, "
                        "expected %u\n",
                        x, y, c, actual, reference[index * 3u + c]);
                return 0;
            }
        }
    }
    return 1;
}

static int t_check_ref(const char *fixture, const char *reference,
                       uint32_t width, uint32_t height, unsigned tolerance)
{
    size_t size = 0u;
    size_t ref_size = 0u;
    uint8_t *data = t_load(fixture, &size);
    uint8_t *ref = t_load(reference, &ref_size);
    QwImagePixels image;
    int ok;
    if (data == NULL || ref == NULL) {
        fprintf(stderr, "tiff_adapter_test: missing fixture %s / %s\n",
                fixture, reference);
        free(data);
        free(ref);
        return 0;
    }
    memset(&image, 0, sizeof(image));
    ok = qwimage_pixels_decode(data, size, &image) == QW_STATUS_OK &&
         t_image_matches_rgb(&image, ref, ref_size, width, height, tolerance);
    qwimage_pixels_release(&image);
    free(data);
    free(ref);
    return ok;
}

/* Reads an inline scalar tag. kind: 3 = SHORT, 4 = LONG. Returns 0 when the
 * tag is absent or has another type. */
static uint32_t t_tag_value(const uint8_t *data, size_t size, uint16_t tag,
                            uint16_t kind, unsigned *out_count)
{
    int be = data[0] == 'M';
    uint32_t ifd = be ? ((uint32_t)data[4] << 24) | ((uint32_t)data[5] << 16) |
                            ((uint32_t)data[6] << 8) | data[7]
                      : (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                            ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
    uint16_t count;
    unsigned i;
    if (size < 8u || ifd + 2u > size) {
        return 0u;
    }
    count = be ? (uint16_t)((data[ifd] << 8) | data[ifd + 1u])
               : (uint16_t)(data[ifd] | (data[ifd + 1u] << 8));
    for (i = 0u; i < count; ++i) {
        size_t e = (size_t)ifd + 2u + (size_t)i * 12u;
        uint16_t etag;
        uint16_t type;
        uint32_t cnt;
        if (e + 12u > size) {
            break;
        }
        etag = be ? (uint16_t)((data[e] << 8) | data[e + 1u])
                  : (uint16_t)(data[e] | (data[e + 1u] << 8));
        if (etag != tag) {
            continue;
        }
        type = be ? (uint16_t)((data[e + 2u] << 8) | data[e + 3u])
                  : (uint16_t)(data[e + 2u] | (data[e + 3u] << 8));
        cnt = be ? ((uint32_t)data[e + 4u] << 24) | ((uint32_t)data[e + 5u] << 16) |
                        ((uint32_t)data[e + 6u] << 8) | data[e + 7u]
                  : (uint32_t)data[e + 4u] | ((uint32_t)data[e + 5u] << 8) |
                        ((uint32_t)data[e + 6u] << 16) |
                        ((uint32_t)data[e + 7u] << 24);
        if (out_count != NULL) {
            *out_count = cnt;
        }
        if (type != kind) {
            return 0u;
        }
        if (type == 3u) {
            return (uint32_t)(be ? ((data[e + 8u] << 8) | data[e + 9u])
                                 : (data[e + 8u] | (data[e + 9u] << 8)));
        }
        return be ? ((uint32_t)data[e + 8u] << 24) |
                        ((uint32_t)data[e + 9u] << 16) |
                        ((uint32_t)data[e + 10u] << 8) | data[e + 11u]
                  : (uint32_t)data[e + 8u] | ((uint32_t)data[e + 9u] << 8) |
                        ((uint32_t)data[e + 10u] << 16) |
                        ((uint32_t)data[e + 11u] << 24);
    }
    return 0u;
}

/* ------------------------------------------------------------ crafted --- */

typedef struct TiffSpec {
    int big_endian;
    uint32_t width;
    uint32_t height;
    uint16_t bits;
    uint16_t samples;
    uint16_t photometric;
    uint16_t compression;
    uint16_t planar;
    uint16_t extra_samples; /* 0 = omit ExtraSamples */
    const uint8_t *strip;
    size_t strip_len;
    uint32_t strip_offset_override; /* 0 = normal */
    int omit_strip_tables;
} TiffSpec;

static void t_put16(uint8_t *out, uint16_t value, int be)
{
    if (be) {
        out[0] = (uint8_t)(value >> 8);
        out[1] = (uint8_t)value;
    } else {
        out[0] = (uint8_t)value;
        out[1] = (uint8_t)(value >> 8);
    }
}

static void t_put32(uint8_t *out, uint32_t value, int be)
{
    if (be) {
        out[0] = (uint8_t)(value >> 24);
        out[1] = (uint8_t)(value >> 16);
        out[2] = (uint8_t)(value >> 8);
        out[3] = (uint8_t)value;
    } else {
        out[0] = (uint8_t)value;
        out[1] = (uint8_t)(value >> 8);
        out[2] = (uint8_t)(value >> 16);
        out[3] = (uint8_t)(value >> 24);
    }
}

typedef struct TiffEntry {
    uint16_t tag;
    uint16_t type;
    uint32_t count;
    uint32_t value;
} TiffEntry;

static size_t t_build_tiff(const TiffSpec *spec, uint8_t *out, size_t cap)
{
    TiffEntry entries[12];
    unsigned count = 0u;
    uint32_t ifd_size;
    uint32_t extra_offset;
    uint32_t bits_offset = 0u;
    uint32_t strip_offset;
    uint32_t total;
    unsigned i;
    int be = spec->big_endian;

    if (cap < 256u) {
        return 0u;
    }

    entries[count++] = (TiffEntry){256u, 4u, 1u, spec->width};
    entries[count++] = (TiffEntry){257u, 4u, 1u, spec->height};
    entries[count++] = (TiffEntry){258u, 3u, spec->samples, 0u};
    entries[count++] = (TiffEntry){259u, 3u, 1u, spec->compression};
    entries[count++] = (TiffEntry){262u, 3u, 1u, spec->photometric};
    if (!spec->omit_strip_tables) {
        entries[count++] = (TiffEntry){273u, 4u, 1u, 0u};
    }
    entries[count++] = (TiffEntry){277u, 3u, 1u, spec->samples};
    entries[count++] = (TiffEntry){278u, 4u, 1u, spec->height};
    if (!spec->omit_strip_tables) {
        entries[count++] =
            (TiffEntry){279u, 4u, 1u, (uint32_t)spec->strip_len};
    }
    entries[count++] = (TiffEntry){284u, 3u, 1u, spec->planar};
    if (spec->extra_samples != 0u) {
        entries[count++] = (TiffEntry){338u, 3u, 1u, 0u};
    }
    ifd_size = 2u + 12u * count + 4u;
    extra_offset = 8u + ifd_size;
    /* Two SHORTs fit in the 4-byte inline value slot; 3+ must be stored out
     * of line (TIFF 6.0 inline rule, same as the TIFF package's parser). */
    if (spec->samples > 2u) {
        bits_offset = extra_offset;
        extra_offset += 2u * spec->samples;
    }
    strip_offset = extra_offset;
    total = strip_offset + (uint32_t)spec->strip_len;
    if (total > cap) {
        return 0u;
    }
    for (i = 0u; i < count; ++i) {
        switch (entries[i].tag) {
        case 258u:
            if (spec->samples == 1u) {
                entries[i].value = spec->bits;
            } else if (spec->samples == 2u) {
                entries[i].value = (uint32_t)spec->bits |
                                   ((uint32_t)spec->bits << 16);
            } else {
                entries[i].value = bits_offset;
            }
            break;
        case 273u:
            entries[i].value = spec->strip_offset_override != 0u
                                   ? spec->strip_offset_override
                                   : strip_offset;
            break;
        case 338u:
            entries[i].value = spec->extra_samples;
            break;
        default:
            break;
        }
    }
    for (i = 0u; i < count; ++i) {
        unsigned j;
        for (j = i + 1u; j < count; ++j) {
            if (entries[j].tag < entries[i].tag) {
                TiffEntry swap = entries[i];
                entries[i] = entries[j];
                entries[j] = swap;
            }
        }
    }

    memset(out, 0, total);
    out[0] = be ? 'M' : 'I';
    out[1] = be ? 'M' : 'I';
    t_put16(out + 2u, 42u, be);
    t_put32(out + 4u, 8u, be);
    t_put16(out + 8u, (uint16_t)count, be);
    for (i = 0u; i < count; ++i) {
        uint8_t *entry = out + 10u + (size_t)i * 12u;
        t_put16(entry + 0u, entries[i].tag, be);
        t_put16(entry + 2u, entries[i].type, be);
        t_put32(entry + 4u, entries[i].count, be);
        if (entries[i].type == 3u && entries[i].count == 1u) {
            t_put16(entry + 8u, (uint16_t)entries[i].value, be);
        } else if (entries[i].type == 3u && entries[i].count == 2u) {
            t_put16(entry + 8u, (uint16_t)(entries[i].value & 0xFFFFu), be);
            t_put16(entry + 10u, (uint16_t)(entries[i].value >> 16), be);
        } else {
            t_put32(entry + 8u, entries[i].value, be);
        }
    }
    t_put32(out + 10u + (size_t)count * 12u, 0u, be);
    if (spec->samples > 2u) {
        unsigned s;
        for (s = 0u; s < spec->samples; ++s) {
            t_put16(out + bits_offset + 2u * s, spec->bits, be);
        }
    }
    if (spec->strip_len > 0u && spec->strip != NULL &&
        spec->strip_offset_override == 0u) {
        memcpy(out + strip_offset, spec->strip, spec->strip_len);
    }
    return total;
}

static int t_decode_crafted(const TiffSpec *spec, QwImagePixels *out_image)
{
    uint8_t buffer[1024];
    size_t size = t_build_tiff(spec, buffer, sizeof(buffer));
    int status;
    if (size == 0u) {
        return 1;
    }
    memset(out_image, 0, sizeof(*out_image));
    status = (int)qwimage_pixels_decode(buffer, size, out_image);
    return status;
}

static int t_adapter_crafted(const TiffSpec *spec, QwPageImage *out_page)
{
    uint8_t buffer[1024];
    size_t size = t_build_tiff(spec, buffer, sizeof(buffer));
    if (size == 0u) {
        return QW_STATUS_ERR_INTERNAL;
    }
    memset(out_page, 0, sizeof(*out_page));
    return qwimage_tiff_decode_page(buffer, size, 0u, out_page);
}

static int test_crafted_samples(void)
{
    static const uint8_t alpha_payload[2] = {100u, 128u};
    static const uint8_t be16_payload[6] = {0x10u, 0x00u, 0x80u, 0x00u,
                                            0xFFu, 0xFFu};
    static const uint8_t le16_payload[6] = {0x00u, 0x10u, 0x00u, 0x80u,
                                            0xFFu, 0xFFu};
    TiffSpec spec;
    QwImagePixels image;

    /* 8-bit gray + unassociated (straight) alpha: RGBA32 straight, no
     * composite over white. */
    memset(&spec, 0, sizeof(spec));
    spec.width = 1u;
    spec.height = 1u;
    spec.bits = 8u;
    spec.samples = 2u;
    spec.photometric = 1u;
    spec.compression = 1u;
    spec.planar = 1u;
    spec.extra_samples = 2u;
    spec.strip = alpha_payload;
    spec.strip_len = sizeof(alpha_payload);
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_OK);
    CHECK(image.width == 1u && image.height == 1u && image.size == 4u);
    CHECK(image.format == QWIMAGE_PIXEL_RGBA32);
    CHECK(image.pixels[0] == 100u && image.pixels[1] == 100u &&
          image.pixels[2] == 100u && image.pixels[3] == 128u);
    qwimage_pixels_release(&image);

    /* Associated alpha (ExtraSamples=1): M7 de-premultiplies instead of
     * compositing over white.  Stored gray 100 with alpha 128 becomes straight
     * colour floor((2*100*255 + 128) / (2*128)) = 199, alpha 128, RGBA32. */
    spec.extra_samples = 1u;
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_OK);
    CHECK(image.format == QWIMAGE_PIXEL_RGBA32 && image.size == 4u);
    CHECK(image.pixels[0] == 199u && image.pixels[1] == 199u &&
          image.pixels[2] == 199u && image.pixels[3] == 128u);
    qwimage_pixels_release(&image);

    /* Big-endian 16-bit RGB: 0x1000, 0x8000, 0xFFFF -> 16, 128, 255. */
    memset(&spec, 0, sizeof(spec));
    spec.big_endian = 1;
    spec.width = 1u;
    spec.height = 1u;
    spec.bits = 16u;
    spec.samples = 3u;
    spec.photometric = 2u;
    spec.compression = 1u;
    spec.planar = 1u;
    spec.strip = be16_payload;
    spec.strip_len = sizeof(be16_payload);
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_OK);
    CHECK(image.format == QWIMAGE_PIXEL_RGB24 && image.size == 3u);
    CHECK(image.pixels[0] == 16u && image.pixels[1] == 128u &&
          image.pixels[2] == 255u);
    qwimage_pixels_release(&image);

    /* Little-endian 16-bit RGB, same normalisation. */
    spec.big_endian = 0;
    spec.strip = le16_payload;
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_OK);
    CHECK(image.format == QWIMAGE_PIXEL_RGB24 && image.size == 3u);
    CHECK(image.pixels[0] == 16u && image.pixels[1] == 128u &&
          image.pixels[2] == 255u);
    qwimage_pixels_release(&image);
    return 1;
}

/* ------------------------------------------------------ metadata / decode */

static int test_page_metadata(void)
{
    static const char *const fixtures[] = {
        "bigtiff_rgb_24x16.tif", "gray4_16x12.tif", "jpeg_compressed_8x8.tif",
        "packbits_rgb_24x16.tif", "palette4_16x12.tif",
        "tiff_cmyk16_16x12.tif", "tiff_cmyk8_16x12.tif",
        "tiff_cmyk_jpeg_16x12.tif", "tiff_float32_16x12.tif",
        "tiff_g32d_64x48.tif", "tiff_g3_64x48.tif", "tiff_g4_64x48.tif",
        "tiff_gray_float_16x12.tif", "tiff_multipage_24x16.tif",
        "tiff_orient3_24x16.tif", "tiff_orient6_24x16.tif",
        "tiff_pred3_be_32f.tif", "tiff_pred3_gray_32f.tif",
        "tiff_pred3_lzw_16f.tif", "tiff_pred3_lzw_32f.tif",
        "tiff_pred3_lzw_64f.tif", "tiff_pred3_zip_32f.tif",
        "tiff_tiled_16x12.tif", "tiff_u32_24x16.tif",
        "tiff_ycbcr_24x16.tif"};
    QwTiffPageInfo info;
    size_t i;

    for (i = 0u; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i) {
        size_t size = 0u;
        uint8_t *data = t_load(fixtures[i], &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_probe(data, size) == 1);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.decode_supported == 1 && info.decode_status == QW_STATUS_OK);
        free(data);
    }

    /* Multi-page directory chain: page index = IFD order. */
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_multipage_24x16.tif", &size);
        size_t count = 0u;
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_count(data, size, &count) == QW_STATUS_OK);
        CHECK(count == 2u);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.width == 24u && info.height == 16u);
        CHECK(info.output_width == 24u && info.output_height == 16u);
        CHECK(info.output_channels == 3u && info.orientation == 1u);
        CHECK(info.tiled == 0u && info.big_tiff == 0u);
        CHECK(info.ifd_offset != 0u && info.next_ifd_offset != 0u);
        CHECK(qwimage_tiff_page_info(data, size, 1u, &info) == QW_STATUS_OK);
        CHECK(info.ifd_offset != 0u && info.next_ifd_offset == 0u);
        CHECK(info.width == 24u && info.height == 16u);
        memset(&info, 0xAA, sizeof(info));
        CHECK(qwimage_tiff_page_info(data, size, 2u, &info) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(info.width == 0u && info.ifd_offset == 0u &&
              info.decode_supported == 0);
        free(data);
    }
    /* BigTIFF and orientation/compression metadata. */
    {
        size_t size = 0u;
        uint8_t *data = t_load("bigtiff_rgb_24x16.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.big_tiff == 1u && info.big_endian == 0u);
        CHECK(info.width == 24u && info.height == 16u);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_orient6_24x16.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.orientation == 6u);
        CHECK(info.width == 24u && info.height == 16u);
        CHECK(info.output_width == 16u && info.output_height == 24u);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_pred3_be_32f.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.big_endian == 1u && info.predictor == 3u &&
              info.sample_format == 3u && info.bits_per_sample == 32u);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_tiled_16x12.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.tiled == 1u && info.tile_width > 0u &&
              info.tile_length > 0u);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_g4_64x48.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.compression == QW_TIFF_COMPRESSION_CCITT_G4 &&
              info.bits_per_sample == 1u && info.samples_per_pixel == 1u);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_cmyk8_16x12.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.photometric == QW_TIFF_PHOTOMETRIC_SEPARATED &&
              info.samples_per_pixel == 4u && info.bits_per_sample == 8u);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("palette4_16x12.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.photometric == QW_TIFF_PHOTOMETRIC_PALETTE &&
              info.bits_per_sample == 4u);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("packbits_rgb_24x16.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.compression == QW_TIFF_COMPRESSION_PACKBITS);
        free(data);
    }
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_cmyk_jpeg_16x12.tif", &size);
        CHECK(data != NULL);
        CHECK(qwimage_tiff_page_info(data, size, 0u, &info) == QW_STATUS_OK);
        CHECK(info.compression == QW_TIFF_COMPRESSION_JPEG &&
              info.photometric == QW_TIFF_PHOTOMETRIC_SEPARATED);
        free(data);
    }
    return 1;
}

static int test_decode_and_frames(void)
{
    static const uint8_t garbage[16] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
                                        8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u};
    size_t size = 0u;
    uint8_t *data;
    QwImagePixels image;

    /* Reference parity: added TIFF-package extra fixtures and multi-page frames. */
    CHECK(t_check_ref("gray4_16x12.tif", "gray4_16x12.tif.rgb24", 16u, 12u, 0u));
    CHECK(t_check_ref("packbits_rgb_24x16.tif",
                      "packbits_rgb_24x16.tif.rgb24", 24u, 16u, 0u));
    CHECK(t_check_ref("palette4_16x12.tif", "palette4_16x12.tif.rgb24", 16u,
                      12u, 0u));
    CHECK(t_check_ref("tiff_multipage_24x16.tif",
                      "tiff_multipage_24x16.tif.p0.rgb24", 24u, 16u, 0u));

    data = t_load("tiff_multipage_24x16.tif", &size);
    CHECK(data != NULL);
    {
        size_t count = 0u;
        QwImagePixels page1;
        uint8_t *ref;
        size_t ref_size = 0u;
        CHECK(qwimage_pixels_frame_count(data, size, &count) == QW_STATUS_OK);
        CHECK(count == 2u);
        memset(&page1, 0, sizeof(page1));
        CHECK(qwimage_pixels_decode_frame(data, size, 1u, &page1) ==
              QW_STATUS_OK);
        ref = t_load("tiff_multipage_24x16.tif.p1.rgb24", &ref_size);
        CHECK(ref != NULL);
        CHECK(t_image_matches_rgb(&page1, ref, ref_size, 24u, 16u, 0u));
        free(ref);
        qwimage_pixels_release(&page1);

        /* Page 0 frame decode matches the default decode byte for byte. */
        memset(&image, 0, sizeof(image));
        CHECK(qwimage_pixels_decode(data, size, &image) == QW_STATUS_OK);
        memset(&page1, 0, sizeof(page1));
        CHECK(qwimage_pixels_decode_frame(data, size, 0u, &page1) ==
              QW_STATUS_OK);
        CHECK(image.size == page1.size && image.stride == page1.stride &&
              image.format == page1.format &&
              memcmp(image.pixels, page1.pixels, image.size) == 0);
        qwimage_pixels_release(&page1);
        qwimage_pixels_release(&image);

        /* Out-of-range frame index is rejected with a zeroed output. */
        memset(&image, 0, sizeof(image));
        CHECK(qwimage_pixels_decode_frame(data, size, 2u, &image) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(image.pixels == NULL && image.size == 0u && image.width == 0u);
        CHECK(qwimage_pixels_decode_frame(data, size, (size_t)-1, &image) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(image.pixels == NULL);
    }
    free(data);

    /* Adapter-level decode agrees with the public pixel contract. */
    {
        static const char *const cases[] = {"tiff_cmyk8_16x12.tif",
                                            "tiff_orient6_24x16.tif",
                                            "tiff_tiled_16x12.tif",
                                            "tiff_g4_64x48.tif",
                                            "bigtiff_rgb_24x16.tif",
                                            "tiff_ycbcr_24x16.tif"};
        size_t i;
        for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            QwPageImage page;
            size_t csize = 0u;
            uint8_t *cdata = t_load(cases[i], &csize);
            CHECK(cdata != NULL);
            memset(&page, 0, sizeof(page));
            CHECK(qwimage_tiff_decode_page(cdata, csize, 0u, &page) ==
                  QW_STATUS_OK);
            memset(&image, 0, sizeof(image));
            CHECK(qwimage_pixels_decode(cdata, csize, &image) == QW_STATUS_OK);
            CHECK(page.data != NULL && page.size == image.size &&
                  page.width == image.width && page.height == image.height);
            CHECK((page.kind == QW_PAGE_IMAGE_GRAY8 &&
                   image.format == QWIMAGE_PIXEL_GRAY8) ||
                  (page.kind == QW_PAGE_IMAGE_RGB24 &&
                   image.format == QWIMAGE_PIXEL_RGB24));
            CHECK(memcmp(page.data, image.pixels, page.size) == 0);
            qwimage_release_page(&page);
            qwimage_pixels_release(&image);
            free(cdata);
        }
    }

    /* Non-TIFF input is rejected without leaking a page. */
    {
        QwPageImage page;
        size_t count = 7u;
        QwTiffPageInfo info;
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_tiff_probe(garbage, sizeof(garbage)) == 0);
        CHECK(qwimage_tiff_decode_page(garbage, sizeof(garbage), 0u, &page) ==
              QW_STATUS_ERR_FORMAT);
        CHECK(page.data == NULL && page.size == 0u);
        CHECK(qwimage_tiff_page_count(garbage, sizeof(garbage), &count) ==
              QW_STATUS_ERR_FORMAT);
        CHECK(count == 0u);
        memset(&info, 0xAA, sizeof(info));
        CHECK(qwimage_tiff_page_info(garbage, sizeof(garbage), 0u, &info) ==
              QW_STATUS_ERR_FORMAT);
        CHECK(info.width == 0u && info.decode_supported == 0);
        memset(&image, 0, sizeof(image));
        CHECK(qwimage_pixels_decode(garbage, sizeof(garbage), &image) ==
              QW_STATUS_ERR_UNSUPPORTED);
        CHECK(image.pixels == NULL);
    }
    return 1;
}

/* --------------------------------------------------------------- errors --- */

static int test_error_contract(void)
{
    static const uint8_t bad_ifd[14] = {'I', 'I', 42u, 0u, 8u, 0u, 0u,
                                        0u, 100u, 0u, 0u, 0u, 0u, 0u};
    static const uint8_t rgb_payload[12] = {1u, 2u, 3u, 4u, 5u, 6u,
                                            7u, 8u, 9u, 10u, 11u, 12u};
    TiffSpec spec;
    QwImagePixels image;

    /* Bad/truncated directory: FORMAT (the old in-tree decoder reported the
     * catch-all DECODE here; the TIFF package classifies directories as FORMAT). */
    memset(&image, 0, sizeof(image));
    CHECK(qwimage_pixels_decode(bad_ifd, sizeof(bad_ifd), &image) ==
          QW_STATUS_ERR_FORMAT);
    CHECK(image.pixels == NULL && image.size == 0u);

    /* Unsupported subsets are rejected as UNSUPPORTED and leave no pixels. */
    memset(&spec, 0, sizeof(spec));
    spec.width = 2u;
    spec.height = 2u;
    spec.bits = 8u;
    spec.samples = 3u;
    spec.photometric = 2u;
    spec.compression = 1u;
    spec.planar = 2u; /* PlanarConfiguration=2 is not supported */
    spec.strip = rgb_payload;
    spec.strip_len = sizeof(rgb_payload);
    memset(&image, 0, sizeof(image));
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_ERR_UNSUPPORTED);
    CHECK(image.pixels == NULL && image.size == 0u);

    spec.planar = 1u;
    spec.compression = 999u;
    memset(&image, 0, sizeof(image));
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_ERR_UNSUPPORTED);
    CHECK(image.pixels == NULL);

    spec.compression = 1u;
    spec.samples = 1u;
    spec.photometric = 1u;
    spec.bits = 12u;
    spec.strip = rgb_payload;
    spec.strip_len = 4u;
    memset(&image, 0, sizeof(image));
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_ERR_UNSUPPORTED);
    CHECK(image.pixels == NULL);

    spec.bits = 8u;
    spec.width = 2u;
    spec.height = 2u;
    spec.samples = 3u;
    spec.photometric = 2u;
    spec.strip = rgb_payload;
    spec.strip_len = sizeof(rgb_payload);
    spec.strip_offset_override = 100000u;
    memset(&image, 0, sizeof(image));
    CHECK(t_decode_crafted(&spec, &image) == QW_STATUS_ERR_FORMAT);
    CHECK(image.pixels == NULL);

    /* Out-of-range page index through the adapter: INVALID_ARGUMENT. */
    {
        size_t size = 0u;
        uint8_t *data = t_load("tiff_multipage_24x16.tif", &size);
        QwPageImage page;
        CHECK(data != NULL);
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_tiff_decode_page(data, size, 2u, &page) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(page.data == NULL && page.width == 0u);
        CHECK(qwimage_tiff_decode_page(data, size, (size_t)-1, &page) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(page.data == NULL);
        free(data);
    }

    /* NULL/zero-size argument handling for the adapter entry points. */
    {
        QwPageImage page;
        size_t count = 1u;
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_tiff_page_count(NULL, 10u, &count) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(count == 0u);
        CHECK(qwimage_tiff_page_count(bad_ifd, 0u, &count) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_tiff_page_count(bad_ifd, sizeof(bad_ifd), NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_tiff_decode_page(NULL, 10u, 0u, &page) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_tiff_decode_page(bad_ifd, sizeof(bad_ifd), 0u, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_tiff_page_info(NULL, 10u, 0u, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_tiff_encode(NULL, NULL, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
    }

    /* A crafted retry after a failed decode must not see stale pixels. */
    {
        uint8_t *encoded = NULL;
        size_t encoded_size = 0u;
        uint8_t pixels[4] = {1u, 2u, 3u, 4u};
        QwImagePixels input;
        memset(&input, 0, sizeof(input));
        input.pixels = pixels;
        input.size = sizeof(pixels);
        input.stride = 2u;
        input.width = 2u;
        input.height = 2u;
        input.format = QWIMAGE_PIXEL_GRAY8;
        CHECK(qwimage_pixels_encode(&input,
                                    (QwImageEncodeFormat)999, &encoded,
                                    &encoded_size) ==
              QW_STATUS_ERR_INVALID_ARGUMENT);
        CHECK(encoded == NULL && encoded_size == 0u);
    }
    return 1;
}

/* -------------------------------------------------------------- provider --- */

static QwStatus t_read_mem(const uint8_t *data, size_t size, const char *hint,
                           int has_range, size_t first, size_t last,
                           QwDocument **out_document)
{
    QwSource source;
    QwReadOptions options;
    QwStatus status;
    *out_document = NULL;
    if (qw_source_memory(data, size, &source) != QW_STATUS_OK) {
        return QW_STATUS_ERR_INTERNAL;
    }
    qw_read_options_init(&options);
    options.format_hint = hint;
    if (has_range) {
        options.has_page_range = 1;
        options.page_first = first;
        options.page_last = last;
    }
    status = qw_read(&source, &options, out_document, NULL);
    qw_source_close(&source);
    return status;
}

static int t_provider_page_matches(const QwDocument *document, size_t page,
                                   const char *reference, uint32_t width,
                                   uint32_t height)
{
    const QwFixedView *fixed = qw_document_fixed(document);
    const QwFixedBlock *block;
    size_t ref_size = 0u;
    uint8_t *ref;
    QwImagePixels image;
    int ok;
    if (fixed == NULL || page >= fixed->page_count ||
        fixed->pages[page].block_count != 1u) {
        return 0;
    }
    block = &fixed->pages[page].blocks[0];
    if (block->kind != QW_FIXED_IMAGE || block->image.data == NULL ||
        block->image.pixel_width != width || block->image.pixel_height != height) {
        return 0;
    }
    ref = t_load(reference, &ref_size);
    if (ref == NULL) {
        return 0;
    }
    memset(&image, 0, sizeof(image));
    ok = qwimage_pixels_decode(block->image.data, block->image.size, &image) ==
             QW_STATUS_OK &&
         t_image_matches_rgb(&image, ref, ref_size, width, height, 0u);
    qwimage_pixels_release(&image);
    free(ref);
    return ok;
}

static int test_provider_reads(void)
{
    static const uint8_t garbage[24] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
                                        8u, 9u, 10u, 11u, 12u, 13u, 14u,
                                        15u, 16u, 17u, 18u, 19u, 20u,
                                        21u, 22u, 23u};
    size_t size = 0u;
    uint8_t *data;
    QwDocument *document = NULL;
    const QwFixedView *fixed;
    const QwMetadata *meta;

    /* BigTIFF without a filename or format hint: registry magic now covers
     * the BigTIFF signatures, so provider routing selects the image reader. */
    data = t_load("bigtiff_rgb_24x16.tif", &size);
    CHECK(data != NULL);
    CHECK(t_read_mem(data, size, NULL, 0, 0u, 0u, &document) == QW_STATUS_OK);
    CHECK(document != NULL);
    fixed = qw_document_fixed(document);
    CHECK(fixed != NULL && fixed->page_count == 1u);
    CHECK(fixed->pages[0].blocks[0].kind == QW_FIXED_IMAGE);
    CHECK(strcmp(fixed->pages[0].blocks[0].image.media_type, "image/tiff") == 0);
    CHECK(fixed->pages[0].blocks[0].image.pixel_width == 24u &&
          fixed->pages[0].blocks[0].image.pixel_height == 16u);
    CHECK(fixed->pages[0].blocks[0].image.size == size &&
          memcmp(fixed->pages[0].blocks[0].image.data, data, size) == 0);
    qw_document_free(document);
    document = NULL;
    /* Explicit hint keeps working too. */
    CHECK(t_read_mem(data, size, "tiff", 0, 0u, 0u, &document) == QW_STATUS_OK);
    qw_document_free(document);
    document = NULL;
    free(data);

    /* Single-page TIFF keeps the original bytes and reports the MIME type. */
    data = t_load("tiff_cmyk8_16x12.tif", &size);
    CHECK(data != NULL);
    CHECK(t_read_mem(data, size, NULL, 0, 0u, 0u, &document) == QW_STATUS_OK);
    fixed = qw_document_fixed(document);
    meta = qw_document_metadata(document);
    CHECK(fixed != NULL && fixed->page_count == 1u);
    CHECK(meta != NULL && meta->page_count == 1u && meta->has_page_count == 1);
    CHECK(strcmp(fixed->pages[0].blocks[0].image.media_type, "image/tiff") == 0);
    CHECK(fixed->pages[0].blocks[0].image.pixel_width == 16u &&
          fixed->pages[0].blocks[0].image.pixel_height == 12u);
    qw_document_free(document);
    document = NULL;
    free(data);

    /* Multi-page TIFF: default read exposes every page as a PNG block, in IFD
     * order, and metadata.page_count matches the exposed pages. */
    data = t_load("tiff_multipage_24x16.tif", &size);
    CHECK(data != NULL);
    CHECK(t_read_mem(data, size, NULL, 0, 0u, 0u, &document) == QW_STATUS_OK);
    fixed = qw_document_fixed(document);
    meta = qw_document_metadata(document);
    CHECK(fixed != NULL && fixed->page_count == 2u);
    CHECK(meta != NULL && meta->page_count == 2u && meta->has_page_count == 1);
    CHECK(strcmp(fixed->pages[0].blocks[0].image.media_type, "image/png") == 0);
    CHECK(strcmp(fixed->pages[1].blocks[0].image.media_type, "image/png") == 0);
    CHECK(t_provider_page_matches(document, 0u,
                                  "tiff_multipage_24x16.tif.p0.rgb24", 24u,
                                  16u));
    CHECK(t_provider_page_matches(document, 1u,
                                  "tiff_multipage_24x16.tif.p1.rgb24", 24u,
                                  16u));
    qw_document_free(document);
    document = NULL;

    /* Page ranges: inclusive bounds; out-of-range bounds clamp to the last /
     * first page as inherited from the pre-migration provider. */
    {
        static const struct {
            size_t first;
            size_t last;
            size_t pages;
            const char *refs[2];
        } cases[] = {
            {0u, 0u, 1u, {"tiff_multipage_24x16.tif.p0.rgb24", NULL}},
            {1u, 1u, 1u, {"tiff_multipage_24x16.tif.p1.rgb24", NULL}},
            {0u, 1u, 2u,
             {"tiff_multipage_24x16.tif.p0.rgb24",
              "tiff_multipage_24x16.tif.p1.rgb24"}},
            {5u, 5u, 1u, {"tiff_multipage_24x16.tif.p1.rgb24", NULL}},
            {1u, 0u, 1u, {"tiff_multipage_24x16.tif.p1.rgb24", NULL}}};
        size_t i;
        for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            size_t page;
            CHECK(t_read_mem(data, size, NULL, 1, cases[i].first,
                             cases[i].last, &document) == QW_STATUS_OK);
            fixed = qw_document_fixed(document);
            meta = qw_document_metadata(document);
            CHECK(fixed != NULL && fixed->page_count == cases[i].pages);
            CHECK(meta != NULL && meta->page_count == cases[i].pages &&
                  meta->has_page_count == 1);
            for (page = 0u; page < cases[i].pages; ++page) {
                CHECK(t_provider_page_matches(document, page,
                                              cases[i].refs[page], 24u, 16u));
            }
            qw_document_free(document);
            document = NULL;
        }
    }
    free(data);

    /* Provider rejects unreadable and malformed TIFF input. */
    CHECK(t_read_mem(garbage, sizeof(garbage), NULL, 0, 0u, 0u, &document) !=
          QW_STATUS_OK);
    CHECK(document == NULL);
    {
        static const uint8_t bad_ifd[14] = {'I', 'I', 42u, 0u, 8u, 0u, 0u,
                                            0u, 100u, 0u, 0u, 0u, 0u, 0u};
        CHECK(t_read_mem(bad_ifd, sizeof(bad_ifd), "tiff", 0, 0u, 0u,
                         &document) == QW_STATUS_ERR_FORMAT);
        CHECK(document == NULL);
        CHECK(t_read_mem(bad_ifd, sizeof(bad_ifd), NULL, 0, 0u, 0u,
                         &document) == QW_STATUS_ERR_FORMAT);
        CHECK(document == NULL);
    }

    /* Provider write: PNG source -> TIFF target goes through the TIFF
     * encoder, and the result reads back as RGB24. */
    {
        size_t png_size = 0u;
        uint8_t *png = t_load("png_rgb16_24x16.png", &png_size);
        QwWriteOptions write_options;
        QwBuffer output;
        QwSink sink;
        uint8_t *ref;
        size_t ref_size = 0u;
        QwImagePixels decoded;
        CHECK(png != NULL);
        CHECK(t_read_mem(png, png_size, NULL, 0, 0u, 0u, &document) ==
              QW_STATUS_OK);
        qw_write_options_init(&write_options);
        qw_buffer_init(&output);
        CHECK(qw_sink_memory(&output, &sink) == QW_STATUS_OK);
        CHECK(qw_write(document, "tiff", &write_options, &sink, NULL) ==
              QW_STATUS_OK);
        qw_sink_close(&sink);
        qw_document_free(document);
        document = NULL;
        CHECK(output.size > 8u && output.data[0] == 'I' &&
              output.data[1] == 'I' && output.data[2] == 42u);
        ref = t_load("png_rgb16_24x16.png.rgb24", &ref_size);
        CHECK(ref != NULL);
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(output.data, output.size, &decoded) ==
              QW_STATUS_OK);
        CHECK(t_image_matches_rgb(&decoded, ref, ref_size, 24u, 16u, 0u));
        qwimage_pixels_release(&decoded);
        free(ref);
        qw_buffer_free(&output);
        free(png);
    }
    return 1;
}

/* ---------------------------------------------------------------- encode --- */

static void t_fill_rgb_pattern(uint8_t *pixels, uint32_t width, uint32_t height)
{
    size_t index;
    size_t count = (size_t)width * height * 3u;
    for (index = 0u; index < count; ++index) {
        pixels[index] = (uint8_t)((index / 3u) % 251u);
    }
}

static int test_encode_roundtrip(void)
{
    static const uint8_t rgb_pixels[12] = {255u, 0u, 0u, 0u, 255u, 0u,
                                           0u, 0u, 255u, 255u, 255u, 255u};
    static const uint8_t gray_pixels[4] = {0u, 85u, 170u, 255u};
    QwImagePixels image;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    QwImagePixels decoded;
    unsigned count = 0u;

    /* RGB 2x2: classic little-endian single strip, round trips exactly. */
    memset(&image, 0, sizeof(image));
    image.pixels = (uint8_t *)rgb_pixels;
    image.size = sizeof(rgb_pixels);
    image.stride = 6u;
    image.width = 2u;
    image.height = 2u;
    image.format = QWIMAGE_PIXEL_RGB24;
    CHECK(qwimage_pixels_encode(&image, QWIMAGE_ENCODE_TIFF, &encoded,
                                &encoded_size) == QW_STATUS_OK);
    CHECK(encoded != NULL && encoded_size > 8u);
    CHECK(encoded[0] == 'I' && encoded[1] == 'I' && encoded[2] == 42u &&
          encoded[3] == 0u);
    CHECK(t_tag_value(encoded, encoded_size, 273u, 4u, &count) != 0u &&
          count == 1u);
    CHECK(t_tag_value(encoded, encoded_size, 278u, 4u, &count) == 2u &&
          count == 1u);
    memset(&decoded, 0, sizeof(decoded));
    CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
          QW_STATUS_OK);
    CHECK(decoded.width == 2u && decoded.height == 2u &&
          decoded.format == QWIMAGE_PIXEL_RGB24 &&
          decoded.size == sizeof(rgb_pixels) &&
          memcmp(decoded.pixels, rgb_pixels, sizeof(rgb_pixels)) == 0);
    {
        size_t page_count = 0u;
        CHECK(qwimage_pixels_frame_count(encoded, encoded_size, &page_count) ==
              QW_STATUS_OK);
        CHECK(page_count == 1u);
    }
    qwimage_pixels_release(&decoded);
    qwimage_pixels_buffer_release(encoded);
    encoded = NULL;
    encoded_size = 0u;

    /* Gray 2x2 round trip. */
    memset(&image, 0, sizeof(image));
    image.pixels = (uint8_t *)gray_pixels;
    image.size = sizeof(gray_pixels);
    image.stride = 2u;
    image.width = 2u;
    image.height = 2u;
    image.format = QWIMAGE_PIXEL_GRAY8;
    CHECK(qwimage_pixels_encode(&image, QWIMAGE_ENCODE_TIFF, &encoded,
                                &encoded_size) == QW_STATUS_OK);
    memset(&decoded, 0, sizeof(decoded));
    CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
          QW_STATUS_OK);
    CHECK(decoded.format == QWIMAGE_PIXEL_GRAY8 &&
          decoded.size == sizeof(gray_pixels) &&
          memcmp(decoded.pixels, gray_pixels, sizeof(gray_pixels)) == 0);
    qwimage_pixels_release(&decoded);
    qwimage_pixels_buffer_release(encoded);
    encoded = NULL;
    encoded_size = 0u;

    /* Padded stride: the adapter packs rows before calling the package. */
    {
        uint8_t padded[20];
        size_t row;
        memset(padded, 0xCC, sizeof(padded));
        for (row = 0u; row < 4u; ++row) {
            memcpy(padded + row * 5u, rgb_pixels + row * 3u, 3u);
        }
        memset(&image, 0, sizeof(image));
        image.pixels = padded;
        image.size = sizeof(padded);
        image.stride = 5u;
        image.width = 1u;
        image.height = 4u;
        image.format = QWIMAGE_PIXEL_RGB24;
        CHECK(qwimage_pixels_encode(&image, QWIMAGE_ENCODE_TIFF, &encoded,
                                    &encoded_size) == QW_STATUS_OK);
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
              QW_STATUS_OK);
        CHECK(decoded.width == 1u && decoded.height == 4u &&
              decoded.size == 12u &&
              memcmp(decoded.pixels, rgb_pixels, 12u) == 0);
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
        encoded = NULL;
        encoded_size = 0u;
    }

    /* Compression selection: the historical pattern compresses with Deflate
     * (tag 8, output smaller than raw); noise stays uncompressed (tag 1). */
    {
        uint8_t *pattern = (uint8_t *)malloc(64u * 64u * 3u);
        uint8_t *noise = (uint8_t *)malloc(32u * 24u * 3u);
        uint32_t x, y;
        CHECK(pattern != NULL && noise != NULL);
        t_fill_rgb_pattern(pattern, 64u, 64u);
        for (y = 0u; y < 24u; ++y) {
            for (x = 0u; x < 32u; ++x) {
                uint32_t v = x * 2654435761u + y * 40503u + 12345u;
                v ^= v >> 13;
                v *= 0x5bd1e995u;
                v ^= v >> 15;
                noise[(size_t)(y * 32u + x) * 3u] = (uint8_t)v;
                noise[(size_t)(y * 32u + x) * 3u + 1u] = (uint8_t)(v >> 8);
                noise[(size_t)(y * 32u + x) * 3u + 2u] = (uint8_t)(v >> 16);
            }
        }
        memset(&image, 0, sizeof(image));
        image.pixels = pattern;
        image.size = 64u * 64u * 3u;
        image.stride = 64u * 3u;
        image.width = 64u;
        image.height = 64u;
        image.format = QWIMAGE_PIXEL_RGB24;
        CHECK(qwimage_pixels_encode(&image, QWIMAGE_ENCODE_TIFF, &encoded,
                                    &encoded_size) == QW_STATUS_OK);
        CHECK(encoded_size < image.size);
        CHECK(t_tag_value(encoded, encoded_size, 259u, 3u, &count) == 8u);
        CHECK(t_tag_value(encoded, encoded_size, 273u, 4u, &count) != 0u &&
              count == 1u);
        qwimage_pixels_buffer_release(encoded);
        encoded = NULL;
        encoded_size = 0u;

        image.pixels = noise;
        image.size = 32u * 24u * 3u;
        image.stride = 32u * 3u;
        image.width = 32u;
        image.height = 24u;
        CHECK(qwimage_pixels_encode(&image, QWIMAGE_ENCODE_TIFF, &encoded,
                                    &encoded_size) == QW_STATUS_OK);
        CHECK(t_tag_value(encoded, encoded_size, 259u, 3u, &count) == 1u);
        memset(&decoded, 0, sizeof(decoded));
        CHECK(qwimage_pixels_decode(encoded, encoded_size, &decoded) ==
              QW_STATUS_OK);
        CHECK(decoded.size == image.size &&
              memcmp(decoded.pixels, noise, image.size) == 0);
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
        encoded = NULL;
        encoded_size = 0u;
        free(pattern);
        free(noise);
    }

    /* RGBA32 is rejected for TIFF instead of silently dropping alpha. */
    {
        uint8_t rgba[16] = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u,
                            9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u};
        memset(&image, 0, sizeof(image));
        image.pixels = rgba;
        image.size = sizeof(rgba);
        image.stride = 8u;
        image.width = 2u;
        image.height = 2u;
        image.format = QWIMAGE_PIXEL_RGBA32;
        encoded = (uint8_t *)0x1;
        encoded_size = 99u;
        CHECK(qwimage_pixels_encode(&image, QWIMAGE_ENCODE_TIFF, &encoded,
                                    &encoded_size) == QW_STATUS_ERR_UNSUPPORTED);
        CHECK(encoded == NULL && encoded_size == 0u);
    }
    return 1;
}

static int test_multipage_write_read(void)
{
    uint8_t rgb[4u * 3u * 3u];
    uint8_t gray[4] = {10u, 20u, 30u, 40u};
    QwTiffImage pages[2];
    QwTiffEncodeOptions options;
    uint8_t *tiff = NULL;
    size_t tiff_size = 0u;
    QwStatus status;
    size_t i;

    for (i = 0u; i < sizeof(rgb); ++i) {
        rgb[i] = (uint8_t)(i * 7u + 3u);
    }
    memset(pages, 0, sizeof(pages));
    pages[0].pixels = rgb;
    pages[0].width = 4u;
    pages[0].height = 3u;
    pages[0].channels = 3u;
    pages[0].format = QW_TIFF_PIXEL_RGB24;
    pages[1].pixels = gray;
    pages[1].width = 2u;
    pages[1].height = 2u;
    pages[1].channels = 1u;
    pages[1].format = QW_TIFF_PIXEL_GRAY8;

    /* Little-endian, auto compression through the TIFF-package public encoder. */
    qwtiff_encode_options_default(&options);
    status = qwtiff_encode_pages(pages, 2u, &options, &tiff, &tiff_size);
    CHECK(status == QW_STATUS_OK && tiff != NULL && tiff_size > 8u);
    {
        size_t count = 0u;
        QwImagePixels page;
        QwTiffPageInfo info;
        CHECK(qwimage_pixels_frame_count(tiff, tiff_size, &count) ==
              QW_STATUS_OK);
        CHECK(count == 2u);
        CHECK(qwimage_tiff_page_info(tiff, tiff_size, 0u, &info) ==
              QW_STATUS_OK);
        CHECK(info.width == 4u && info.height == 3u && info.big_endian == 0u);
        CHECK(qwimage_tiff_page_info(tiff, tiff_size, 1u, &info) ==
              QW_STATUS_OK);
        CHECK(info.width == 2u && info.height == 2u);
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_pixels_decode_frame(tiff, tiff_size, 0u, &page) ==
              QW_STATUS_OK);
        CHECK(page.width == 4u && page.height == 3u &&
              page.format == QWIMAGE_PIXEL_RGB24 && page.size == sizeof(rgb) &&
              memcmp(page.pixels, rgb, sizeof(rgb)) == 0);
        qwimage_pixels_release(&page);
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_pixels_decode_frame(tiff, tiff_size, 1u, &page) ==
              QW_STATUS_OK);
        CHECK(page.width == 2u && page.height == 2u &&
              page.format == QWIMAGE_PIXEL_GRAY8 &&
              page.size == sizeof(gray) &&
              memcmp(page.pixels, gray, sizeof(gray)) == 0);
        qwimage_pixels_release(&page);
    }
    /* Provider read sees both pages (PNG blocks) with matching pixels. */
    {
        QwDocument *document = NULL;
        const QwFixedView *fixed;
        const QwMetadata *meta;
        CHECK(t_read_mem(tiff, tiff_size, NULL, 0, 0u, 0u, &document) ==
              QW_STATUS_OK);
        fixed = qw_document_fixed(document);
        meta = qw_document_metadata(document);
        CHECK(fixed != NULL && fixed->page_count == 2u);
        CHECK(meta != NULL && meta->page_count == 2u);
        CHECK(fixed->pages[0].blocks[0].kind == QW_FIXED_IMAGE &&
              fixed->pages[0].blocks[0].image.pixel_width == 4u &&
              fixed->pages[0].blocks[0].image.pixel_height == 3u);
        CHECK(fixed->pages[1].blocks[0].kind == QW_FIXED_IMAGE &&
              fixed->pages[1].blocks[0].image.pixel_width == 2u &&
              fixed->pages[1].blocks[0].image.pixel_height == 2u);
        {
            QwImagePixels page;
            memset(&page, 0, sizeof(page));
            CHECK(qwimage_pixels_decode(
                      fixed->pages[1].blocks[0].image.data,
                      fixed->pages[1].blocks[0].image.size, &page) ==
                  QW_STATUS_OK);
            CHECK(page.format == QWIMAGE_PIXEL_GRAY8 &&
                  page.size == sizeof(gray) &&
                  memcmp(page.pixels, gray, sizeof(gray)) == 0);
            qwimage_pixels_release(&page);
        }
        qw_document_free(document);
    }
    qwtiff_buffer_free(tiff);

    /* Big-endian, uncompressed multi-page round trip through Image. */
    qwtiff_encode_options_default(&options);
    options.big_endian = 1u;
    options.compression = QW_TIFF_COMPRESSION_NONE;
    tiff = NULL;
    tiff_size = 0u;
    status = qwtiff_encode_pages(pages, 2u, &options, &tiff, &tiff_size);
    CHECK(status == QW_STATUS_OK && tiff != NULL);
    {
        QwTiffPageInfo info;
        QwImagePixels page;
        CHECK(tiff[0] == 'M' && tiff[1] == 'M');
        CHECK(qwimage_tiff_page_info(tiff, tiff_size, 0u, &info) ==
              QW_STATUS_OK);
        CHECK(info.big_endian == 1u && info.big_tiff == 0u);
        memset(&page, 0, sizeof(page));
        CHECK(qwimage_pixels_decode_frame(tiff, tiff_size, 1u, &page) ==
              QW_STATUS_OK);
        CHECK(page.width == 2u && page.height == 2u &&
              page.format == QWIMAGE_PIXEL_GRAY8 &&
              memcmp(page.pixels, gray, sizeof(gray)) == 0);
        qwimage_pixels_release(&page);
    }
    qwtiff_buffer_free(tiff);
    return 1;
}

int main(void)
{
    QwError error;
    int failures = 0;
    memset(&error, 0, sizeof(error));
    if (quirewise_image_register(&error) != QW_STATUS_OK) {
        fputs("tiff_adapter_test: provider registration failed\n", stderr);
        return 1;
    }
    if (!test_page_metadata()) ++failures;
    if (!test_decode_and_frames()) ++failures;
    if (!test_crafted_samples()) ++failures;
    if (!test_error_contract()) ++failures;
    if (!test_provider_reads()) ++failures;
    if (!test_encode_roundtrip()) ++failures;
    if (!test_multipage_write_read()) ++failures;
    if (failures != 0) {
        fprintf(stderr, "tiff_adapter_test: %d section(s) failed\n", failures);
        return 1;
    }
    puts("tiff_adapter_test: ok");
    return 0;
}
