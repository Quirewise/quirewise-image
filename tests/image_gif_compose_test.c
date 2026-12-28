/*
 * GIF animation composition: canvas offsets, transparency and disposal
 * methods 2 (restore background) / 3 (restore previous) must be applied
 * while walking to the requested frame.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/image/pixels.h"

#ifndef QUIREWISE_IMAGE_GIF_DATA_DIR
#define QUIREWISE_IMAGE_GIF_DATA_DIR "tests/data/formats"
#endif
#ifndef QUIREWISE_IMAGE_WEBP_DATA_DIR
#define QUIREWISE_IMAGE_WEBP_DATA_DIR "tests/data/webp"
#endif

static int failures = 0;
static int checks = 0;

#define CHECK(cond, label) do {                                               \
    checks++;                                                                 \
    if (!(cond)) {                                                            \
        failures++;                                                           \
        fprintf(stderr, "FAIL %s\n", (label));                                \
    }                                                                         \
} while (0)

static uint8_t *read_file(const char *base, const char *name,
                          size_t *out_size) {
    char path[1024];
    FILE *file;
    long length;
    uint8_t *bytes;
    snprintf(path, sizeof(path), "%s/%s", base, name);
    file = fopen(path, "rb");
    if (file == NULL) return NULL;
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
    if (bytes == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(bytes, 1, (size_t)length, file) != (size_t)length) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return bytes;
}

static void check_pixel(const QwImagePixels *image, uint32_t x, uint32_t y,
                        uint8_t r, uint8_t g, uint8_t b, const char *label) {
    const uint8_t *p;
    int match;
    CHECK(image->format == QWIMAGE_PIXEL_RGB24, label);
    if (image->format != QWIMAGE_PIXEL_RGB24 || image->pixels == NULL) return;
    p = image->pixels + (size_t)y * image->stride + (size_t)x * 3u;
    match = p[0] == r && p[1] == g && p[2] == b;
    CHECK(match, label);
}

/* gif_dispose_4x4.gif decodes to the Pillow-exif-independent RGBA reference:
 * the logical-screen background colour is the RGB under alpha 0, a
 * transparent palette index leaves the canvas untouched, disposal 2 restores
 * transparent black and disposal 3 restores the previous canvas. */
static void check_frame(const uint8_t *bytes, size_t size, size_t frame,
                        const char *label) {
    QwImagePixels image;
    QwStatus status;
    uint32_t x, y;
    memset(&image, 0, sizeof(image));
    status = qwimage_pixels_decode_frame(bytes, size, frame, &image);
    CHECK(status == QW_STATUS_OK && image.width == 4u &&
              image.height == 4u,
          label);
    if (status != QW_STATUS_OK || image.pixels == NULL) {
        qwimage_pixels_release(&image);
        return;
    }
    for (y = 0u; y < image.height; y++) {
        for (x = 0u; x < image.width; x++) {
            const int center = x >= 1u && x <= 2u && y >= 1u && y <= 2u;
            const uint8_t *p;
            CHECK(image.format == QWIMAGE_PIXEL_RGBA32 && image.pixels != NULL,
                  label);
            if (image.format != QWIMAGE_PIXEL_RGBA32 || image.pixels == NULL)
                break;
            p = image.pixels + (size_t)y * image.stride + (size_t)x * 4u;
            if (frame == 0u) {
                CHECK(p[0] == 220u && p[1] == 30u && p[2] == 30u &&
                          p[3] == 0u, label);
            } else if (frame == 1u) {
                if (center)
                    CHECK(p[0] == 30u && p[1] == 60u && p[2] == 220u &&
                              p[3] == 255u, label);
                else
                    CHECK(p[0] == 220u && p[1] == 30u && p[2] == 30u &&
                              p[3] == 0u, label);
            } else if (frame == 2u) {
                if (center)
                    CHECK(p[0] == 30u && p[1] == 200u && p[2] == 70u &&
                              p[3] == 255u, label);
                else
                    CHECK(p[0] == 0u && p[1] == 0u && p[2] == 0u &&
                              p[3] == 0u, label);
            } else {
                if (x == 0u && y == 0u)
                    CHECK(p[0] == 240u && p[1] == 210u && p[2] == 20u &&
                              p[3] == 255u, label);
                else
                    CHECK(p[0] == 0u && p[1] == 0u && p[2] == 0u &&
                              p[3] == 0u, label);
            }
        }
    }
    qwimage_pixels_release(&image);
}

