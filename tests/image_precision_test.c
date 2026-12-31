/* M8-A G3: Image 16-bit native raster, lossless 16-bit edit session, explicit
 * 8-bit down-conversion report, metadata/colour retain-remove-embed and APNG
 * write scheduling (8-bit and 16-bit).  Format rules are exercised through the
 * PNG library read-back where an independent structure check is needed. */
#include <quirewise/image/apng_write.h>
#include <quirewise/image/metadata.h>
#include <quirewise/image/pixels.h>
#include <quirewise/image/precision.h>
#include <quirewise/png/png.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg);     \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static size_t channels_of(QwImagePixels16Format f)
{
    switch (f) {
    case QWIMAGE_PIXELS16_GRAY16: return 1;
    case QWIMAGE_PIXELS16_GRAY_ALPHA32: return 2;
    case QWIMAGE_PIXELS16_RGB48: return 3;
    case QWIMAGE_PIXELS16_RGBA64: return 4;
    default: return 0;
    }
}

static uint16_t pattern(uint32_t x, uint32_t y, size_t c)
{
    uint32_t v = (x * 4099u + y * 2053u + (uint32_t)c * 7919u) & 0xFFFFu;
    if ((x + y + c) % 11u == 0u) v = 0u;
    if ((x * 3u + y + c) % 13u == 0u) v = 65535u;
    return (uint16_t)v;
}

static void fill16(QwImagePixels16 *img, uint32_t w, uint32_t h,
                   QwImagePixels16Format fmt)
{
    size_t ch = channels_of(fmt);
    uint32_t x, y;
    size_t c;
    memset(img, 0, sizeof(*img));
    img->width = w;
    img->height = h;
    img->format = fmt;
    img->count = (size_t)w * h * ch;
    img->stride = (size_t)w * ch;
    img->samples = (uint16_t *)malloc(img->count * sizeof(uint16_t));
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x)
            for (c = 0; c < ch; ++c)
                img->samples[(size_t)y * img->stride + (size_t)x * ch + c] =
                    pattern(x, y, c);
}

static int samples_equal(const QwImagePixels16 *a, const QwImagePixels16 *b)
{
    return a->width == b->width && a->height == b->height &&
           a->format == b->format && a->count == b->count &&
           a->stride == b->stride &&
           memcmp(a->samples, b->samples, a->count * sizeof(uint16_t)) == 0;
}

static uint8_t *read_file(const char *name, size_t *out_size)
{
#ifndef QUIREWISE_IMAGE_PRECISION_DATA_DIR
#define QUIREWISE_IMAGE_PRECISION_DATA_DIR "."
#endif
    char path[1024];
    FILE *f;
    uint8_t *buf;
    long size;
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_PRECISION_DATA_DIR, name);
    f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0) {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)size);
    if (buf && fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    *out_size = (size_t)size;
    return buf;
}

static void test_16bit_roundtrip(void)
{
    static const QwImagePixels16Format formats[] = {
        QWIMAGE_PIXELS16_GRAY16, QWIMAGE_PIXELS16_GRAY_ALPHA32,
        QWIMAGE_PIXELS16_RGB48, QWIMAGE_PIXELS16_RGBA64};
    size_t i;
    for (i = 0; i < sizeof(formats) / sizeof(formats[0]); ++i) {
        QwImagePixels16 src, back;
        uint8_t *png = NULL;
        size_t png_size = 0;
        fill16(&src, 9, 7, formats[i]);
        CHECK(qwimage_pixels16_probe(NULL, 0) == 0, "probe NULL");
        CHECK(qwimage_pixels16_encode(&src, "png", &png, &png_size) == QW_STATUS_OK,
              "encode 16-bit png");
        CHECK(png != NULL && png_size > 0, "encoded bytes");
        CHECK(qwimage_pixels16_probe(png, png_size) == 1, "probe 16-bit");
        memset(&back, 0, sizeof(back));
        CHECK(qwimage_pixels16_decode(png, png_size, &back) == QW_STATUS_OK,
              "decode 16-bit png");
        CHECK(samples_equal(&src, &back), "16-bit roundtrip exact");
        {
            QwPngImage16 raw;
            QwStatus st;
            memset(&raw, 0, sizeof(raw));
            st = qwpng_decode16(png, png_size, &raw);
            CHECK(st == QW_STATUS_OK && raw.width == 9 && raw.height == 7 &&
                      raw.count == src.count &&
                      memcmp(raw.samples, src.samples,
                             src.count * sizeof(uint16_t)) == 0,
                  "independent PNG decode exact");
            qwpng_image16_release(&raw);
        }
        qwimage_pixels16_release(&src);
        qwimage_pixels16_release(&back);
        qwimage_pixels_buffer_release(png);
    }
    /* Non-16-bit PNG and non-PNG are rejected by the native path. */
    {
        QwImagePixels g;
        uint8_t *png8 = NULL;
        size_t png8_size = 0;
        QwImagePixels16 out;
        memset(&g, 0, sizeof(g));
        g.width = 4; g.height = 3; g.format = QWIMAGE_PIXEL_GRAY8;
        g.stride = 4; g.size = 12;
        g.pixels = (uint8_t *)malloc(12);
        memset(g.pixels, 128, 12);
        CHECK(qwimage_pixels_encode(&g, QWIMAGE_ENCODE_PNG, &png8, &png8_size) ==
                  QW_STATUS_OK, "encode 8-bit PNG");
        CHECK(qwimage_pixels16_probe(png8, png8_size) == 0, "probe 8-bit = 0");
        CHECK(qwimage_pixels16_decode(png8, png8_size, &out) ==
                  QW_STATUS_ERR_UNSUPPORTED, "16-bit path rejects 8-bit PNG");
        CHECK(out.samples == NULL && out.count == 0, "failed decode zeroed");
        free(g.pixels);
        qwimage_pixels_buffer_release(png8);
    }
    {
        QwImagePixels16 out;
        CHECK(qwimage_pixels16_decode("not a png", 9, &out) ==
                  QW_STATUS_ERR_UNSUPPORTED || qwimage_pixels16_decode("not a png", 9, &out) ==
                  QW_STATUS_ERR_FORMAT, "16-bit path rejects non-PNG");
    }
}

