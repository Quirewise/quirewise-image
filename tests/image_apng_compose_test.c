/*
 * APNG frame composition tests.
 *
 * Covers the P04 failure fixtures (partial fcTL frame, single vs split
 * fdAT), whole-frame input, canvas offsets, blend SOURCE/OVER, dispose
 * NONE/BACKGROUND/PREVIOUS, transparency, default-image semantics, the
 * "default image is not part of the animation" layout, order/reverse/skip
 * access, corrupt/inconsistent chunk streams, and resource ceilings.
 *
 * Synthetic APNGs are constructed algorithmically in this file (stored Deflate
 * with hand-computed Adler-32 and chunk CRCs, like the make_apng.py
 * generator), so no extra binary fixtures are needed beyond the two P04
 * samples copied to tests/data/formats and registered in PROVENANCE.md.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"

#ifndef QUIREWISE_IMAGE_FRAME_DATA_DIR
#define QUIREWISE_IMAGE_FRAME_DATA_DIR "tests/data/formats"
#endif

static int failures = 0;
static int checks = 0;

#define CHECK(condition, ...)                                                 \
    do {                                                                      \
        checks += 1;                                                          \
        if (!(condition)) {                                                   \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                       \
            printf(__VA_ARGS__);                                              \
            printf("\n");                                                     \
            failures += 1;                                                    \
        }                                                                     \
    } while (0)

/* ------------------------------------------------------- fixture helpers -- */

static uint8_t *read_file(const char *path, size_t *out_size)
{
    FILE *file = fopen(path, "rb");
    uint8_t *bytes;
    long length;
    if (file == NULL) {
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
    if (bytes != NULL && fread(bytes, 1, (size_t)length, file) !=
                              (size_t)length) {
        free(bytes);
        bytes = NULL;
    }
    fclose(file);
    if (bytes != NULL) {
        *out_size = (size_t)length;
    }
    return bytes;
}

static uint8_t *load_fixture(const char *name, size_t *out_size)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_FRAME_DATA_DIR,
             name);
    return read_file(path, out_size);
}

static int zeros(const QwImagePixels *image)
{
    return image->pixels == NULL && image->size == 0u && image->width == 0u &&
           image->height == 0u && image->stride == 0u && image->format == 0;
}

static void expect_pixels(const QwImagePixels *image, uint32_t width,
                          uint32_t height, QwImagePixelFormat format,
                          const uint8_t *expected, size_t size,
                          const char *label)
{
    size_t channels = format == QWIMAGE_PIXEL_GRAY8
                          ? 1u
                          : (format == QWIMAGE_PIXEL_RGB24 ? 3u : 4u);
    CHECK(image->width == width && image->height == height &&
              image->format == format &&
              image->stride == (size_t)width * channels &&
              image->size == size && image->pixels != NULL,
          "%s: shape/format (got %ux%u fmt=%d size=%zu expected %ux%u fmt=%d "
          "size=%zu)",
          label, image->width, image->height, (int)image->format, image->size,
          width, height, (int)format, size);
    if (image->pixels != NULL && image->size == size) {
        CHECK(memcmp(image->pixels, expected, size) == 0, "%s: pixels differ",
              label);
    }
}

/* ----------------------------------------------------- APNG test builder -- */

typedef struct TestApngFrame {
    uint32_t width;
    uint32_t height;
    uint32_t x;
    uint32_t y;
    uint8_t dispose;
    uint8_t blend;
    const uint8_t *pixels; /* width * height * channels, tightly packed */
} TestApngFrame;

typedef struct TestApngSpec {
    uint32_t color_type; /* 0 (gray), 2 (RGB) or 6 (RGBA), 8-bit */
    uint32_t canvas_w;
    uint32_t canvas_h;
    const TestApngFrame *frames;
    size_t frame_count;
    const uint8_t *default_pixels; /* used when default_is_frame0 == 0 */
    int default_is_frame0;
    int split_fdat;
    uint32_t actl_frames; /* 0 = frame_count */
    int corrupt_fctl_seq; /* corrupt the second fcTL sequence number */
    int corrupt_fdat_seq; /* corrupt the first fdAT sequence number */
    int omit_last_data;   /* drop the last frame's fdAT data */
} TestApngSpec;

typedef struct TestBuf {
    uint8_t *data;
    size_t size;
    size_t capacity;
} TestBuf;