int main(void) {
    uint8_t *bytes;
    size_t size = 0u;
    size_t count = 0u;
    QwStatus status;
    status = qwimage_pixels_frame_count(NULL, 0u, &count);
    CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT,
          "frame_count rejects empty input");
    bytes = read_file(QUIREWISE_IMAGE_GIF_DATA_DIR, "gif_dispose_4x4.gif",
                      &size);
    CHECK(bytes != NULL, "GIF disposal fixture readable");
    if (bytes == NULL) return 1;
    status = qwimage_pixels_frame_count(bytes, size, &count);
    CHECK(status == QW_STATUS_OK && count == 4u,
          "disposal fixture reports four frames");
    check_frame(bytes, size, 0u, "frame 0 background colour under alpha 0");
    check_frame(bytes, size, 1u, "frame 1 blue rectangle over transparent");
    check_frame(bytes, size, 2u, "frame 2 disposal 2 restores transparent black");
    check_frame(bytes, size, 3u, "frame 3 disposal 3 restores previous canvas");
    {
        size_t frame;
        for (frame = 0u; frame < count; frame++) {
            uint32_t delay_ms = 0u, loop_count = 1u;
            int has_loop = -1;
            status = qwimage_pixels_animation_timing(
                bytes, size, frame, &delay_ms, &loop_count, &has_loop);
            CHECK(status == QW_STATUS_OK && delay_ms == 100u &&
                      loop_count == 0u && has_loop == 1,
                  "GIF timing reports 100 ms frame delay and infinite loop");
        }
        {
            uint32_t delay_ms = 7u, loop_count = 7u;
            int has_loop = 7;
            status = qwimage_pixels_animation_timing(
                bytes, size, count, &delay_ms, &loop_count, &has_loop);
            CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && delay_ms == 0u &&
                      loop_count == 0u && has_loop == 0,
                  "GIF timing rejects out-of-range frame and zeroes outputs");
            status = qwimage_pixels_animation_timing(
                "not a gif", 9u, 0u, &delay_ms, &loop_count, &has_loop);
            CHECK(status == QW_STATUS_ERR_UNSUPPORTED && delay_ms == 0u &&
                      loop_count == 0u && has_loop == 0,
                  "GIF timing rejects non-GIF input");
        }
    }
    free(bytes);
    {
        static const uint32_t apng_delays[3] = {40u, 40u, 40u};
        size_t frame;
        uint8_t *apng = read_file(QUIREWISE_IMAGE_GIF_DATA_DIR,
                                  "apng_3frame_16x8.apng", &size);
        CHECK(apng != NULL, "APNG timing fixture readable");
        if (apng != NULL) {
            for (frame = 0u; frame < 3u; frame++) {
                uint32_t delay_ms = 0u, loop_count = 1u;
                int has_loop = -1;
                status = qwimage_pixels_animation_timing(
                    apng, size, frame, &delay_ms, &loop_count, &has_loop);
                CHECK(status == QW_STATUS_OK &&
                          delay_ms == apng_delays[frame] &&
                          loop_count == 0u && has_loop == 1,
                      "APNG timing reports 40 ms and infinite loop");
            }
            free(apng);
        }
    }
    {
        static const uint32_t webp_delays[3] = {100u, 120u, 140u};
        size_t frame;
        uint8_t *webp = read_file(QUIREWISE_IMAGE_WEBP_DATA_DIR,
                                  "vp8_context_animation.webp", &size);
        CHECK(webp != NULL, "WebP timing fixture readable");
        if (webp != NULL) {
            for (frame = 0u; frame < 3u; frame++) {
                uint32_t delay_ms = 0u, loop_count = 0u;
                int has_loop = -1;
                status = qwimage_pixels_animation_timing(
                    webp, size, frame, &delay_ms, &loop_count, &has_loop);
                CHECK(status == QW_STATUS_OK &&
                          delay_ms == webp_delays[frame] &&
                          loop_count == 2u && has_loop == 1,
                      "WebP timing reports per-frame delays and loop=2");
            }
            free(webp);
        }
    }
    {
        uint8_t frame_pixels[3][4u * 4u * 3u];
        QwImagePixels frame_images[3];
        const QwImagePixels *frames[3];
        static const uint32_t delays[3] = {100u, 25u, 250u};
        static const uint8_t colors[3][3] = {
            {240u, 16u, 32u}, {16u, 240u, 32u}, {16u, 16u, 224u}};
        uint8_t *gif = NULL;
        size_t gif_size = 0u;
        size_t frame;
        memset(frame_images, 0, sizeof(frame_images));
        for (frame = 0u; frame < 3u; frame++) {
            size_t i;
            for (i = 0u; i < 16u; i++) {
                frame_pixels[frame][i * 3u] = colors[frame][0];
                frame_pixels[frame][i * 3u + 1u] = colors[frame][1];
                frame_pixels[frame][i * 3u + 2u] = colors[frame][2];
            }
            frame_images[frame].pixels = frame_pixels[frame];
            frame_images[frame].size = sizeof(frame_pixels[frame]);
            frame_images[frame].stride = 12u;
            frame_images[frame].width = 4u;
            frame_images[frame].height = 4u;
            frame_images[frame].format = QWIMAGE_PIXEL_RGB24;
            frames[frame] = &frame_images[frame];
        }
        status = qwimage_pixels_encode_gif_animation(
            frames, delays, 3u, 2u, &gif, &gif_size);
        CHECK(status == QW_STATUS_OK && gif != NULL && gif_size > 0u,
              "GIF animation encodes three frames");
        if (status == QW_STATUS_OK && gif != NULL) {
            size_t decoded_count = 0u;
            CHECK(qwimage_pixels_frame_count(gif, gif_size, &decoded_count) ==
                          QW_STATUS_OK &&
                      decoded_count == 3u,
                  "encoded GIF reports three frames");
            for (frame = 0u; frame < 3u; frame++) {
                QwImagePixels decoded;
                uint32_t delay_ms = 0u, loop_count = 0u;
                int has_loop = -1;
                memset(&decoded, 0, sizeof(decoded));
                CHECK(qwimage_pixels_decode_frame(gif, gif_size, frame,
                                                  &decoded) ==
                          QW_STATUS_OK &&
                          decoded.width == 4u && decoded.height == 4u,
                      "encoded GIF frame decodes");
                check_pixel(&decoded, 1u, 2u, colors[frame][0],
                            colors[frame][1], colors[frame][2],
                            "encoded GIF frame color stays palette exact");
                qwimage_pixels_release(&decoded);
                CHECK(qwimage_pixels_animation_timing(
                          gif, gif_size, frame, &delay_ms, &loop_count,
                          &has_loop) == QW_STATUS_OK,
                      "encoded GIF timing readable");
                CHECK(delay_ms ==
                          (frame == 1u ? 30u : delays[frame]) &&
                          loop_count == 2u && has_loop == 1,
                      "encoded GIF timing rounds delay and stores loop=2");
            }
            qwimage_pixels_buffer_release(gif);
        }
        {
            uint8_t *bad = (uint8_t *)1;
            size_t bad_size = 99u;
            status = qwimage_pixels_encode_gif_animation(
                NULL, delays, 3u, 0u, &bad, &bad_size);
            CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && bad == NULL &&
                      bad_size == 0u,
                  "GIF animation rejects null frames and resets outputs");
            bad = (uint8_t *)1;
            bad_size = 99u;
            status = qwimage_pixels_encode_gif_animation(
                frames, delays, 3u, 65536u, &bad, &bad_size);
            CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && bad == NULL &&
                      bad_size == 0u,
                  "GIF animation rejects loop_count above 65535");
        }
        {
            uint8_t gray8[4u * 4u];
            QwImagePixels gray_one;
            const QwImagePixels *mixed[2];
            uint8_t *bad = (uint8_t *)1;
            size_t bad_size = 99u;
            memset(gray8, 100, sizeof(gray8));
            memset(&gray_one, 0, sizeof(gray_one));
            gray_one.pixels = gray8;
            gray_one.size = sizeof(gray8);
            gray_one.stride = 4u;
            gray_one.width = 4u;
            gray_one.height = 4u;
            gray_one.format = QWIMAGE_PIXEL_GRAY8;
            mixed[0] = &gray_one;
            mixed[1] = frames[1];
            status = qwimage_pixels_encode_gif_animation(
                mixed, delays, 2u, 0u, &bad, &bad_size);
            CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT && bad == NULL &&
                      bad_size == 0u,
                  "GIF animation rejects mixed GRAY8/RGB24 frame formats");
        }
    }
    {
        uint8_t padded_rgb[4u * 16u];
        uint8_t padded_gray[4u * 8u];
        QwImagePixels source;
        QwImagePixels decoded;
        uint8_t *gif = NULL;
        size_t gif_size = 0u;
        memset(padded_rgb, 0xAA, sizeof(padded_rgb));
        memset(padded_gray, 0xAA, sizeof(padded_gray));
        {
            size_t y;
            for (y = 0u; y < 4u; y++) {
                size_t x;
                for (x = 0u; x < 4u; x++) {
                    uint8_t *p = padded_rgb + y * 16u + x * 3u;
                    p[0] = 240u;
                    p[1] = 16u;
                    p[2] = 32u;
                    padded_gray[y * 8u + x] = 100u;
                }
            }
        }
        memset(&source, 0, sizeof(source));
        source.pixels = padded_rgb;
        source.size = sizeof(padded_rgb);
        source.stride = 16u;
        source.width = 4u;
        source.height = 4u;
        source.format = QWIMAGE_PIXEL_RGB24;
        status = qwimage_pixels_encode(&source, QWIMAGE_ENCODE_GIF, &gif,
                                       &gif_size);
        CHECK(status == QW_STATUS_OK && gif != NULL && gif_size > 0u,
              "strided RGB24 still GIF encodes");
        memset(&decoded, 0, sizeof(decoded));
        if (status == QW_STATUS_OK &&
            qwimage_pixels_decode(gif, gif_size, &decoded) == QW_STATUS_OK) {
            check_pixel(&decoded, 3u, 3u, 240u, 16u, 32u,
                        "strided RGB24 still GIF reads padded rows correctly");
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(gif);
        gif = NULL;
        gif_size = 0u;
        memset(&source, 0, sizeof(source));
        source.pixels = padded_gray;
        source.size = sizeof(padded_gray);
        source.stride = 8u;
        source.width = 4u;
        source.height = 4u;
        source.format = QWIMAGE_PIXEL_GRAY8;
        status = qwimage_pixels_encode(&source, QWIMAGE_ENCODE_GIF, &gif,
                                       &gif_size);
        CHECK(status == QW_STATUS_OK && gif != NULL && gif_size > 0u,
              "strided GRAY8 still GIF encodes");
        memset(&decoded, 0, sizeof(decoded));
        if (status == QW_STATUS_OK &&
            qwimage_pixels_decode(gif, gif_size, &decoded) == QW_STATUS_OK) {
            check_pixel(&decoded, 2u, 1u, 100u, 100u, 100u,
                        "strided GRAY8 still GIF reads padded rows correctly");
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(gif);
    }
    {
        uint8_t gray_pixels[2][4u * 4u];
        QwImagePixels gray_images[2];
        const QwImagePixels *gray_frames[2];
        static const uint32_t gray_delays[2] = {70u, 80u};
        uint8_t *gif = NULL;
        size_t gif_size = 0u;
        size_t frame;
        memset(gray_images, 0, sizeof(gray_images));
        for (frame = 0u; frame < 2u; frame++) {
            memset(gray_pixels[frame], frame == 0u ? 20 : 100,
                   sizeof(gray_pixels[frame]));
            gray_images[frame].pixels = gray_pixels[frame];
            gray_images[frame].size = sizeof(gray_pixels[frame]);
            gray_images[frame].stride = 4u;
            gray_images[frame].width = 4u;
            gray_images[frame].height = 4u;
            gray_images[frame].format = QWIMAGE_PIXEL_GRAY8;
            gray_frames[frame] = &gray_images[frame];
        }
        status = qwimage_pixels_encode_gif_animation(
            gray_frames, gray_delays, 2u, 0u, &gif, &gif_size);
        CHECK(status == QW_STATUS_OK && gif != NULL && gif_size > 0u,
              "GRAY8 GIF animation encodes two frames");
        if (status == QW_STATUS_OK && gif != NULL) {
            QwImagePixels decoded;
            uint32_t delay_ms = 0u, loop_count = 1u;
            int has_loop = -1;
            memset(&decoded, 0, sizeof(decoded));
            CHECK(qwimage_pixels_decode_frame(gif, gif_size, 0u, &decoded) ==
                          QW_STATUS_OK,
                  "GRAY8 GIF animation frame decodes");
            check_pixel(&decoded, 1u, 1u, 20u, 20u, 20u,
                        "GRAY8 GIF frame 0 gray value stays identity");
            qwimage_pixels_release(&decoded);
            memset(&decoded, 0, sizeof(decoded));
            CHECK(qwimage_pixels_decode_frame(gif, gif_size, 1u, &decoded) ==
                          QW_STATUS_OK,
                  "GRAY8 GIF animation frame 1 decodes");
            check_pixel(&decoded, 2u, 2u, 100u, 100u, 100u,
                        "GRAY8 GIF frame 1 gray value stays identity");
            qwimage_pixels_release(&decoded);
            CHECK(qwimage_pixels_animation_timing(
                      gif, gif_size, 1u, &delay_ms, &loop_count,
                      &has_loop) == QW_STATUS_OK &&
                      delay_ms == 80u && loop_count == 0u && has_loop == 1,
                  "GRAY8 GIF timing reports 80 ms and infinite loop");
            qwimage_pixels_buffer_release(gif);
        }
    }
    {
        enum { LIMIT_FRAME_COUNT = 65535 };
        uint8_t pixels[4096];
        QwImagePixels frame;
        const QwImagePixels **limit_frames;
        uint32_t *limit_delays;
        uint8_t *bad = (uint8_t *)1;
        size_t bad_size = 99u;
        uint32_t state = 1u;
        size_t i;
        limit_frames = (const QwImagePixels **)malloc(
            (size_t)LIMIT_FRAME_COUNT * sizeof(*limit_frames));
        limit_delays =
            (uint32_t *)malloc((size_t)LIMIT_FRAME_COUNT * sizeof(uint32_t));
        CHECK(limit_frames != NULL && limit_delays != NULL,
              "allocate GIF resource-limit frame lists");
        if (limit_frames != NULL && limit_delays != NULL) {
            for (i = 0u; i < sizeof(pixels); i++) {
                state = state * 1664525u + 1013904223u;
                pixels[i] = (uint8_t)(state >> 24);
            }
            memset(&frame, 0, sizeof(frame));
            frame.pixels = pixels;
            frame.size = sizeof(pixels);
            frame.stride = (uint32_t)sizeof(pixels);
            frame.width = (uint32_t)sizeof(pixels);
            frame.height = 1u;
            frame.format = QWIMAGE_PIXEL_GRAY8;
            for (i = 0u; i < LIMIT_FRAME_COUNT; i++) {
                limit_frames[i] = &frame;
                limit_delays[i] = 10u;
            }
            status = qwimage_pixels_encode_gif_animation(
                limit_frames, limit_delays, LIMIT_FRAME_COUNT, 0u, &bad,
                &bad_size);
            CHECK(status == QW_STATUS_ERR_RESOURCE_LIMIT && bad == NULL &&
                      bad_size == 0u,
                  "GIF animation output budget returns RESOURCE_LIMIT");
        }
        free(limit_frames);
        free(limit_delays);
    }
    printf("image_gif_compose_test: %d checks, %d failures\n", checks,
           failures);
    return failures != 0 ? 1 : 0;
}
