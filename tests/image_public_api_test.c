/* Public pixel API contract tests: probe, decode, indexed frame decode,
 * encode, ownership/release and error/cancel paths.  Uses only
 * quirewise/image/pixels.h (no private headers). */

#include "quirewise/image/pixels.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef QUIREWISE_IMAGE_PIXELS_DATA_DIR
#define QUIREWISE_IMAGE_PIXELS_DATA_DIR "tests/data/formats"
#endif
#ifndef QUIREWISE_IMAGE_JP2_FIXTURE_DIR
#define QUIREWISE_IMAGE_JP2_FIXTURE_DIR "../quirewise-jp2/tests/data/jp2"
#endif

static int failures;

static void check(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "image_public_api_test: FAIL: %s\n", message);
        ++failures;
    }
}

/* 1x1 opaque red RGBA PNG, identical to the fixture embedded by image_test.c. */
static const uint8_t qw_public_png[] = {
    0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u,
    0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u, 0x00u, 0x00u, 0x00u, 0x01u,
    0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu,
    0x15u, 0xC4u, 0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u,
    0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xCFu, 0xC0u, 0xF0u, 0x1Fu, 0x00u,
    0x05u, 0x00u, 0x01u, 0xFFu, 0x89u, 0x99u, 0x3Du, 0x1Du, 0x00u, 0x00u,
    0x00u, 0x00u, 0x49u, 0x45u, 0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u};

static const uint8_t rgb_pixels[12] = {
    255u, 0u, 0u, 0u, 255u, 0u, 0u, 0u, 255u, 255u, 255u, 255u};
static const uint8_t gray_pixels[4] = {0u, 85u, 170u, 255u};