static uint32_t test_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    for (i = 0u; i < size; ++i) {
        unsigned bit;
        crc ^= data[i];
        for (bit = 0u; bit < 8u; ++bit) {
            crc = (crc >> 1u) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t test_adler32(const uint8_t *data, size_t size)
{
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    size_t i;
    for (i = 0u; i < size; ++i) {
        s1 = (s1 + data[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

static void test_be32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value >> 24);
    out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8);
    out[3] = (uint8_t)value;
}

static void test_be16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static int buf_append(TestBuf *buf, const void *data, size_t size)
{
    if (size > SIZE_MAX - buf->size) {
        return 0;
    }
    if (buf->size + size > buf->capacity) {
        size_t capacity = buf->capacity == 0u ? 256u : buf->capacity * 2u;
        uint8_t *grown;
        while (capacity < buf->size + size) {
            if (capacity > SIZE_MAX / 2u) {
                return 0;
            }
            capacity *= 2u;
        }
        grown = (uint8_t *)realloc(buf->data, capacity);
        if (grown == NULL) {
            return 0;
        }
        buf->data = grown;
        buf->capacity = capacity;
    }
    if (size > 0u) {
        memcpy(buf->data + buf->size, data, size);
    }
    buf->size += size;
    return 1;
}

static int buf_chunk(TestBuf *buf, const char *type, const uint8_t *payload,
                     size_t size)
{
    uint8_t header[8];
    uint8_t crc_bytes[4];
    uint8_t *scratch;
    uint32_t crc;
    test_be32(header, (uint32_t)size);
    memcpy(header + 4u, type, 4u);
    scratch = (uint8_t *)malloc(4u + size);
    if (scratch == NULL) {
        return 0;
    }
    memcpy(scratch, type, 4u);
    if (size > 0u) {
        memcpy(scratch + 4u, payload, size);
    }
    crc = test_crc32(scratch, 4u + size);
    free(scratch);
    test_be32(crc_bytes, crc);
    return buf_append(buf, header, 8u) && buf_append(buf, payload, size) &&
           buf_append(buf, crc_bytes, 4u);
}

/* zlib wrapper around one final stored DEFLATE block (deterministic). */
static int test_zlib_stored(const uint8_t *raw, size_t raw_size,
                            uint8_t **out, size_t *out_size)
{
    size_t total;
    uint8_t *z;
    if (raw_size > 0xFFFFu) {
        return 0;
    }
    total = 11u + raw_size;
    z = (uint8_t *)malloc(total);
    if (z == NULL) {
        return 0;
    }
    z[0] = 0x78u;
    z[1] = 0x01u;
    z[2] = 0x01u;
    z[3] = (uint8_t)(raw_size & 0xFFu);
    z[4] = (uint8_t)(raw_size >> 8);
    z[5] = (uint8_t)((raw_size ^ 0xFFFFu) & 0xFFu);
    z[6] = (uint8_t)((raw_size ^ 0xFFFFu) >> 8);
    memcpy(z + 7u, raw, raw_size);
    test_be32(z + 7u + raw_size, test_adler32(raw, raw_size));
    *out = z;
    *out_size = total;
    return 1;
}

static size_t test_channels(uint32_t color_type)
{
    if (color_type == 6u) {
        return 4u;
    }
    if (color_type == 2u) {
        return 3u;
    }
    return 1u;
}

static uint8_t *test_frame_zlib(uint32_t width, uint32_t height,
                                uint32_t color_type, const uint8_t *pixels,
                                size_t *out_size)
{
    size_t channels = test_channels(color_type);
    size_t row = 1u + (size_t)width * channels;
    size_t raw_size = row * (size_t)height;
    uint8_t *raw = (uint8_t *)malloc(raw_size);
    uint8_t *z = NULL;
    size_t z_size = 0u;
    uint32_t y;
    if (raw == NULL) {
        return NULL;
    }
    for (y = 0u; y < height; ++y) {
        raw[(size_t)y * row] = 0u;
        memcpy(raw + (size_t)y * row + 1u,
               pixels + (size_t)y * width * channels,
               (size_t)width * channels);
    }
    if (!test_zlib_stored(raw, raw_size, &z, &z_size)) {
        free(raw);
        return NULL;
    }
    free(raw);
    *out_size = z_size;
    return z;
}

static int test_fctl(TestBuf *buf, uint32_t seq, const TestApngFrame *frame,
                     int corrupt_seq)
{
    uint8_t payload[26];
    test_be32(payload, corrupt_seq ? seq + 5u : seq);
    test_be32(payload + 4u, frame->width);
    test_be32(payload + 8u, frame->height);
    test_be32(payload + 12u, frame->x);
    test_be32(payload + 16u, frame->y);
    test_be16(payload + 20u, 1u);
    test_be16(payload + 22u, 10u);
    payload[24] = frame->dispose;
    payload[25] = frame->blend;
    return buf_chunk(buf, "fcTL", payload, sizeof(payload));
}

static int test_fdat_chunks(TestBuf *buf, const uint8_t *z, size_t z_size,
                            uint32_t *seq, int split, int corrupt_seq)
{
    uint8_t *payload;
    size_t payload_size;
    if (split && z_size >= 2u) {
        size_t first = z_size / 2u;
        size_t part[2];
        size_t offset[2];
        size_t i;
        part[0] = first;
        part[1] = z_size - first;
        offset[0] = 0u;
        offset[1] = first;
        for (i = 0u; i < 2u; ++i) {
            payload_size = 4u + part[i];
            payload = (uint8_t *)malloc(payload_size);
            if (payload == NULL) {
                return 0;
            }
            test_be32(payload, corrupt_seq && i == 0u ? *seq + 7u : *seq);
            memcpy(payload + 4u, z + offset[i], part[i]);
            if (!buf_chunk(buf, "fdAT", payload, payload_size)) {
                free(payload);
                return 0;
            }
            free(payload);
            *seq += 1u;
        }
        return 1;
    }
    payload_size = 4u + z_size;
    payload = (uint8_t *)malloc(payload_size);
    if (payload == NULL) {
        return 0;
    }
    test_be32(payload, corrupt_seq ? *seq + 7u : *seq);
    memcpy(payload + 4u, z, z_size);
    {
        int ok = buf_chunk(buf, "fdAT", payload, payload_size);
        free(payload);
        if (!ok) {
            return 0;
        }
    }
    *seq += 1u;
    return 1;
}

static int test_append_fdat(TestBuf *buf, const TestApngFrame *frame,
                            uint32_t color_type, uint32_t *seq, int split,
                            int corrupt_seq)
{
    size_t z_size = 0u;
    uint8_t *z = test_frame_zlib(frame->width, frame->height, color_type,
                                 frame->pixels, &z_size);
    int ok;
    if (z == NULL) {
        return 0;
    }
    ok = test_fdat_chunks(buf, z, z_size, seq, split, corrupt_seq);
    free(z);
    return ok;
}

/* Builds a complete APNG from the spec. Returns malloc'd bytes or NULL. */
static uint8_t *build_apng(const TestApngSpec *spec, size_t *out_size)
{
    TestBuf buf;
    uint8_t ihdr[13];
    uint8_t actl[8];
    uint32_t actual_frames = (uint32_t)spec->frame_count;
    uint32_t acTL_frames =
        spec->actl_frames != 0u ? spec->actl_frames : actual_frames;
    uint32_t seq = 0u;
    size_t i;
    int first_fdat = 1;

    memset(&buf, 0, sizeof(buf));
    if (!buf_append(&buf, "\x89PNG\r\n\x1a\n", 8u)) {
        return NULL;
    }
    test_be32(ihdr, spec->canvas_w);
    test_be32(ihdr + 4u, spec->canvas_h);
    ihdr[8] = 8u;
    ihdr[9] = (uint8_t)spec->color_type;
    ihdr[10] = 0u;
    ihdr[11] = 0u;
    ihdr[12] = 0u;
    if (!buf_chunk(&buf, "IHDR", ihdr, sizeof(ihdr))) {
        goto fail;
    }
    test_be32(actl, acTL_frames);
    test_be32(actl + 4u, 0u);
    if (!buf_chunk(&buf, "acTL", actl, sizeof(actl))) {
        goto fail;
    }
    if (spec->frame_count == 0u) {
        goto fail;
    }
    if (spec->default_is_frame0) {
        size_t z_size = 0u;
        uint8_t *z;
        if (!test_fctl(&buf, seq, &spec->frames[0], 0)) {
            goto fail;
        }
        seq += 1u;
        z = test_frame_zlib(spec->frames[0].width, spec->frames[0].height,
                            spec->color_type, spec->frames[0].pixels, &z_size);
        if (z == NULL) {
            goto fail;
        }
        if (!buf_chunk(&buf, "IDAT", z, z_size)) {
            free(z);
            goto fail;
        }
        free(z);
        for (i = 1u; i < spec->frame_count; ++i) {
            if (!test_fctl(&buf, seq, &spec->frames[i],
                           spec->corrupt_fctl_seq && i == 1u)) {
                goto fail;
            }
            seq += 1u;
            if (spec->omit_last_data && i + 1u == spec->frame_count) {
                continue;
            }
            if (!test_append_fdat(&buf, &spec->frames[i], spec->color_type,
                                  &seq, spec->split_fdat,
                                  spec->corrupt_fdat_seq && first_fdat)) {
                goto fail;
            }
            first_fdat = 0;
        }
    } else {
        size_t z_size = 0u;
        uint8_t *z = test_frame_zlib(spec->canvas_w, spec->canvas_h,
                                     spec->color_type, spec->default_pixels,
                                     &z_size);
        if (z == NULL) {
            goto fail;
        }
        if (!buf_chunk(&buf, "IDAT", z, z_size)) {
            free(z);
            goto fail;
        }
        free(z);
        for (i = 0u; i < spec->frame_count; ++i) {
            if (!test_fctl(&buf, seq, &spec->frames[i],
                           spec->corrupt_fctl_seq && i == 1u)) {
                goto fail;
            }
            seq += 1u;
            if (spec->omit_last_data && i + 1u == spec->frame_count) {
                continue;
            }
            if (!test_append_fdat(&buf, &spec->frames[i], spec->color_type,
                                  &seq, spec->split_fdat,
                                  spec->corrupt_fdat_seq && first_fdat)) {
                goto fail;
            }
            first_fdat = 0;
        }
    }
    if (!buf_chunk(&buf, "IEND", NULL, 0u)) {
        goto fail;
    }
    *out_size = buf.size;
    return buf.data;
fail:
    free(buf.data);
    return NULL;
}

/* Patches acTL num_frames (offset fixed for this layout) and its CRC. */
static int patch_actl_frames(uint8_t *data, size_t size, uint32_t frames)
{
    size_t actl = 8u + 25u;
    size_t crc_offset = actl + 8u + 8u;
    uint32_t crc;
    if (size < crc_offset + 4u || memcmp(data + actl + 4u, "acTL", 4u) != 0) {
        return 0;
    }
    test_be32(data + actl + 8u, frames);
    crc = test_crc32(data + actl + 4u, 12u);
    test_be32(data + crc_offset, crc);
    return 1;
}

/* --------------------------------------------------------- provider help -- */

typedef struct ProviderView {
    QwDocument *document;
    QwReport *report;
    size_t fixed_pages;
    size_t metadata_pages;
    int has_metadata_pages;
} ProviderView;

static QwStatus provider_read(const uint8_t *data, size_t size,
                              const char *hint, ProviderView *view)
{
    QwSource source;
    QwReadOptions options;
    QwStatus status;
    memset(view, 0, sizeof(*view));
    view->report = qw_report_create();
    if (view->report == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    qw_read_options_init(&options);
    options.format_hint = hint;
    status = qw_source_memory(data, size, &source);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_read(&source, &options, &view->document, view->report);
    qw_source_close(&source);
    if (status == QW_STATUS_OK && view->document != NULL) {
        const QwFixedView *fixed = qw_document_fixed(view->document);
        const QwMetadata *metadata = qw_document_metadata(view->document);
        view->fixed_pages = fixed != NULL ? fixed->page_count : 0u;
        if (metadata != NULL && metadata->has_page_count) {
            view->metadata_pages = metadata->page_count;
            view->has_metadata_pages = 1;
        }
    }
    return status;
}

static void provider_free(ProviderView *view)
{
    if (view->document != NULL) {
        qw_document_free(view->document);
    }
    if (view->report != NULL) {
        qw_report_destroy(view->report);
    }
}

static QwStatus provider_page(const ProviderView *view, size_t page_index,
                              QwImagePixels *out)
{
    const QwFixedView *fixed = qw_document_fixed(view->document);
    const QwFixedBlock *block;
    memset(out, 0, sizeof(*out));
    if (fixed == NULL || page_index >= fixed->page_count ||
        fixed->pages[page_index].block_count != 1u) {
        return QW_STATUS_ERR_FORMAT;
    }
    block = &fixed->pages[page_index].blocks[0];
    if (block->kind != QW_FIXED_IMAGE || block->image.data == NULL) {
        return QW_STATUS_ERR_FORMAT;
    }
    return qwimage_pixels_decode(block->image.data, block->image.size, out);
}

/* ------------------------------------------------------------- P04 cases -- */

static void test_p04_fixtures(void)
{
    static const uint8_t default_rgb[6] = {255u, 0u, 0u, 255u, 0u, 0u};
    static const uint8_t frame1_rgb[6] = {255u, 0u, 0u, 0u, 0u, 255u};
    static const char *const names[2] = {"apng_2x1_2frame_1fdat.apng",
                                         "apng_2x1_2frame_2fdat.apng"};
    uint8_t *frame1_bytes[2] = {NULL, NULL};
    size_t n;

    for (n = 0u; n < 2u; ++n) {
        size_t file_size = 0u;
        uint8_t *bytes = load_fixture(names[n], &file_size);
        size_t count = 0u;
        QwImagePixels image;
        QwImagePixels f0;
        QwImagePixels f1;
        ProviderView view;
        QwStatus status;

        CHECK(bytes != NULL, "fixture %s", names[n]);
        if (bytes == NULL) {
            continue;
        }
        CHECK(qwimage_pixels_probe(bytes, file_size) == 1, "%s probe",
              names[n]);
        CHECK(qwimage_pixels_frame_count(bytes, file_size, &count) ==
                      QW_STATUS_OK &&
                  count == 2u,
              "%s frame_count=%zu", names[n], count);
        /* Default image semantics: the PNG default image is still red-red. */
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode(bytes, file_size, &image);
        CHECK(status == QW_STATUS_OK, "%s default decode status=%d", names[n],
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGB24, default_rgb,
                      sizeof(default_rgb), "P04 default image");
        qwimage_pixels_release(&image);

        memset(&f0, 0, sizeof(f0));
        status = qwimage_pixels_decode_frame(bytes, file_size, 0u, &f0);
        CHECK(status == QW_STATUS_OK, "%s frame 0 status=%d", names[n],
              (int)status);
        expect_pixels(&f0, 2u, 1u, QWIMAGE_PIXEL_RGB24, default_rgb,
                      sizeof(default_rgb), "P04 frame 0");
        qwimage_pixels_release(&f0);

        memset(&f1, 0, sizeof(f1));
        status = qwimage_pixels_decode_frame(bytes, file_size, 1u, &f1);
        CHECK(status == QW_STATUS_OK, "%s frame 1 status=%d", names[n],
              (int)status);
        expect_pixels(&f1, 2u, 1u, QWIMAGE_PIXEL_RGB24, frame1_rgb,
                      sizeof(frame1_rgb), "P04 frame 1 (red, blue)");
        if (f1.pixels != NULL) {
            frame1_bytes[n] = (uint8_t *)malloc(f1.size);
            if (frame1_bytes[n] != NULL) {
                memcpy(frame1_bytes[n], f1.pixels, f1.size);
            }
        }
        qwimage_pixels_release(&f1);

        /* Out-of-range index. */
        memset(&f1, 0x5A, sizeof(f1));
        status = qwimage_pixels_decode_frame(bytes, file_size, 2u, &f1);
        CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && zeros(&f1),
              "%s out-of-range frame rejected (status=%d)", names[n],
              (int)status);

        /* Random access: reverse and skip orders reproduce the same bytes. */
        {
            static const size_t order[] = {1u, 0u, 1u, 0u, 1u};
            size_t k;
            for (k = 0u; k < sizeof(order) / sizeof(order[0]); ++k) {
                QwImagePixels again;
                memset(&again, 0, sizeof(again));
                status = qwimage_pixels_decode_frame(bytes, file_size,
                                                     order[k], &again);
                CHECK(status == QW_STATUS_OK, "%s reordered frame %zu",
                      names[n], order[k]);
                if (order[k] == 0u) {
                    expect_pixels(&again, 2u, 1u, QWIMAGE_PIXEL_RGB24,
                                  default_rgb, sizeof(default_rgb),
                                  "P04 reordered frame 0");
                } else {
                    expect_pixels(&again, 2u, 1u, QWIMAGE_PIXEL_RGB24,
                                  frame1_rgb, sizeof(frame1_rgb),
                                  "P04 reordered frame 1");
                }
                qwimage_pixels_release(&again);
            }
        }

        /* Provider: two pages, both 2x1, page 1 red-blue; both hint and
         * magic-only detection must agree. */
        {
            static const char *const hints[2] = {"apng", NULL};
            size_t h;
            for (h = 0u; h < 2u; ++h) {
                status = provider_read(bytes, file_size, hints[h], &view);
                CHECK(status == QW_STATUS_OK,
                      "%s provider read hint=%s status=%d", names[n],
                      hints[h] ? hints[h] : "(none)", (int)status);
                if (status == QW_STATUS_OK) {
                    CHECK(view.has_metadata_pages &&
                              view.metadata_pages == 2u,
                          "%s provider metadata.page_count=%zu", names[n],
                          view.metadata_pages);
                    CHECK(view.fixed_pages == 2u,
                          "%s provider fixed.page_count=%zu", names[n],
                          view.fixed_pages);
                    if (view.fixed_pages == 2u) {
                        QwImagePixels page0;
                        QwImagePixels page1;
                        CHECK(provider_page(&view, 0u, &page0) ==
                                  QW_STATUS_OK,
                              "%s page 0 PNG decodes", names[n]);
                        expect_pixels(&page0, 2u, 1u, QWIMAGE_PIXEL_RGB24,
                                      default_rgb, sizeof(default_rgb),
                                      "P04 provider page 0");
                        qwimage_pixels_release(&page0);
                        CHECK(provider_page(&view, 1u, &page1) ==
                                  QW_STATUS_OK,
                              "%s page 1 PNG decodes", names[n]);
                        expect_pixels(&page1, 2u, 1u, QWIMAGE_PIXEL_RGB24,
                                      frame1_rgb, sizeof(frame1_rgb),
                                      "P04 provider page 1 (red, blue)");
                        qwimage_pixels_release(&page1);
                    }
                }
                provider_free(&view);
            }
        }
        free(bytes);
    }
    CHECK(frame1_bytes[0] != NULL && frame1_bytes[1] != NULL &&
              memcmp(frame1_bytes[0], frame1_bytes[1], 6u) == 0,
          "1-fdAT and 2-fdAT second frames are byte-identical");
    free(frame1_bytes[0]);
    free(frame1_bytes[1]);
    printf("apng P04: 1-fdAT/2-fdAT second frame 2x1 red+blue, provider pages "
           "ok\n");
}

/* ----------------------------------------- blend / dispose / transparent -- */

static void test_composition_cases(void)
{
    static const uint8_t red2x1[8] = {255u, 0u, 0u, 255u, 255u, 0u, 0u,
                                      255u};
    static const uint8_t blue[4] = {0u, 0u, 255u, 255u};
    static const uint8_t green[4] = {0u, 255u, 0u, 255u};
    static const uint8_t blue128[4] = {0u, 0u, 255u, 128u};
    static const uint8_t clear[4] = {0u, 0u, 0u, 0u};
    static const uint8_t white0[4] = {255u, 255u, 255u, 0u};
    static const uint8_t red2x2[16] = {
        255u, 0u, 0u, 255u, 255u, 0u, 0u, 255u,
        255u, 0u, 0u, 255u, 255u, 0u, 0u, 255u};
    static const uint8_t transp0[8] = {10u, 20u, 30u, 0u, 200u, 100u, 50u,
                                       255u};
    static const uint8_t red_blue[16] = {
        255u, 0u, 0u, 255u, 127u, 0u, 128u, 255u,
        255u, 0u, 0u, 255u, 255u, 0u, 0u, 255u};
    static const uint8_t green_blue[16] = {
        0u, 255u, 0u, 255u, 127u, 0u, 128u, 255u,
        255u, 0u, 0u, 255u, 255u, 0u, 0u, 255u};
    static const uint8_t bg1[8] = {255u, 0u, 0u, 255u, 0u, 0u, 255u, 255u};
    static const uint8_t bg2[8] = {0u, 255u, 0u, 255u, 0u, 0u, 0u, 0u};
    static const uint8_t prev2[8] = {0u, 255u, 0u, 255u, 255u, 0u, 0u, 255u};
    static const uint8_t trans2[8] = {255u, 255u, 255u, 0u, 200u, 100u, 50u,
                                      255u};
    static const TestApngFrame over_frames[3] = {
        {2u, 2u, 0u, 0u, 0u, 0u, red2x2},
        {1u, 1u, 1u, 0u, 0u, 1u, blue128},
        {1u, 1u, 0u, 0u, 0u, 0u, green},
    };
    static const TestApngFrame bg_frames[3] = {
        {2u, 1u, 0u, 0u, 0u, 0u, red2x1},
        {1u, 1u, 1u, 0u, 1u, 0u, blue},
        {1u, 1u, 0u, 0u, 0u, 1u, green},
    };
    static const TestApngFrame prev_frames[3] = {
        {2u, 1u, 0u, 0u, 0u, 0u, red2x1},
        {1u, 1u, 1u, 0u, 2u, 0u, blue},
        {1u, 1u, 0u, 0u, 0u, 1u, green},
    };
    static const TestApngFrame transp_frames[3] = {
        {2u, 1u, 0u, 0u, 0u, 0u, transp0},
        {1u, 1u, 0u, 0u, 0u, 1u, clear},
        {1u, 1u, 0u, 0u, 0u, 0u, white0},
    };
    TestApngSpec spec;
    uint8_t *bytes;
    size_t size = 0u;
    size_t count = 0u;
    QwImagePixels image;
    QwStatus status;
    int variant;

    /* OVER blend over opaque, with hand computed Quirewise Pixel source-over result
     * (127,0,128,255) for blue@128 over red. */
    for (variant = 0; variant < 2; ++variant) {
        memset(&spec, 0, sizeof(spec));
        spec.color_type = 6u;
        spec.canvas_w = 2u;
        spec.canvas_h = 2u;
        spec.frames = over_frames;
        spec.frame_count = 3u;
        spec.default_is_frame0 = 1;
        spec.split_fdat = variant;
        bytes = build_apng(&spec, &size);
        CHECK(bytes != NULL, "build over APNG variant=%d", variant);
        if (bytes == NULL) {
            continue;
        }
        CHECK(qwimage_pixels_frame_count(bytes, size, &count) ==
                      QW_STATUS_OK &&
                  count == 3u,
              "over variant=%d frame_count=%zu", variant, count);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 1u, &image);
        CHECK(status == QW_STATUS_OK, "over frame 1 status=%d", (int)status);
        expect_pixels(&image, 2u, 2u, QWIMAGE_PIXEL_RGBA32, red_blue,
                      sizeof(red_blue), "OVER blend frame 1");
        qwimage_pixels_release(&image);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 2u, &image);
        CHECK(status == QW_STATUS_OK, "over frame 2 status=%d", (int)status);
        expect_pixels(&image, 2u, 2u, QWIMAGE_PIXEL_RGBA32, green_blue,
                      sizeof(green_blue), "OVER+SOURCE frame 2");
        qwimage_pixels_release(&image);
        /* Re-decode frame 1 after frame 2 (backward random access). */
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 1u, &image);
        CHECK(status == QW_STATUS_OK, "over replay frame 1 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 2u, QWIMAGE_PIXEL_RGBA32, red_blue,
                      sizeof(red_blue), "OVER replay frame 1");
        qwimage_pixels_release(&image);
        free(bytes);
    }

    /* dispose BACKGROUND: frame 1's rectangle is cleared before frame 2. */
    for (variant = 0; variant < 2; ++variant) {
        memset(&spec, 0, sizeof(spec));
        spec.color_type = 6u;
        spec.canvas_w = 2u;
        spec.canvas_h = 1u;
        spec.frames = bg_frames;
        spec.frame_count = 3u;
        spec.default_is_frame0 = 1;
        spec.split_fdat = variant;
        bytes = build_apng(&spec, &size);
        CHECK(bytes != NULL, "build background APNG variant=%d", variant);
        if (bytes == NULL) {
            continue;
        }
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 1u, &image);
        CHECK(status == QW_STATUS_OK, "background frame 1 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, bg1, sizeof(bg1),
                      "BACKGROUND frame 1");
        qwimage_pixels_release(&image);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 2u, &image);
        CHECK(status == QW_STATUS_OK, "background frame 2 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, bg2, sizeof(bg2),
                      "BACKGROUND frame 2");
        qwimage_pixels_release(&image);
        free(bytes);
    }

    /* dispose PREVIOUS: frame 1's rectangle reverts to its pre-render state
     * (red) before frame 2, distinct from BACKGROUND (transparent). */
    for (variant = 0; variant < 2; ++variant) {
        memset(&spec, 0, sizeof(spec));
        spec.color_type = 6u;
        spec.canvas_w = 2u;
        spec.canvas_h = 1u;
        spec.frames = prev_frames;
        spec.frame_count = 3u;
        spec.default_is_frame0 = 1;
        spec.split_fdat = variant;
        bytes = build_apng(&spec, &size);
        CHECK(bytes != NULL, "build previous APNG variant=%d", variant);
        if (bytes == NULL) {
            continue;
        }
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 1u, &image);
        CHECK(status == QW_STATUS_OK, "previous frame 1 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, bg1, sizeof(bg1),
                      "PREVIOUS frame 1");
        qwimage_pixels_release(&image);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 2u, &image);
        CHECK(status == QW_STATUS_OK, "previous frame 2 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, prev2,
                      sizeof(prev2), "PREVIOUS frame 2");
        qwimage_pixels_release(&image);
        free(bytes);
    }

    /* Transparency: SOURCE keeps non-zero RGB with A=0; OVER of a fully
     * transparent pixel leaves the destination bit-exact. */
    memset(&spec, 0, sizeof(spec));
    spec.color_type = 6u;
    spec.canvas_w = 2u;
    spec.canvas_h = 1u;
    spec.frames = transp_frames;
    spec.frame_count = 3u;
    spec.default_is_frame0 = 1;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build transparent APNG");
    if (bytes != NULL) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 0u, &image);
        CHECK(status == QW_STATUS_OK, "transparent frame 0 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, transp0,
                      sizeof(transp0), "transparent frame 0");
        qwimage_pixels_release(&image);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 1u, &image);
        CHECK(status == QW_STATUS_OK, "transparent OVER frame 1 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, transp0,
                      sizeof(transp0), "OVER transparent leaves dst");
        qwimage_pixels_release(&image);
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 2u, &image);
        CHECK(status == QW_STATUS_OK, "transparent SOURCE frame 2 status=%d",
              (int)status);
        expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, trans2,
                      sizeof(trans2), "SOURCE transparent pixel");
        qwimage_pixels_release(&image);
        free(bytes);
    }
    (void)blue;
    printf("apng composition: blend SOURCE/OVER, dispose NONE/BACKGROUND/"
           "PREVIOUS, transparency and fdAT splitting passed\n");
}