static void test_16bit_trns_promotion(void)
{
    uint16_t samples[4] = {0u, 1234u, 65535u, 32768u};
    uint8_t *png;
    size_t bound = qwpng_gray16_trns_bound(2, 2);
    size_t png_size = 0;
    QwImagePixels16 decoded;
    CHECK(bound > 0, "gray16 trns bound");
    png = (uint8_t *)malloc(bound);
    CHECK(qwpng_encode_gray16_trns(samples, 2, 2, 1234u, png, bound, &png_size) ==
              QW_STATUS_OK, "encode gray16 trns");
    CHECK(qwimage_pixels16_decode(png, png_size, &decoded) == QW_STATUS_OK,
          "decode gray16 trns");
    CHECK(decoded.format == QWIMAGE_PIXELS16_RGBA64 && decoded.count == 16,
          "gray16 trns promoted to RGBA64");
    if (decoded.format == QWIMAGE_PIXELS16_RGBA64) {
        size_t i;
        for (i = 0; i < 4; ++i) {
            uint16_t g = decoded.samples[i * 4 + 0];
            uint16_t a = decoded.samples[i * 4 + 3];
            CHECK(g == samples[i], "gray value preserved");
            CHECK(a == (samples[i] == 1234u ? 0u : 65535u), "trns alpha 0/65535");
        }
    }
    qwimage_pixels16_release(&decoded);
    free(png);
}

static void test_region_rotate(void)
{
    QwImagePixels16 src, region, rot, back;
    fill16(&src, 9, 7, QWIMAGE_PIXELS16_RGB48);
    CHECK(qwimage_pixels16_region(&src, 2, 1, 4, 3, &region) == QW_STATUS_OK,
          "region");
    CHECK(region.width == 4 && region.height == 3 &&
              region.samples[(size_t)1 * region.stride + 3] ==
                  src.samples[(size_t)2 * src.stride + (size_t)(2 + 1) * 3],
          "region pixel mapping");
    qwimage_pixels16_release(&region);
    CHECK(qwimage_pixels16_region(&src, 7, 0, 4, 3, &region) ==
              QW_STATUS_ERR_INVALID_ARGUMENT, "region out of bounds");
    CHECK(qwimage_pixels16_rotate(&src, 1, &rot) == QW_STATUS_OK, "rotate 90");
    CHECK(rot.width == 7 && rot.height == 9, "rotate 90 dims");
    CHECK(qwimage_pixels16_rotate(&rot, 3, &back) == QW_STATUS_OK, "rotate back");
    CHECK(samples_equal(&src, &back), "rotate 90 + 270 exact");
    qwimage_pixels16_release(&rot);
    qwimage_pixels16_release(&back);
    CHECK(qwimage_pixels16_rotate(&src, 2, &rot) == QW_STATUS_OK, "rotate 180");
    CHECK(qwimage_pixels16_rotate(&rot, 2, &back) == QW_STATUS_OK, "rotate 180 back");
    CHECK(samples_equal(&src, &back), "rotate 180 + 180 exact");
    qwimage_pixels16_release(&rot);
    qwimage_pixels16_release(&back);
    qwimage_pixels16_release(&src);
}