static uint8_t *read_file(const char *path, size_t *out_size)
{
    FILE *file;
    long length;
    uint8_t *data;

    *out_size = 0u;
    file = fopen(path, "rb");
    if (!file) return NULL;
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
    if (!data) {
        fclose(file);
        return NULL;
    }
    if (length > 0 && fread(data, 1u, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

static int zeros(const QwImagePixels *image)
{
    return image->pixels == NULL && image->size == 0u && image->stride == 0u &&
           image->width == 0u && image->height == 0u &&
           (int)image->format == 0;
}

static int cancel_now(void *context)
{
    int *calls = (int *)context;
    if (calls) ++(*calls);
    return 1;
}

static int cancel_never(void *context)
{
    int *calls = (int *)context;
    if (calls) ++(*calls);
    return 0;
}

static void test_version_and_options(void)
{
    QwImagePixelsDecodeOptions decode_options;
    QwImagePixelsEncodeOptions encode_options;

    check(qwimage_pixels_abi_version() == QWIMAGE_PIXELS_ABI_VERSION,
          "abi version matches header");
    memset(&decode_options, 0x5A, sizeof(decode_options));
    qwimage_pixels_decode_options_init(&decode_options);
    check(decode_options.struct_size == sizeof(decode_options),
          "decode options init sets struct_size");
    check(decode_options.max_width == 0u && decode_options.max_height == 0u &&
              decode_options.max_pixels == 0u &&
              decode_options.max_decoded_bytes == 0u &&
              decode_options.cancel == NULL,
          "decode options init leaves defaults");
    memset(&encode_options, 0x5A, sizeof(encode_options));
    qwimage_pixels_encode_options_init(&encode_options);
    check(encode_options.struct_size == sizeof(encode_options),
          "encode options init sets struct_size");
    check(encode_options.max_pixels == 0u &&
              encode_options.max_encoded_bytes == 0u &&
              encode_options.cancel == NULL,
          "encode options init leaves defaults");
    qwimage_pixels_decode_options_init(NULL);
    qwimage_pixels_encode_options_init(NULL);
}

static void test_probe_and_names(void)
{
    static const uint8_t garbage[16] = {0x00u, 0x01u, 0x02u, 0x03u, 0x04u,
                                        0x05u, 0x06u, 0x07u, 0x08u, 0x09u,
                                        0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu,
                                        0x0Fu};

    check(qwimage_pixels_probe(qw_public_png, sizeof(qw_public_png)) == 1,
          "probe recognises PNG");
    check(qwimage_pixels_probe(NULL, 0u) == 0, "probe rejects NULL");
    check(qwimage_pixels_probe(qw_public_png, 0u) == 0, "probe rejects empty");
    check(qwimage_pixels_probe(garbage, sizeof(garbage)) == 0,
          "probe rejects garbage");
    check(qwimage_pixels_name_is_supported("book/page.PNG") == 1,
          "name hint is case-insensitive");
    check(qwimage_pixels_name_is_supported("photo.jpeg") == 1,
          "name hint recognises jpeg");
    check(qwimage_pixels_name_is_supported("photo.unknown") == 0,
          "name hint rejects unknown extension");
    check(qwimage_pixels_name_is_supported(NULL) == 0,
          "name hint rejects NULL");
}

static void test_decode_and_release(void)
{
    QwImagePixels image;
    QwImagePixels empty = {0};
    QwStatus status;

    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(qw_public_png, sizeof(qw_public_png), &image);
    check(status == QW_STATUS_OK, "decode embedded PNG succeeds");
    check(image.pixels != NULL && image.width == 1u && image.height == 1u,
          "decode dimensions and pixels");
    check(image.format == QWIMAGE_PIXEL_RGBA32,
          "opaque RGBA PNG decodes to RGBA32 and keeps its alpha channel");
    check(image.stride == 4u && image.size == 4u, "decode stride and size");
    if (image.pixels != NULL && image.size >= 4u) {
        check(image.pixels[0] == 255u && image.pixels[1] == 0u &&
                  image.pixels[2] == 0u && image.pixels[3] == 255u,
              "decode pixel values");
    }
    qwimage_pixels_release(&image);
    check(zeros(&image), "release resets the value");
    qwimage_pixels_release(&image);
    check(zeros(&image), "second release is safe");
    qwimage_pixels_release(NULL);
    qwimage_pixels_buffer_release(NULL);

    /* Argument and error paths: output is zeroed and releasable. */
    memset(&image, 0x5A, sizeof(image));
    check(qwimage_pixels_decode(NULL, 0u, &image) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "decode rejects NULL input");
    check(zeros(&image), "NULL input resets output");
    image.pixels = (uint8_t *)&image; /* forced non-zero value */
    image.width = 7u;
    check(qwimage_pixels_decode(qw_public_png, sizeof(qw_public_png), NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "decode rejects NULL output");
    memset(&image, 0, sizeof(image));
    check(qwimage_pixels_decode(qw_public_png, 0u, &image) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "decode rejects empty input");
    check(zeros(&image), "empty input resets output");
    memset(&image, 0, sizeof(image));
    check(qwimage_pixels_decode(qw_public_png, 8u, &image) != QW_STATUS_OK,
          "decode rejects truncated PNG");
    check(zeros(&image), "truncated decode resets output");
    memset(&image, 0, sizeof(image));
    {
        static const uint8_t garbage[16] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
                                            8u, 9u, 10u, 11u, 12u, 13u, 14u,
                                            15u};
        check(qwimage_pixels_decode(garbage, sizeof(garbage), &image) !=
                  QW_STATUS_OK,
              "decode rejects garbage");
        check(zeros(&image), "garbage decode resets output");
    }
    memset(&empty, 0, sizeof(empty));
    check(empty.pixels == NULL && empty.size == 0u, "zero value is releasable");
}

static void test_rgba32_decode(void)
{
    char path[1024];
    uint8_t *bytes;
    size_t size = 0u;
    QwImagePixels image;
    QwStatus status;

    snprintf(path, sizeof(path), "%s/alpha_rgba_64x64.jp2",
             QUIREWISE_IMAGE_JP2_FIXTURE_DIR);
    bytes = read_file(path, &size);
    check(bytes != NULL && size > 0u, "RGBA32 JP2 fixture readable");
    if (!bytes) return;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode(bytes, size, &image);
    check(status == QW_STATUS_OK, "RGBA32 JP2 decode succeeds");
    check(image.format == QWIMAGE_PIXEL_RGBA32, "JP2 alpha decodes to RGBA32");
    check(image.width == 64u && image.height == 64u, "JP2 alpha dimensions");
    check(image.stride == 64u * 4u && image.size == 64u * 64u * 4u,
          "RGBA32 stride and size");
    if (image.format == QWIMAGE_PIXEL_RGBA32 && image.pixels != NULL &&
        image.size == 64u * 64u * 4u) {
        const uint8_t *first = image.pixels;
        const uint8_t *last = image.pixels + image.size - 4u;
        check(first[0] == 255u && first[1] == 0u && first[2] == 0u &&
                  first[3] == 255u,
              "RGBA32 top-left pixel preserves red and opaque alpha");
        check(last[3] == 64u, "RGBA32 bottom-right alpha preserved (64)");
    }
    qwimage_pixels_release(&image);
    free(bytes);
}

static void test_frame_reads(void)
{
    static const struct {
        const char *name;
        size_t count;
        size_t last_index;
        uint32_t width;
        uint32_t height;
    } cases[] = {
        {"tiff_multipage_24x16.tif", 2u, 1u, 24u, 16u},
        {"gif_frames_16x12.gif", 3u, 2u, 16u, 12u},
        {"dcm_2frame_native_24x16.dcm", 2u, 1u, 24u, 16u},
        {"dcx_2page_8x4.dcx", 2u, 1u, 8u, 4u},
        {"apng_3frame_16x8.apng", 3u, 2u, 16u, 8u},
        {"psd-layered.psd", 3u, 2u, 4u, 4u},
    };
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        char path[1024];
        uint8_t *bytes;
        size_t size = 0u;
        size_t count = 0u;
        QwImagePixels image;
        QwStatus status;
        size_t frame;

        snprintf(path, sizeof(path), "%s/%s", QUIREWISE_IMAGE_PIXELS_DATA_DIR,
                 cases[index].name);
        bytes = read_file(path, &size);
        if (!bytes) {
            fprintf(stderr, "image_public_api_test: fixture missing: %s\n",
                    path);
            ++failures;
            continue;
        }
        status = qwimage_pixels_frame_count(bytes, size, &count);
        check(status == QW_STATUS_OK && count == cases[index].count,
              "frame_count matches fixture");
        for (frame = 0u; frame < count; ++frame) {
            memset(&image, 0, sizeof(image));
            status = qwimage_pixels_decode_frame(bytes, size, frame, &image);
            check(status == QW_STATUS_OK, "decode_frame succeeds");
            if (status == QW_STATUS_OK) {
                check(image.pixels != NULL && image.size ==
                                                    image.stride * image.height,
                      "decode_frame pixel contract");
            }
            qwimage_pixels_release(&image);
        }
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size, count, &image);
        check(status == QW_STATUS_ERR_INVALID_ARGUMENT,
              "out-of-range frame index rejected");
        check(zeros(&image), "out-of-range frame leaves output zeroed");
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame(bytes, size,
                                             cases[index].last_index, &image);
        check(status == QW_STATUS_OK && image.width == cases[index].width &&
                  image.height == cases[index].height,
              "last frame dimensions match fixture");
        qwimage_pixels_release(&image);
        free(bytes);
    }
    {
        size_t count = 99u;
        check(qwimage_pixels_frame_count(NULL, 0u, &count) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "frame_count rejects NULL");
        check(count == 0u, "frame_count resets count on error");
    }
}

static void test_encode_and_ownership(void)
{
    QwImagePixels rgb;
    QwImagePixels gray;
    QwImagePixels decoded;
    QwImagePixels rgba;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    QwStatus status;

    memset(&rgb, 0, sizeof(rgb));
    rgb.pixels = (uint8_t *)rgb_pixels;
    rgb.size = sizeof(rgb_pixels);
    rgb.stride = 6u;
    rgb.width = 2u;
    rgb.height = 2u;
    rgb.format = QWIMAGE_PIXEL_RGB24;
    status = qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_PNG, &encoded,
                                   &encoded_size);
    check(status == QW_STATUS_OK && encoded != NULL && encoded_size > 8u,
          "RGB24 to PNG succeeds");
    check(encoded[0] == 0x89u && encoded[1] == 'P' && encoded[2] == 'N' &&
              encoded[3] == 'G',
          "PNG signature");
    memset(&decoded, 0, sizeof(decoded));
    if (encoded != NULL) {
        status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        check(status == QW_STATUS_OK && decoded.width == 2u &&
                  decoded.height == 2u && decoded.format == QWIMAGE_PIXEL_RGB24,
              "encoded PNG decodes back");
        check(decoded.pixels != NULL && decoded.size == sizeof(rgb_pixels) &&
                  memcmp(decoded.pixels, rgb_pixels, sizeof(rgb_pixels)) == 0,
              "RGB24 round trip is pixel-exact");
    }
    qwimage_pixels_release(&decoded);
    qwimage_pixels_buffer_release(encoded);

    memset(&gray, 0, sizeof(gray));
    gray.pixels = (uint8_t *)gray_pixels;
    gray.size = sizeof(gray_pixels);
    gray.stride = 2u;
    gray.width = 2u;
    gray.height = 2u;
    gray.format = QWIMAGE_PIXEL_GRAY8;
    encoded = NULL;
    encoded_size = 0u;
    status = qwimage_pixels_encode(&gray, QWIMAGE_ENCODE_PNG, &encoded,
                                   &encoded_size);
    check(status == QW_STATUS_OK && encoded != NULL && encoded_size > 8u,
          "Gray8 to PNG succeeds");
    memset(&decoded, 0, sizeof(decoded));
    if (encoded != NULL) {
        status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
        check(status == QW_STATUS_OK && decoded.format == QWIMAGE_PIXEL_GRAY8 &&
                  decoded.size == sizeof(gray_pixels) &&
                  memcmp(decoded.pixels, gray_pixels, sizeof(gray_pixels)) == 0,
              "Gray8 round trip is pixel-exact");
    }
    qwimage_pixels_release(&decoded);
    qwimage_pixels_buffer_release(encoded);

    /* RGBA32 is preserved by the PNG target with straight alpha; targets
     * without an alpha channel reject it instead of dropping alpha. */
    {
        uint8_t rgba_pixels[4] = {10u, 20u, 30u, 128u};
        static const uint8_t expected_rgba[4] = {10u, 20u, 30u, 128u};
        memset(&rgba, 0, sizeof(rgba));
        rgba.pixels = rgba_pixels;
        rgba.size = sizeof(rgba_pixels);
        rgba.stride = 4u;
        rgba.width = 1u;
        rgba.height = 1u;
        rgba.format = QWIMAGE_PIXEL_RGBA32;
        encoded = NULL;
        encoded_size = 0u;
        status = qwimage_pixels_encode(&rgba, QWIMAGE_ENCODE_PNG, &encoded,
                                       &encoded_size);
        check(status == QW_STATUS_OK && encoded != NULL && encoded_size > 8u,
              "RGBA32 to PNG succeeds");
        memset(&decoded, 0, sizeof(decoded));
        if (encoded != NULL) {
            status = qwimage_pixels_decode(encoded, encoded_size, &decoded);
            check(status == QW_STATUS_OK &&
                      decoded.format == QWIMAGE_PIXEL_RGBA32 &&
                      decoded.size == sizeof(expected_rgba) &&
                      memcmp(decoded.pixels, expected_rgba,
                             sizeof(expected_rgba)) == 0,
                  "RGBA32 PNG round trip preserves straight alpha");
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);

        /* A target that cannot carry alpha reports UNSUPPORTED. */
        encoded = (uint8_t *)0x1;
        encoded_size = 77u;
        status = qwimage_pixels_encode(&rgba, QWIMAGE_ENCODE_BMP, &encoded,
                                       &encoded_size);
        check(status == QW_STATUS_ERR_UNSUPPORTED,
              "RGBA32 to a target without alpha is explicitly unsupported");
        check(encoded == NULL && encoded_size == 0u,
              "unsupported RGBA32 encode resets outputs");
    }

    /* Malformed image and bad-format paths. */
    {
        QwImagePixels bad = rgb;
        encoded = (uint8_t *)0x1;
        encoded_size = 77u;
        bad.stride = 5u;
        check(qwimage_pixels_encode(&bad, QWIMAGE_ENCODE_PNG, &encoded,
                                    &encoded_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "stride below row bytes is rejected");
        check(encoded == NULL && encoded_size == 0u, "bad stride resets outputs");
        bad = rgb;
        bad.size = sizeof(rgb_pixels) - 1u;
        check(qwimage_pixels_encode(&bad, QWIMAGE_ENCODE_PNG, &encoded,
                                    &encoded_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "size not equal to stride * height is rejected");
        bad = rgb;
        bad.pixels = NULL;
        check(qwimage_pixels_encode(&bad, QWIMAGE_ENCODE_PNG, &encoded,
                                    &encoded_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL pixels is rejected");
        check(qwimage_pixels_encode(NULL, QWIMAGE_ENCODE_PNG, &encoded,
                                    &encoded_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL image is rejected");
        check(qwimage_pixels_encode(&rgb, (QwImageEncodeFormat)999, &encoded,
                                    &encoded_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "unknown encode format is rejected");
        encoded = (uint8_t *)0x1;
        encoded_size = 77u;
        check(qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_PNG, NULL,
                                    &encoded_size) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL out_data is rejected");
        check(encoded_size == 0u, "NULL out_data resets out_size");
        check(qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_PNG, &encoded, NULL) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL out_size is rejected");
        check(encoded == NULL, "NULL out_size resets out_data");
    }
}

static void test_limits_and_cancel(void)
{
    char path[1024];
    uint8_t *bytes;
    size_t size = 0u;
    QwImagePixels image;
    QwImagePixelsDecodeOptions decode_options;
    QwImagePixelsEncodeOptions encode_options;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    QwStatus status;

    snprintf(path, sizeof(path), "%s/tiff_multipage_24x16.tif",
             QUIREWISE_IMAGE_PIXELS_DATA_DIR);
    bytes = read_file(path, &size);
    check(bytes != NULL && size > 0u, "limit fixture readable");
    if (!bytes) return;

    qwimage_pixels_decode_options_init(&decode_options);
    decode_options.max_width = 8u;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_ex(bytes, size, &image, &decode_options);
    check(status == QW_STATUS_ERR_RESOURCE_LIMIT,
          "decode width budget is enforced");
    check(zeros(&image), "budget failure resets output");

    qwimage_pixels_decode_options_init(&decode_options);
    decode_options.max_pixels = 100u;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_ex(bytes, size, &image, &decode_options);
    check(status == QW_STATUS_ERR_RESOURCE_LIMIT,
          "decode pixel budget is enforced");
    qwimage_pixels_release(&image);

    qwimage_pixels_decode_options_init(&decode_options);
    decode_options.max_decoded_bytes = 10u;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_ex(bytes, size, &image, &decode_options);
    check(status == QW_STATUS_ERR_RESOURCE_LIMIT,
          "decode byte budget is enforced");
    qwimage_pixels_release(&image);

    qwimage_pixels_decode_options_init(&decode_options);
    decode_options.struct_size = 1u;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_ex(bytes, size, &image, &decode_options);
    check(status == QW_STATUS_ERR_INVALID_ARGUMENT,
          "bad decode options struct_size is rejected");
    check(zeros(&image), "bad decode options reset output");

    /* Cancel before the codec call. */
    {
        int calls = 0;
        qwimage_pixels_decode_options_init(&decode_options);
        decode_options.cancel = cancel_now;
        decode_options.cancel_context = &calls;
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_ex(bytes, size, &image, &decode_options);
        check(status == QW_STATUS_ERR_CANCELLED, "decode cancellation honoured");
        check(calls >= 1 && zeros(&image), "decode cancel resets output");
    }
    /* Non-cancelling callback is polled before and after the codec call. */
    {
        int calls = 0;
        qwimage_pixels_decode_options_init(&decode_options);
        decode_options.cancel = cancel_never;
        decode_options.cancel_context = &calls;
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_ex(bytes, size, &image, &decode_options);
        check(status == QW_STATUS_OK && calls >= 2,
              "decode polls cancel before and after codec");
        qwimage_pixels_release(&image);
    }
    /* Frame decode path honours the same cancel contract. */
    {
        int calls = 0;
        qwimage_pixels_decode_options_init(&decode_options);
        decode_options.cancel = cancel_now;
        decode_options.cancel_context = &calls;
        memset(&image, 0, sizeof(image));
        status = qwimage_pixels_decode_frame_ex(bytes, size, 1u, &image,
                                                &decode_options);
        check(status == QW_STATUS_ERR_CANCELLED,
              "frame decode cancellation honoured");
        check(zeros(&image), "frame decode cancel resets output");
    }

    /* Encode budgets and cancellation. */
    {
        QwImagePixels rgb;
        memset(&rgb, 0, sizeof(rgb));
        rgb.pixels = (uint8_t *)rgb_pixels;
        rgb.size = sizeof(rgb_pixels);
        rgb.stride = 6u;
        rgb.width = 2u;
        rgb.height = 2u;
        rgb.format = QWIMAGE_PIXEL_RGB24;

        qwimage_pixels_encode_options_init(&encode_options);
        encode_options.max_pixels = 1u;
        encoded = (uint8_t *)0x1;
        encoded_size = 77u;
        status = qwimage_pixels_encode_ex(&rgb, QWIMAGE_ENCODE_PNG, &encoded,
                                          &encoded_size, &encode_options);
        check(status == QW_STATUS_ERR_RESOURCE_LIMIT,
              "encode pixel budget is enforced");
        check(encoded == NULL && encoded_size == 0u,
              "encode budget failure resets outputs");

        qwimage_pixels_encode_options_init(&encode_options);
        encode_options.max_encoded_bytes = 1u;
        encoded = NULL;
        encoded_size = 0u;
        status = qwimage_pixels_encode_ex(&rgb, QWIMAGE_ENCODE_PNG, &encoded,
                                          &encoded_size, &encode_options);
        check(status == QW_STATUS_ERR_RESOURCE_LIMIT,
              "encode output budget is enforced");
        check(encoded == NULL && encoded_size == 0u,
              "encode output budget resets outputs");

        qwimage_pixels_encode_options_init(&encode_options);
        encode_options.struct_size = 1u;
        status = qwimage_pixels_encode_ex(&rgb, QWIMAGE_ENCODE_PNG, &encoded,
                                          &encoded_size, &encode_options);
        check(status == QW_STATUS_ERR_INVALID_ARGUMENT,
              "bad encode options struct_size is rejected");

        {
            int calls = 0;
            qwimage_pixels_encode_options_init(&encode_options);
            encode_options.cancel = cancel_now;
            encode_options.cancel_context = &calls;
            encoded = NULL;
            encoded_size = 0u;
            status = qwimage_pixels_encode_ex(&rgb, QWIMAGE_ENCODE_PNG,
                                              &encoded, &encoded_size,
                                              &encode_options);
            check(status == QW_STATUS_ERR_CANCELLED,
                  "encode cancellation honoured");
            check(calls >= 1 && encoded == NULL && encoded_size == 0u,
                  "encode cancel resets outputs");
        }
        {
            int calls = 0;
            qwimage_pixels_encode_options_init(&encode_options);
            encode_options.cancel = cancel_never;
            encode_options.cancel_context = &calls;
            encoded = NULL;
            encoded_size = 0u;
            status = qwimage_pixels_encode_ex(&rgb, QWIMAGE_ENCODE_PNG,
                                              &encoded, &encoded_size,
                                              &encode_options);
            check(status == QW_STATUS_OK && calls >= 2,
                  "encode polls cancel before and after encoding");
            qwimage_pixels_buffer_release(encoded);
        }
    }
    free(bytes);
}

int main(void)
{
    test_version_and_options();
    test_probe_and_names();
    test_decode_and_release();
    test_rgba32_decode();
    test_frame_reads();
    test_encode_and_ownership();
    test_limits_and_cancel();
    if (failures != 0) {
        fprintf(stderr, "image_public_api_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("image_public_api_test: ok");
    return 0;
}