/* ------------------------- default image not part of the animation ---------- */

static void test_default_not_in_animation(void)
{
    static const uint8_t default_rgb[6] = {255u, 0u, 0u, 255u, 0u, 0u};
    static const uint8_t f0_rgba[8] = {0u, 255u, 0u, 255u, 0u, 0u, 0u, 0u};
    static const uint8_t f1_rgb[6] = {0u, 255u, 0u, 0u, 0u, 255u};
    static const uint8_t pix_green[3] = {0u, 255u, 0u};
    static const uint8_t pix_blue[3] = {0u, 0u, 255u};
    static const TestApngFrame frames[2] = {
        {1u, 1u, 0u, 0u, 0u, 0u, pix_green},
        {1u, 1u, 1u, 0u, 0u, 0u, pix_blue},
    };
    TestApngSpec spec;
    uint8_t *bytes;
    size_t size = 0u;
    size_t count = 0u;
    QwImagePixels image;
    ProviderView view;
    QwStatus status;

    memset(&spec, 0, sizeof(spec));
    spec.color_type = 2u;
    spec.canvas_w = 2u;
    spec.canvas_h = 1u;
    spec.frames = frames;
    spec.frame_count = 2u;
    spec.default_pixels = default_rgb;
    spec.default_is_frame0 = 0;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build default-not-in-animation APNG");
    if (bytes == NULL) {
        return;
    }
    CHECK(qwimage_pixels_frame_count(bytes, size, &count) == QW_STATUS_OK &&
              count == 2u,
          "default-not-in-animation frame_count=%zu", count);
    /* Default image stays the static PNG default: red-red. */
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(bytes, size, &image);
    CHECK(status == QW_STATUS_OK, "default decode status=%d", (int)status);
    expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGB24, default_rgb,
                  sizeof(default_rgb), "default image (not in animation)");
    qwimage_pixels_release(&image);
    /* Frame 0 is the first animation frame: green over the transparent canvas
     * leaves the second pixel transparent, so the output is RGBA32. */
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, 0u, &image);
    CHECK(status == QW_STATUS_OK, "not-in-animation frame 0 status=%d",
          (int)status);
    expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGBA32, f0_rgba,
                  sizeof(f0_rgba), "not-in-animation frame 0");
    qwimage_pixels_release(&image);
    /* Frame 1 fills the canvas: green, blue, fully opaque -> RGB24. */
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, 1u, &image);
    CHECK(status == QW_STATUS_OK, "not-in-animation frame 1 status=%d",
          (int)status);
    expect_pixels(&image, 2u, 1u, QWIMAGE_PIXEL_RGB24, f1_rgb,
                  sizeof(f1_rgb), "not-in-animation frame 1");
    qwimage_pixels_release(&image);
    /* Provider pages: page 0 RGBA, page 1 RGB; metadata matches. */
    status = provider_read(bytes, size, NULL, &view);
    CHECK(status == QW_STATUS_OK, "not-in-animation provider status=%d",
          (int)status);
    if (status == QW_STATUS_OK) {
        QwImagePixels page0;
        QwImagePixels page1;
        CHECK(view.has_metadata_pages && view.metadata_pages == 2u &&
                  view.fixed_pages == 2u,
              "not-in-animation provider pages metadata=%zu fixed=%zu",
              view.metadata_pages, view.fixed_pages);
        CHECK(provider_page(&view, 0u, &page0) == QW_STATUS_OK,
              "not-in-animation page 0 PNG");
        expect_pixels(&page0, 2u, 1u, QWIMAGE_PIXEL_RGBA32, f0_rgba,
                      sizeof(f0_rgba), "not-in-animation provider page 0");
        qwimage_pixels_release(&page0);
        CHECK(provider_page(&view, 1u, &page1) == QW_STATUS_OK,
              "not-in-animation page 1 PNG");
        expect_pixels(&page1, 2u, 1u, QWIMAGE_PIXEL_RGB24, f1_rgb,
                      sizeof(f1_rgb), "not-in-animation provider page 1");
        qwimage_pixels_release(&page1);
    }
    provider_free(&view);
    free(bytes);
    printf("apng default image: static default kept, frame 0 = first animation "
           "frame passed\n");
}