static void test_edit_session(void)
{
    QwImagePixels16 src;
    uint8_t *png = NULL;
    size_t png_size = 0;
    QwImagePixels16Edit *edit = NULL;
    QwImagePixels16EditInfo info;
    QwImagePixels16 cur, orig, reopened, region;
    void *orig_png = NULL;
    size_t orig_png_size = 0;
    uint8_t *png2 = NULL;
    size_t png2_size = 0;
    fill16(&src, 9, 7, QWIMAGE_PIXELS16_RGBA64);
    CHECK(qwimage_pixels16_encode(&src, "png", &png, &png_size) == QW_STATUS_OK,
          "encode source");
    CHECK(qwimage_pixels16_edit_create_from_png(png, png_size, &edit) ==
              QW_STATUS_OK && edit != NULL, "edit create from png");
    memset(&info, 0, sizeof(info));
    CHECK(qwimage_pixels16_edit_info(edit, &info) == QW_STATUS_OK, "edit info");
    CHECK(info.width == 9 && info.height == 7 && info.snapshot_count == 1 &&
              info.current_id == 1 && info.can_undo == 0 && info.has_original == 1,
          "initial session state");
    CHECK(qwimage_pixels16_edit_crop(edit, 1, 1, 6, 5) == QW_STATUS_OK, "edit crop");
    CHECK(qwimage_pixels16_edit_rotate(edit, 1) == QW_STATUS_OK, "edit rotate 90");
    CHECK(qwimage_pixels16_edit_info(edit, &info) == QW_STATUS_OK &&
              info.width == 5 && info.height == 6 && info.snapshot_count == 3 &&
              info.current_id == 3 && info.can_undo == 1,
          "after crop+rotate");
    CHECK(qwimage_pixels16_edit_region(edit, 0, 0, 2, 2, &region) == QW_STATUS_OK,
          "edit region");
    /* Unchanged samples stay bit-exact: compare with a manual crop+rotate of
     * the original for the unmodified corner region. */
    {
        QwImagePixels16 cropped, rotated_again;
        CHECK(qwimage_pixels16_region(&src, 1, 1, 6, 5, &cropped) == QW_STATUS_OK,
              "manual crop");
        CHECK(qwimage_pixels16_rotate(&cropped, 1, &rotated_again) == QW_STATUS_OK,
              "manual rotate");
        CHECK(rotated_again.width == 5 && rotated_again.height == 6, "manual dims");
        {
            /* top-left 2x2 region of the edited current state */
            uint32_t yy;
            int same = 1;
            for (yy = 0; yy < 2; ++yy) {
                size_t off_cur = (size_t)yy * region.stride;
                size_t off_exp = (size_t)yy * rotated_again.stride;
                if (memcmp(region.samples + off_cur,
                           rotated_again.samples + off_exp,
                           2 * 4 * sizeof(uint16_t)) != 0)
                    same = 0;
            }
            CHECK(same, "edited region matches manual lossless ops");
        }
        qwimage_pixels16_release(&cropped);
        qwimage_pixels16_release(&rotated_again);
    }
    qwimage_pixels16_release(&region);
    CHECK(qwimage_pixels16_edit_undo(edit) == QW_STATUS_OK, "undo");
    CHECK(qwimage_pixels16_edit_info(edit, &info) == QW_STATUS_OK &&
              info.width == 6 && info.height == 5 && info.snapshot_count == 2 &&
              info.current_id == 2 && info.can_undo == 1, "after undo");
    CHECK(qwimage_pixels16_edit_rotate(edit, 2) == QW_STATUS_OK, "re-edit rotate");
    CHECK(qwimage_pixels16_edit_info(edit, &info) == QW_STATUS_OK &&
              info.width == 6 && info.height == 5 && info.current_id == 4,
          "re-edit new snapshot id");
    CHECK(qwimage_pixels16_edit_current_copy(edit, &cur) == QW_STATUS_OK,
          "current copy");
    CHECK(qwimage_pixels16_edit_original_copy(edit, &orig) == QW_STATUS_OK,
          "original copy");
    CHECK(samples_equal(&orig, &src), "original snapshot equals source");
    CHECK(qwimage_pixels16_edit_original_png_copy(edit, &orig_png, &orig_png_size) ==
              QW_STATUS_OK, "original png copy");
    CHECK(orig_png_size == png_size && memcmp(orig_png, png, png_size) == 0,
          "original encoded bytes retained unchanged");
    CHECK(qwimage_pixels16_edit_encode_png(edit, &png2, &png2_size) == QW_STATUS_OK,
          "encode edited state");
    CHECK(qwimage_pixels16_decode(png2, png2_size, &reopened) == QW_STATUS_OK,
          "reopen edited state");
    CHECK(samples_equal(&cur, &reopened), "reopened edited state exact");
    /* Undo to root then redo-state should be gone; current equals original. */
    CHECK(qwimage_pixels16_edit_undo(edit) == QW_STATUS_OK, "undo again");
    CHECK(qwimage_pixels16_edit_undo(edit) == QW_STATUS_OK, "undo to root");
    CHECK(qwimage_pixels16_edit_undo(edit) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "undo at root rejected");
    {
        QwImagePixels16 root;
        CHECK(qwimage_pixels16_edit_current_copy(edit, &root) == QW_STATUS_OK,
              "root copy");
        CHECK(samples_equal(&root, &src), "undo restores original exactly");
        qwimage_pixels16_release(&root);
    }
    qwimage_pixels16_edit_release(edit);
    qwimage_pixels16_release(&src);
    qwimage_pixels16_release(&cur);
    qwimage_pixels16_release(&orig);
    qwimage_pixels16_release(&reopened);
    free(orig_png);
    qwimage_pixels_buffer_release(png);
    qwimage_pixels_buffer_release(png2);
}

static void test_loss_report(void)
{
    QwImagePixels16 img;
    uint8_t *png = NULL;
    size_t png_size = 0;
    QwImagePixels legacy;
    QwImagePixelsDecodeLoss loss;
    QwImagePixels g;
    uint8_t *png8 = NULL;
    size_t png8_size = 0;

    fill16(&img, 5, 4, QWIMAGE_PIXELS16_RGB48);
    CHECK(qwimage_pixels16_encode(&img, "png", &png, &png_size) == QW_STATUS_OK,
          "encode 16-bit for loss report");
    memset(&loss, 0, sizeof(loss));
    CHECK(qwimage_pixels_decode_loss(png, png_size, &legacy, &loss) == QW_STATUS_OK,
          "legacy decode + loss report");
    CHECK(loss.source_bit_depth == 16 && loss.downconverted_16_to_8 == 1 &&
              loss.source_width == 5 && loss.source_height == 4 &&
              loss.detail != NULL, "16->8 down-conversion reported");
    CHECK(legacy.width == 5 && legacy.height == 4, "legacy raster produced");
    qwimage_pixels_release(&legacy);
    qwimage_pixels16_release(&img);
    qwimage_pixels_buffer_release(png);

    memset(&g, 0, sizeof(g));
    g.width = 3; g.height = 2; g.format = QWIMAGE_PIXEL_RGB24;
    g.stride = 9; g.size = 18; g.pixels = (uint8_t *)malloc(18);
    memset(g.pixels, 200, 18);
    CHECK(qwimage_pixels_encode(&g, QWIMAGE_ENCODE_PNG, &png8, &png8_size) ==
              QW_STATUS_OK, "encode 8-bit");
    memset(&loss, 0, sizeof(loss));
    CHECK(qwimage_pixels_decode_loss(png8, png8_size, &legacy, &loss) == QW_STATUS_OK,
          "8-bit decode loss report");
    CHECK(loss.downconverted_16_to_8 == 0 && loss.source_bit_depth == 8 &&
              loss.metadata_not_exposed == 0, "no rounding reported for 8-bit");
    qwimage_pixels_release(&legacy);
    qwimage_pixels_buffer_release(png8);
    free(g.pixels);
}