/* ------------------------------- whole-frame APNG and order consistency -- */

static void test_whole_frame_apng(void)
{
    static const char *const order_names[3] = {"forward", "reverse", "skip"};
    static const size_t orders[3][3] = {{0u, 1u, 2u}, {2u, 1u, 0u},
                                        {2u, 0u, 1u}};
    size_t size = 0u;
    size_t reference_size = 0u;
    uint8_t *bytes = load_fixture("apng_3frame_16x8.apng", &size);
    uint8_t *reference = load_fixture("apng_3frame_16x8.apng.rgb24",
                                      &reference_size);
    size_t count = 0u;
    uint8_t *frame_bytes[3] = {NULL, NULL, NULL};
    size_t frame_sizes[3] = {0u, 0u, 0u};
    QwImagePixels image;
    ProviderView view;
    QwStatus status;
    size_t i;

    CHECK(bytes != NULL && size > 0u, "3-frame APNG fixture");
    CHECK(reference != NULL && reference_size == 16u * 8u * 3u,
          "3-frame reference size=%zu", reference_size);
    if (bytes == NULL || size == 0u) {
        free(bytes);
        free(reference);
        return;
    }
    CHECK(qwimage_pixels_frame_count(bytes, size, &count) == QW_STATUS_OK &&
              count == 3u,
          "3-frame frame_count=%zu", count);
    for (i = 0u; i < 3u; ++i) {
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, i, &image);
        CHECK(status == QW_STATUS_OK, "3-frame frame %zu status=%d", i,
              (int)status);
        CHECK(image.width == 16u && image.height == 8u &&
                  image.format == QWIMAGE_PIXEL_RGB24 &&
                  image.size == 16u * 8u * 3u,
              "3-frame frame %zu shape", i);
        if (i == 0u && reference != NULL && image.pixels != NULL) {
            CHECK(memcmp(image.pixels, reference, reference_size) == 0,
                  "frame 0 matches the .rgb24 reference");
        }
        if (image.pixels != NULL) {
            frame_bytes[i] = (uint8_t *)malloc(image.size);
            frame_sizes[i] = image.size;
            if (frame_bytes[i] != NULL) {
                memcpy(frame_bytes[i], image.pixels, image.size);
            }
        }
        qwimage_pixels_release(&image);
    }
    /* Default image equals frame 0 for this layout. */
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(bytes, size, &image);
    CHECK(status == QW_STATUS_OK && reference != NULL &&
              image.pixels != NULL &&
              memcmp(image.pixels, reference, reference_size) == 0,
          "default decode equals frame 0 reference");
    qwimage_pixels_release(&image);

    /* Order, reverse and skip produce identical per-index bytes. */
    for (i = 0u; i < 3u; ++i) {
        size_t k;
        for (k = 0u; k < 3u; ++k) {
            QwImagePixels page;
            memset(&page, 0, sizeof(page));
            status = qwimage_pixels_decode_frame(bytes, size, orders[i][k],
                                                 &page);
            CHECK(status == QW_STATUS_OK, "%s order frame %zu",
                  order_names[i], orders[i][k]);
            CHECK(frame_bytes[orders[i][k]] != NULL &&
                      page.pixels != NULL &&
                      page.size == frame_sizes[orders[i][k]] &&
                      memcmp(page.pixels, frame_bytes[orders[i][k]],
                             page.size) == 0,
                  "%s order frame %zu bytes", order_names[i],
                  orders[i][k]);
            qwimage_pixels_release(&page);
        }
    }

    /* Provider pages correspond one-to-one with the indexed frames. */
    status = provider_read(bytes, size, NULL, &view);
    CHECK(status == QW_STATUS_OK, "3-frame provider status=%d", (int)status);
    if (status == QW_STATUS_OK) {
        CHECK(view.has_metadata_pages && view.metadata_pages == 3u &&
                  view.fixed_pages == 3u,
              "3-frame provider pages metadata=%zu fixed=%zu",
              view.metadata_pages, view.fixed_pages);
        if (view.fixed_pages == 3u) {
            for (i = 0u; i < 3u; ++i) {
                QwImagePixels page;
                CHECK(provider_page(&view, i, &page) == QW_STATUS_OK,
                      "3-frame page %zu PNG", i);
                CHECK(page.pixels != NULL &&
                          page.size == frame_sizes[i] &&
                          memcmp(page.pixels, frame_bytes[i], page.size) == 0,
                      "3-frame page %zu equals indexed frame", i);
                qwimage_pixels_release(&page);
            }
        }
    }
    provider_free(&view);

    /* Page range {0,1}: metadata and fixed pages both 2. */
    {
        QwSource source;
        QwReadOptions options;
        QwDocument *document = NULL;
        QwStatus range_status;
        qw_read_options_init(&options);
        options.page_first = 0u;
        options.page_last = 1u;
        options.has_page_range = 1;
        range_status = qw_source_memory(bytes, size, &source);
        if (range_status == QW_STATUS_OK) {
            range_status = qw_read(&source, &options, &document, NULL);
            qw_source_close(&source);
        }
        CHECK(range_status == QW_STATUS_OK && document != NULL,
              "3-frame page range status=%d", (int)range_status);
        if (document != NULL) {
            const QwFixedView *fixed = qw_document_fixed(document);
            const QwMetadata *metadata = qw_document_metadata(document);
            CHECK(fixed != NULL && fixed->page_count == 2u &&
                      metadata != NULL && metadata->has_page_count &&
                      metadata->page_count == 2u,
                  "3-frame page range pages");
            qw_document_free(document);
        }
    }

    for (i = 0u; i < 3u; ++i) {
        free(frame_bytes[i]);
    }
    free(bytes);
    free(reference);
    printf("apng whole-frame 3-frame: reference, order/reverse/skip, provider "
           "and page range passed\n");
}