static void test_metadata(void)
{
    size_t size = 0;
    uint8_t *hdr = read_file("valid-rgb8-hdr.png", &size);
    QwImageMetadata *meta = NULL;
    QwImageMetadataInfo info;
    QwImagePixels image;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0;
    uint32_t removed = 0;
    size_t count_before = 0, count_after = 0;
    const uint8_t *icc = NULL;
    size_t icc_size = 0;
    uint8_t *reencoded = NULL;
    size_t reencoded_size = 0;
    QwImageMetadata *meta2 = NULL;
    QwImageMetadataInfo info2;
    memset(&info2, 0, sizeof(info2));

    CHECK(hdr != NULL, "fixture present");
    if (hdr == NULL) return;
    CHECK(qwimage_metadata_open(hdr, size, &meta) == QW_STATUS_OK && meta != NULL,
          "metadata open");
    memset(&info, 0, sizeof(info));
    CHECK(qwimage_metadata_info(meta, &info) == QW_STATUS_OK, "metadata info");
    CHECK(info.width == 2 && info.height == 2 && info.bit_depth == 8 &&
              info.color_type == 2, "fixture header info");
    CHECK(info.has_gama && info.gama == 45455u, "gAMA raw value");
    CHECK(info.has_iccp && info.iccp_profile_size == 128, "iCCP present");
    CHECK(info.has_mdcv && info.has_clli && info.has_cicp, "HDR chunks present");
    CHECK(qwimage_metadata_count(meta, &count_before) == QW_STATUS_OK &&
              count_before >= 6, "metadata chunk count");
    CHECK(qwimage_metadata_icc_profile(meta, &icc, &icc_size) == QW_STATUS_OK &&
              icc != NULL && icc_size == 128, "ICC profile bytes");
    {
        size_t i;
        int saw_text = 0;
        for (i = 0; i < count_before; ++i) {
            QwImageMetadataChunk chunk;
            memset(&chunk, 0, sizeof(chunk));
            CHECK(qwimage_metadata_chunk(meta, i, &chunk) == QW_STATUS_OK,
                  "chunk access");
            if (chunk.kind == QWIMAGE_META_TEXT || chunk.kind == QWIMAGE_META_ZTXT ||
                chunk.kind == QWIMAGE_META_ITXT) {
                QwImageMetadataText text;
                memset(&text, 0, sizeof(text));
                CHECK(qwimage_metadata_text(meta, i, &text) == QW_STATUS_OK,
                      "text decode");
                CHECK(text.keyword[0] != '\0' && text.text != NULL, "text fields");
                saw_text = 1;
            }
        }
        CHECK(saw_text, "fixture carries text metadata");
    }
    /* Unguarded removal must fail and leave the handle unchanged. */
    CHECK(qwimage_metadata_remove(meta, QWIMAGE_META_BIT(QWIMAGE_META_ICCP), 0u,
                                  &removed) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "remove without loss authorization rejected");
    CHECK(qwimage_metadata_info(meta, &info2) == QW_STATUS_OK && info2.has_iccp,
          "handle unchanged after rejected removal");
    /* Guarded removal of the ICC chunk succeeds. */
    CHECK(qwimage_metadata_remove(meta, QWIMAGE_META_BIT(QWIMAGE_META_ICCP),
                                  QWIMAGE_META_BIT(QWIMAGE_META_ICCP), &removed) ==
              QW_STATUS_OK && removed == QWIMAGE_META_BIT(QWIMAGE_META_ICCP),
          "authorized ICC removal");
    CHECK(qwimage_metadata_info(meta, &info2) == QW_STATUS_OK && !info2.has_iccp,
          "ICC removed from summary");
    CHECK(qwimage_metadata_count(meta, &count_after) == QW_STATUS_OK &&
              count_after == count_before - 1, "chunk count after removal");

    /* Legacy 8-bit decode of the HDR fixture reports metadata not exposed. */
    {
        QwImagePixelsDecodeLoss loss;
        memset(&loss, 0, sizeof(loss));
        CHECK(qwimage_pixels_decode_loss(hdr, size, &image, &loss) == QW_STATUS_OK,
              "decode 8-bit fixture");
        CHECK(loss.metadata_not_exposed == 1 && loss.downconverted_16_to_8 == 0,
              "metadata exposure reported");
        qwimage_pixels_release(&image);
    }
    /* The fixture's colour chunks are unsafe-to-copy: embed without the flag
     * must fail; with the explicit flag it preserves every retained chunk. */
    CHECK(qwimage_pixels_decode(hdr, size, &image) == QW_STATUS_OK, "decode again");
    CHECK(qwimage_pixels_encode(&image, QWIMAGE_ENCODE_PNG, &encoded,
                                &encoded_size) == QW_STATUS_OK, "plain re-encode");
    {
        size_t bound = qwimage_metadata_embed_bound(encoded_size, meta, 0u);
        uint8_t *out;
        size_t out_size = 0;
        CHECK(bound == 0u, "embed bound without unsafe-chunk flag is 0");
        bound = qwimage_metadata_embed_bound(encoded_size, meta,
                                             QWIMAGE_META_EMBED_COPY_UNSAFE_CHUNKS);
        CHECK(bound > encoded_size, "embed bound with unsafe-chunk flag");
        out = (uint8_t *)malloc(bound ? bound : 1);
        CHECK(qwimage_metadata_embed(encoded, encoded_size, meta, 0u, out, bound,
                                     &out_size) == QW_STATUS_ERR_INVALID_ARGUMENT,
              "embed unsafe chunks without flag rejected");
        free(out);
    }
    CHECK(qwimage_pixels_encode_png_with_metadata(&image, meta,
                                                  QWIMAGE_META_EMBED_COPY_UNSAFE_CHUNKS,
                                                  &reencoded, &reencoded_size) ==
              QW_STATUS_OK, "encode with metadata (authorized unsafe copy)");
    CHECK(qwimage_metadata_open(reencoded, reencoded_size, &meta2) == QW_STATUS_OK,
          "reopen embedded metadata");
    CHECK(qwimage_metadata_info(meta2, &info2) == QW_STATUS_OK &&
              !info2.has_iccp && info2.has_gama && info2.has_mdcv &&
              info2.has_clli && info2.has_cicp, "removed ICC stays removed, others kept");
    {
        size_t n = 0;
        CHECK(qwimage_metadata_count(meta2, &n) == QW_STATUS_OK &&
                  n == count_after, "embedded chunk count equals retained count");
    }
    /* Pixels are byte-identical after metadata embedding. */
    {
        QwImagePixels back;
        CHECK(qwimage_pixels_decode(reencoded, reencoded_size, &back) ==
                  QW_STATUS_OK, "decode metadata-embedded");
        CHECK(back.width == image.width && back.height == image.height &&
                  back.size == image.size &&
                  memcmp(back.pixels, image.pixels, image.size) == 0,
              "pixels unchanged by metadata embed");
        qwimage_pixels_release(&back);
    }
    qwimage_metadata_close(meta2);
    qwimage_metadata_close(meta);
    qwimage_pixels_release(&image);
    qwimage_pixels_buffer_release(encoded);
    qwimage_pixels_buffer_release(reencoded);
    free(hdr);

    /* Corrupt iCCP CRC is diagnosed, never accepted. */
    {
        size_t csize = 0;
        uint8_t *bad = read_file("corrupt-iccp-crc.png", &csize);
        QwImageMetadata *bad_meta = NULL;
        CHECK(bad != NULL, "corrupt fixture present");
        if (bad != NULL) {
            CHECK(qwimage_metadata_open(bad, csize, &bad_meta) ==
                      QW_STATUS_ERR_FORMAT && bad_meta == NULL,
                  "bad iCCP CRC rejected");
            free(bad);
        }
    }
    /* 16-bit gray sRGB fixture: metadata + native 16-bit write round trip. */
    {
        size_t gsize = 0;
        uint8_t *gray16 = read_file("valid-gray16-srgb.png", &gsize);
        QwImagePixels16 g16, g16_back;
        QwImageMetadata *gm = NULL, *gm2 = NULL;
        QwImageMetadataInfo gi, gi2;
        memset(&gi, 0, sizeof(gi));
        memset(&gi2, 0, sizeof(gi2));
        uint8_t *out = NULL, *out2 = NULL;
        size_t out_size = 0, out2_size = 0;
        uint8_t *reout = NULL;
        size_t reout_size = 0;
        CHECK(gray16 != NULL, "gray16 fixture present");
        if (gray16 == NULL) return;
        CHECK(qwimage_pixels16_decode(gray16, gsize, &g16) == QW_STATUS_OK,
              "decode gray16 sRGB");
        CHECK(g16.format == QWIMAGE_PIXELS16_GRAY16, "gray16 format");
        CHECK(qwimage_metadata_open(gray16, gsize, &gm) == QW_STATUS_OK,
              "metadata open gray16");
        CHECK(qwimage_metadata_info(gm, &gi) == QW_STATUS_OK && gi.has_srgb &&
                  gi.bit_depth == 16 && gi.color_type == 0, "gray16 srgb info");
        CHECK(qwimage_pixels16_encode_png_with_metadata(&g16, gm,
                                                        QWIMAGE_META_EMBED_COPY_UNSAFE_CHUNKS,
                                                        &out, &out_size) ==
                  QW_STATUS_OK, "16-bit encode with metadata");
        CHECK(qwimage_metadata_open(out, out_size, &gm2) == QW_STATUS_OK,
              "reopen 16-bit metadata");
        CHECK(qwimage_metadata_info(gm2, &gi2) == QW_STATUS_OK && gi2.has_srgb &&
                  gi2.bit_depth == 16, "sRGB+16-bit preserved");
        CHECK(qwimage_pixels16_decode(out, out_size, &g16_back) == QW_STATUS_OK,
              "reopen 16-bit with metadata");
        CHECK(samples_equal(&g16, &g16_back), "16-bit samples exact with metadata");
        (void)out2; (void)out2_size; (void)reout; (void)reout_size;
        qwimage_metadata_close(gm2);
        qwimage_metadata_close(gm);
        qwimage_pixels16_release(&g16);
        qwimage_pixels16_release(&g16_back);
        qwimage_pixels_buffer_release(out);
        free(gray16);
    }
}