/* ------------------------------------------- corrupt and inconsistent APNG -- */

static void expect_apng_error(const uint8_t *bytes, size_t size,
                              const char *label)
{
    QwImagePixels image;
    ProviderView view;
    size_t count = 99u;
    QwStatus status;
    status = qwimage_pixels_frame_count(bytes, size, &count);
    CHECK(status != QW_STATUS_OK && count == 0u,
          "%s frame_count must fail (status=%d count=%zu)", label,
          (int)status, count);
    memset(&image, 0x5A, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, 0u, &image);
    CHECK(status != QW_STATUS_OK && zeros(&image),
          "%s decode_frame(0) must fail (status=%d)", label, (int)status);
    status = provider_read(bytes, size, "apng", &view);
    CHECK(status != QW_STATUS_OK,
          "%s provider read must fail (status=%d)", label, (int)status);
    provider_free(&view);
}

static void test_corrupt_and_inconsistent(void)
{
    static const uint8_t red2x1[8] = {255u, 0u, 0u, 255u, 255u, 0u, 0u,
                                      255u};
    static const uint8_t green[4] = {0u, 255u, 0u, 255u};
    static const TestApngFrame frames[2] = {
        {2u, 1u, 0u, 0u, 0u, 0u, red2x1},
        {1u, 1u, 1u, 0u, 0u, 0u, green},
    };
    TestApngSpec spec;
    uint8_t *bytes;
    size_t size = 0u;
    QwImagePixels image;
    QwStatus status;

    memset(&spec, 0, sizeof(spec));
    spec.color_type = 6u;
    spec.canvas_w = 2u;
    spec.canvas_h = 1u;
    spec.frames = frames;
    spec.frame_count = 2u;
    spec.default_is_frame0 = 1;

    /* acTL says 3 frames, actual 2: page count and frame access must fail,
     * while the static default image remains decodable (PNG default image). */
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build mismatch base");
    if (bytes != NULL) {
        uint8_t *mutated = (uint8_t *)malloc(size);
        if (mutated != NULL) {
            memcpy(mutated, bytes, size);
            CHECK(patch_actl_frames(mutated, size, 3u),
                  "patch acTL num_frames=3");
            expect_apng_error(mutated, size, "acTL 3 vs 2 fcTL");
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode(mutated, size, &image);
            CHECK(status == QW_STATUS_OK && image.width == 2u &&
                      image.height == 1u,
                  "default PNG image still decodes when page count fails "
                  "(status=%d)", (int)status);
            qwimage_pixels_release(&image);
            free(mutated);
        }
        free(bytes);
    }

    /* acTL says 1 frame, actual 2. */
    bytes = build_apng(&spec, &size);
    if (bytes != NULL) {
        CHECK(patch_actl_frames(bytes, size, 1u), "patch acTL num_frames=1");
        expect_apng_error(bytes, size, "acTL 1 vs 2 fcTL");
        free(bytes);
    }

    /* acTL says 2, actual 1 fcTL. */
    spec.frame_count = 1u;
    spec.actl_frames = 2u;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build 1 fcTL / 2 acTL");
    if (bytes != NULL) {
        expect_apng_error(bytes, size, "acTL 2 vs 1 fcTL");
        free(bytes);
    }
    spec.frame_count = 2u;
    spec.actl_frames = 0u;

    /* Truncated inside the last fdAT. */
    bytes = build_apng(&spec, &size);
    if (bytes != NULL) {
        expect_apng_error(bytes, size - 10u, "truncated fdAT");
        free(bytes);
    }

    /* Missing IEND. */
    bytes = build_apng(&spec, &size);
    if (bytes != NULL) {
        expect_apng_error(bytes, size - 12u, "missing IEND");
        free(bytes);
    }

    /* Corrupt chunk CRC (last byte of the last fdAT CRC flipped). */
    bytes = build_apng(&spec, &size);
    if (bytes != NULL) {
        bytes[size - 13u] ^= 0xFFu;
        expect_apng_error(bytes, size, "corrupt fdAT CRC");
        free(bytes);
    }

    /* Missing data for the last frame. */
    spec.omit_last_data = 1;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build omit last fdAT");
    if (bytes != NULL) {
        expect_apng_error(bytes, size, "missing last frame data");
        free(bytes);
    }
    spec.omit_last_data = 0;

    /* Non-contiguous fcTL sequence number. */
    spec.corrupt_fctl_seq = 1;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build bad fcTL sequence");
    if (bytes != NULL) {
        expect_apng_error(bytes, size, "bad fcTL sequence");
        free(bytes);
    }
    spec.corrupt_fctl_seq = 0;

    /* Non-contiguous fdAT sequence number. */
    spec.corrupt_fdat_seq = 1;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build bad fdAT sequence");
    if (bytes != NULL) {
        expect_apng_error(bytes, size, "bad fdAT sequence");
        free(bytes);
    }
    spec.corrupt_fdat_seq = 0;

    printf("apng corrupt: acTL/fcTL mismatch, truncation, CRC, sequence, "
           "missing data and provider errors passed\n");
}