static void test_apng_write(void)
{
    /* 8-bit RGBA: default image is animation frame 0, second frame 2x2 at (1,1). */
    uint8_t f0[4 * 3 * 4], f1[2 * 2 * 4];
    QwImageApngFrame frames[2];
    QwImageApngOptions o;
    uint8_t *apng = NULL;
    size_t apng_size = 0;
    QwPngApng *rd = NULL;
    QwPngApngInfo ai;
    QwPngApngFrameInfo fi;
    size_t i;
    for (i = 0; i < sizeof(f0); ++i) f0[i] = (uint8_t)(i * 7u + 3u);
    for (i = 0; i < sizeof(f1); ++i) f1[i] = (uint8_t)(200u - i * 5u);
    memset(frames, 0, sizeof(frames));
    frames[0].width = 4; frames[0].height = 3;
    frames[0].delay_num = 1; frames[0].delay_den = 10;
    frames[0].samples = f0; frames[0].samples_size = sizeof(f0);
    frames[1].width = 2; frames[1].height = 2;
    frames[1].x_offset = 1; frames[1].y_offset = 1;
    frames[1].delay_num = 2; frames[1].delay_den = 10;
    frames[1].dispose_op = 1;
    frames[1].samples = f1; frames[1].samples_size = sizeof(f1);
    qwimage_apng_options_init(&o);
    o.width = 4; o.height = 3; o.loop_count = 3; o.color_type = 6;
    o.bit_depth = 8; o.default_image_in_animation = 1;
    o.frames = frames; o.frame_count = 2;
    CHECK(qwimage_apng_bound(&o) > 0, "apng8 bound");
    CHECK(qwimage_apng_encode_alloc(&o, &apng, &apng_size) == QW_STATUS_OK &&
              apng != NULL && apng_size > 0, "apng8 encode");
    CHECK(qwpng_apng_open(apng, apng_size, &rd) == QW_STATUS_OK, "apng8 open");
    memset(&ai, 0, sizeof(ai));
    CHECK(qwpng_apng_info(rd, &ai) == QW_STATUS_OK && ai.num_frames == 2 &&
              ai.num_plays == 3 && ai.bit_depth == 8 && ai.color_type == 6 &&
              ai.default_image_in_animation == 1, "apng8 info");
    memset(&fi, 0, sizeof(fi));
    CHECK(qwpng_apng_frame_info(rd, 0, &fi) == QW_STATUS_OK && fi.from_idat == 1 &&
              fi.width == 4 && fi.height == 3 && fi.delay_num == 1 &&
              fi.delay_den == 10, "apng8 frame0");
    memset(&fi, 0, sizeof(fi));
    CHECK(qwpng_apng_frame_info(rd, 1, &fi) == QW_STATUS_OK && fi.from_idat == 0 &&
              fi.width == 2 && fi.height == 2 && fi.x_offset == 1 &&
              fi.y_offset == 1 && fi.delay_num == 2 && fi.dispose_op == 1,
          "apng8 frame1");
    {
        uint8_t *fpng = NULL;
        size_t fsize = 0;
        QwPngImage dec;
        CHECK(qwpng_apng_frame_png(rd, 0, &fpng, &fsize) == QW_STATUS_OK,
              "apng8 frame0 png");
        CHECK(qwpng_decode(fpng, fsize, &dec) == QW_STATUS_OK &&
                  dec.width == 4 && dec.height == 3 && dec.size == sizeof(f0) &&
                  memcmp(dec.pixels, f0, sizeof(f0)) == 0, "apng8 frame0 pixels");
        qwpng_image_release(&dec);
        qwpng_free(fpng);
        fpng = NULL;
        CHECK(qwpng_apng_frame_png(rd, 1, &fpng, &fsize) == QW_STATUS_OK,
              "apng8 frame1 png");
        CHECK(qwpng_decode(fpng, fsize, &dec) == QW_STATUS_OK &&
                  dec.width == 2 && dec.height == 2 &&
                  memcmp(dec.pixels, f1, sizeof(f1)) == 0, "apng8 frame1 pixels");
        qwpng_image_release(&dec);
        qwpng_free(fpng);
    }
    qwpng_apng_close(rd);
    qwimage_pixels_buffer_release(apng);

    /* 16-bit RGB animation. */
    {
        uint16_t g0[3 * 2 * 3], g1[1 * 1 * 3] = {1111u, 2222u, 33333u};
        QwImageApngFrame f16[2];
        QwImageApngOptions o16;
        uint8_t *a16 = NULL;
        size_t a16_size = 0;
        QwPngApng *r16 = NULL;
        QwPngApngInfo i16;
        for (i = 0; i < 3 * 2 * 3; ++i) g0[i] = (uint16_t)(i * 4099u + 7u);
        memset(f16, 0, sizeof(f16));
        f16[0].width = 3; f16[0].height = 2; f16[0].delay_num = 5;
        f16[0].delay_den = 100; f16[0].samples = g0;
        f16[0].samples_size = sizeof(g0);
        f16[1].width = 1; f16[1].height = 1; f16[1].x_offset = 1;
        f16[1].y_offset = 0; f16[1].delay_num = 5; f16[1].delay_den = 100;
        f16[1].samples = g1; f16[1].samples_size = sizeof(g1);
        qwimage_apng_options_init(&o16);
        o16.width = 3; o16.height = 2; o16.loop_count = 0; o16.color_type = 2;
        o16.bit_depth = 16; o16.default_image_in_animation = 1;
        o16.frames = f16; o16.frame_count = 2;
        CHECK(qwimage_apng_encode_alloc(&o16, &a16, &a16_size) == QW_STATUS_OK,
              "apng16 encode");
        CHECK(qwpng_apng_open(a16, a16_size, &r16) == QW_STATUS_OK, "apng16 open");
        memset(&i16, 0, sizeof(i16));
        CHECK(qwpng_apng_info(r16, &i16) == QW_STATUS_OK && i16.num_frames == 2 &&
                  i16.bit_depth == 16 && i16.color_type == 2, "apng16 info");
        {
            uint8_t *fpng = NULL;
            size_t fsize = 0;
            QwPngImage16 dec16;
            CHECK(qwpng_apng_frame_png(r16, 0, &fpng, &fsize) == QW_STATUS_OK,
                  "apng16 frame0 png");
            memset(&dec16, 0, sizeof(dec16));
            CHECK(qwpng_decode16(fpng, fsize, &dec16) == QW_STATUS_OK &&
                      dec16.width == 3 && dec16.height == 2 &&
                      dec16.count == 3 * 2 * 3 &&
                      memcmp(dec16.samples, g0, sizeof(g0)) == 0,
                  "apng16 frame0 samples exact");
            qwpng_image16_release(&dec16);
            qwpng_free(fpng);
            fpng = NULL;
            CHECK(qwpng_apng_frame_png(r16, 1, &fpng, &fsize) == QW_STATUS_OK,
                  "apng16 frame1 png");
            memset(&dec16, 0, sizeof(dec16));
            CHECK(qwpng_decode16(fpng, fsize, &dec16) == QW_STATUS_OK &&
                      dec16.width == 1 && dec16.height == 1 &&
                      memcmp(dec16.samples, g1, sizeof(g1)) == 0,
                  "apng16 frame1 samples exact");
            qwpng_image16_release(&dec16);
            qwpng_free(fpng);
        }
        qwpng_apng_close(r16);
        qwimage_pixels_buffer_release(a16);
    }
    /* Negative: unsupported bit depth, bad struct_size. */
    {
        QwImageApngOptions bad;
        uint8_t *out = NULL;
        size_t out_size = 0;
        qwimage_apng_options_init(&bad);
        bad.width = 1; bad.height = 1; bad.color_type = 6; bad.bit_depth = 4;
        bad.default_image_in_animation = 0; bad.frames = frames;
        bad.frame_count = 1;
        CHECK(qwimage_apng_encode_alloc(&bad, &out, &out_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && out == NULL, "apng bad depth");
        bad.bit_depth = 8; bad.struct_size = 7;
        CHECK(qwimage_apng_encode_alloc(&bad, &out, &out_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT, "apng bad struct_size");
    }
}

int main(void)
{
    test_16bit_roundtrip();
    test_16bit_trns_promotion();
    test_region_rotate();
    test_edit_session();
    test_loss_report();
    test_metadata();
    test_apng_write();
    if (failures != 0) {
        fprintf(stderr, "image_precision_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("image_precision_test passed\n");
    return 0;
}