/* --------------------------------------------------------- resource limits -- */

static void test_resource_limits(void)
{
    static const uint8_t red2x2[16] = {
        255u, 0u, 0u, 255u, 255u, 0u, 0u, 255u,
        255u, 0u, 0u, 255u, 255u, 0u, 0u, 255u};
    static const uint8_t red1x1[4] = {255u, 0u, 0u, 255u};
    static const TestApngFrame two_frames[2] = {
        {2u, 2u, 0u, 0u, 0u, 0u, red2x2},
        {1u, 1u, 1u, 1u, 0u, 0u, red1x1},
    };
    static const TestApngFrame one_1x1[1] = {{1u, 1u, 0u, 0u, 0u, 0u, red1x1}};
    static const TestApngFrame one_2x2[1] = {{2u, 2u, 0u, 0u, 0u, 0u, red2x2}};
    TestApngSpec spec;
    uint8_t *bytes;
    size_t size = 0u;
    size_t count = 0u;
    QwStatus status;
    QwImagePixels image;
    ProviderView view;

    /* Canvas pixel limit: 5000x5000 = 25,000,000 > 20,000,000. */
    memset(&spec, 0, sizeof(spec));
    spec.color_type = 6u;
    spec.canvas_w = 5000u;
    spec.canvas_h = 5000u;
    spec.frames = one_2x2;
    spec.frame_count = 1u;
    spec.default_is_frame0 = 1;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build 5000x5000 APNG");
    if (bytes != NULL) {
        CHECK(qwimage_pixels_frame_count(bytes, size, &count) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT,
              "canvas pixel limit frame_count");
        memset(&image, 0x5A, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 0u, &image);
        CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && zeros(&image),
              "canvas pixel limit decode_frame (status=%d)", (int)status);
        status = provider_read(bytes, size, "apng", &view);
        CHECK(status != QW_STATUS_OK, "canvas pixel limit provider");
        provider_free(&view);
        free(bytes);
    }

    /* Canvas dimension limit: 40000 > 32768. */
    spec.canvas_w = 40000u;
    spec.canvas_h = 1u;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build 40000x1 APNG");
    if (bytes != NULL) {
        CHECK(qwimage_pixels_frame_count(bytes, size, &count) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT,
              "canvas dimension limit frame_count");
        free(bytes);
    }

    /* Frame count limit: acTL says 4097 > 4096. */
    memset(&spec, 0, sizeof(spec));
    spec.color_type = 6u;
    spec.canvas_w = 1u;
    spec.canvas_h = 1u;
    spec.frames = one_1x1;
    spec.frame_count = 1u;
    spec.default_is_frame0 = 1;
    spec.actl_frames = 4097u;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build 4097-frame APNG");
    if (bytes != NULL) {
        CHECK(qwimage_pixels_frame_count(bytes, size, &count) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT,
              "frame count limit frame_count");
        memset(&image, 0x5A, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, 0u, &image);
        CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && zeros(&image),
              "frame count limit decode_frame (status=%d)", (int)status);
        free(bytes);
    }

    /* Caller memory/pixel budget on a valid 2x2 RGBA animation. */
    memset(&spec, 0, sizeof(spec));
    spec.color_type = 6u;
    spec.canvas_w = 2u;
    spec.canvas_h = 2u;
    spec.frames = two_frames;
    spec.frame_count = 2u;
    spec.default_is_frame0 = 1;
    bytes = build_apng(&spec, &size);
    CHECK(bytes != NULL, "build budget APNG");
    if (bytes != NULL) {
        QwImagePixelsDecodeOptions options;
        qwimage_pixels_decode_options_init(&options);
        options.max_decoded_bytes = 8u;
        memset(&image, 0x5A, sizeof(image));
        status = qwimage_pixels_decode_frame_ex(bytes, size, 0u, &image,
                                                &options);
        CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && zeros(&image),
              "max_decoded_bytes budget (status=%d)", (int)status);
        qwimage_pixels_decode_options_init(&options);
        options.max_pixels = 3u;
        memset(&image, 0x5A, sizeof(image));
        status = qwimage_pixels_decode_frame_ex(bytes, size, 1u, &image,
                                                &options);
        CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && zeros(&image),
              "max_pixels budget (status=%d)", (int)status);
        qwimage_pixels_decode_options_init(&options);
        options.max_pixels = 4u;
        options.max_decoded_bytes = 16u;
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame_ex(bytes, size, 1u, &image,
                                                &options);
        CHECK(status == QW_STATUS_OK && image.width == 2u &&
                  image.height == 2u && image.size == 16u,
              "exact budget succeeds (status=%d)", (int)status);
        qwimage_pixels_release(&image);
        free(bytes);
    }
    printf("apng limits: canvas pixels/dimensions, 4096 frames, caller "
           "memory/pixel budget passed\n");
}

int main(void)
{
    QwError error;
    memset(&error, 0, sizeof(error));
    if (quirewise_image_register(&error) != QW_STATUS_OK) {
        printf("FAIL: cannot register the image provider\n");
        return 1;
    }
    test_p04_fixtures();
    test_composition_cases();
    test_default_not_in_animation();
    test_whole_frame_apng();
    test_corrupt_and_inconsistent();
    test_resource_limits();
    qw_registry_clear();
    if (failures != 0) {
        printf("%d APNG compose check(s) failed\n", failures);
        return 1;
    }
    printf("apng compose: %d checks passed\n", checks);
    return 0;
}
