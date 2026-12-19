/* Image encoder tests: PNG/BMP/TIFF round-trip through the decode API. */

#include <quirewise/image/pixels.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void fail(const char *message)
{
    fprintf(stderr, "FAIL: %s\n", message);
    exit(1);
}

static int pixel_matches(const QwImagePixels *decoded, unsigned row, unsigned column,
                         const uint8_t *expected, size_t expected_stride,
                         int expected_gray)
{
    const uint8_t *actual = decoded->pixels + (size_t)row * decoded->stride;

    if (decoded->format == QWIMAGE_PIXEL_GRAY8) {
        if (!expected_gray) return 0;
        return actual[column] == expected[(size_t)row * expected_stride +
                                          (size_t)column];
    }
    if (expected_gray) {
        uint8_t value =
            expected[(size_t)row * expected_stride + (size_t)column];
        const uint8_t *pixel = actual + (size_t)column * 3u;
        return pixel[0] == value && pixel[1] == value && pixel[2] == value;
    }
    return memcmp(actual + (size_t)column * 3u,
                  expected + (size_t)row * expected_stride +
                      (size_t)column * 3u,
                  3u) == 0;
}

static int decode_and_compare(const uint8_t *bytes, size_t size,
                              uint32_t width, uint32_t height,
                              const uint8_t *expected, size_t expected_stride,
                              int expected_gray)
{
    QwImagePixels decoded;
    unsigned row;

    memset(&decoded, 0, sizeof(decoded));
    if (qwimage_pixels_decode(bytes, size, &decoded) != QW_STATUS_OK ||
        !decoded.pixels) {
        fprintf(stderr, "decode failed for %zu bytes\n", size);
        return 0;
    }
    if (decoded.width != width || decoded.height != height) {
        qwimage_pixels_release(&decoded);
        return 0;
    }
    for (row = 0u; row < height; ++row) {
        unsigned column;

        for (column = 0u; column < width; ++column) {
            if (!pixel_matches(&decoded, row, column, expected,
                               expected_stride, expected_gray)) {
                qwimage_pixels_release(&decoded);
                return 0;
            }
        }
    }
    qwimage_pixels_release(&decoded);
    return 1;
}

int main(void)
{
    static const uint8_t rgb_pixels[12] = {
        255u, 0u, 0u, 0u, 255u, 0u, 0u, 0u, 255u, 255u, 255u, 255u
    };
    static const uint8_t gray_pixels[4] = {0u, 85u, 170u, 255u};
    QwImagePixels rgb;
    QwImagePixels gray;
    QwImageEncodeFormat formats[] = { QWIMAGE_ENCODE_PNG,
                                      QWIMAGE_ENCODE_BMP,
                                      QWIMAGE_ENCODE_TIFF,
                                      QWIMAGE_ENCODE_WEBP,
                                      QWIMAGE_ENCODE_TGA,
                                      QWIMAGE_ENCODE_QOI,
                                      QWIMAGE_ENCODE_PPM,
                                      QWIMAGE_ENCODE_SGI,
                                      QWIMAGE_ENCODE_PCX,
                                      QWIMAGE_ENCODE_PAM,
                                      QWIMAGE_ENCODE_MTV,
                                      QWIMAGE_ENCODE_AVS,
                                      QWIMAGE_ENCODE_DDS,
                                      QWIMAGE_ENCODE_FARBFELD,
                                      QWIMAGE_ENCODE_AAI,
                                      QWIMAGE_ENCODE_RAS,
                                      QWIMAGE_ENCODE_MIFF };
    size_t index;

    memset(&rgb, 0, sizeof(rgb));
    rgb.pixels = (uint8_t *)rgb_pixels;
    rgb.size = sizeof(rgb_pixels);
    rgb.stride = 6u;
    rgb.width = 2u;
    rgb.height = 2u;
    rgb.format = QWIMAGE_PIXEL_RGB24;

    memset(&gray, 0, sizeof(gray));
    gray.pixels = (uint8_t *)gray_pixels;
    gray.size = sizeof(gray_pixels);
    gray.stride = 2u;
    gray.width = 2u;
    gray.height = 2u;
    gray.format = QWIMAGE_PIXEL_GRAY8;

    for (index = 0u; index < sizeof(formats) / sizeof(formats[0]); ++index) {
        uint8_t *encoded = NULL;
        size_t encoded_size = 0u;

        if (qwimage_pixels_encode(&rgb, formats[index], &encoded, &encoded_size) !=
                QW_STATUS_OK ||
            !encoded || !encoded_size)
            fail("RGB encode failed");
        if (!decode_and_compare(encoded, encoded_size, 2u, 2u, rgb_pixels, 6u,
                                0)) {
            fprintf(stderr, "FAIL: RGB format %d did not round-trip\n",
                    (int)formats[index]);
            exit(1);
        }
        if (formats[index] == QWIMAGE_ENCODE_PNG &&
            (encoded[0] != 0x89u || encoded[1] != 'P'))
            fail("PNG signature");
        if (formats[index] == QWIMAGE_ENCODE_BMP &&
            (encoded[0] != 'B' || encoded[1] != 'M'))
            fail("BMP signature");
        if (formats[index] == QWIMAGE_ENCODE_TIFF &&
            (encoded[0] != 'I' || encoded[1] != 'I' || encoded[2] != 42))
            fail("TIFF signature");
        qwimage_pixels_buffer_release(encoded);

        encoded = NULL;
        encoded_size = 0u;
        if (qwimage_pixels_encode(&gray, formats[index], &encoded, &encoded_size) !=
                QW_STATUS_OK ||
            !encoded || !encoded_size)
            fail("gray encode failed");
        if (!decode_and_compare(encoded, encoded_size, 2u, 2u, gray_pixels, 2u,
                                1)) {
            fprintf(stderr,
                    "FAIL: gray format %d did not round-trip\n",
                    (int)formats[index]);
            exit(1);
        }
        qwimage_pixels_buffer_release(encoded);
    }

    /* HDR is Radiance RGBE (gamma + exponent quantization): use a tolerance. */
    {
        static uint8_t gray_hdr[64];
        QwImagePixels gray_image;
        uint8_t *encoded = NULL;
        size_t encoded_size = 0u;
        QwImagePixels decoded;
        int index;

        for (index = 0; index < 64; ++index)
            gray_hdr[index] = (uint8_t)(index * 4);
        memset(&gray_image, 0, sizeof(gray_image));
        gray_image.pixels = gray_hdr;
        gray_image.size = sizeof(gray_hdr);
        gray_image.stride = 8u;
        gray_image.width = 8u;
        gray_image.height = 8u;
        gray_image.format = QWIMAGE_PIXEL_GRAY8;
        if (qwimage_pixels_encode(&gray_image, QWIMAGE_ENCODE_HDR, &encoded,
                            &encoded_size) != QW_STATUS_OK ||
            !encoded ||
            memcmp(encoded, "#?RADIANCE", 10u) != 0)
            fail("HDR encode failed");
        memset(&decoded, 0, sizeof(decoded));
        if (qwimage_pixels_decode(encoded, encoded_size, &decoded) != QW_STATUS_OK ||
            decoded.width != 8u || decoded.height != 8u || !decoded.pixels) {
            qwimage_pixels_buffer_release(encoded);
            fail("HDR did not decode");
        }
        for (index = 0; index < 64; ++index) {
            int value = decoded.pixels[(size_t)index * 3u];
            if (value < (int)gray_hdr[index] - 12 ||
                value > (int)gray_hdr[index] + 12) {
                qwimage_pixels_release(&decoded);
                qwimage_pixels_buffer_release(encoded);
                fail("HDR gray value drifted");
            }
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);

        encoded = NULL;
        encoded_size = 0u;
        if (qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_HDR, &encoded,
                            &encoded_size) != QW_STATUS_OK)
            fail("RGB HDR encode failed");
        memset(&decoded, 0, sizeof(decoded));
        if (qwimage_pixels_decode(encoded, encoded_size, &decoded) != QW_STATUS_OK ||
            !decoded.pixels) {
            qwimage_pixels_buffer_release(encoded);
            fail("RGB HDR did not decode");
        }
        for (index = 0; index < 4; ++index) {
            const uint8_t *actual =
                decoded.pixels +
                (size_t)(index / 2) * decoded.stride +
                (size_t)(index % 2) * 3u;
            const uint8_t *wanted = rgb_pixels + (size_t)index * 3u;
            int channel;
            for (channel = 0; channel < 3; ++channel) {
                if (abs((int)actual[channel] - wanted[channel]) > 40) {
                    qwimage_pixels_release(&decoded);
                    qwimage_pixels_buffer_release(encoded);
                    fail("RGB HDR color drifted too far");
                }
            }
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
    }
    /* GIF: Gray8 uses the identity palette (exact), RGB24 uses a 3:3:2 cube
     * with bin centers (lossy, checked with a tolerance). */
    {
        static uint8_t gray_gif[64];
        QwImagePixels gray_image;
        uint8_t *encoded = NULL;
        size_t encoded_size = 0u;
        QwImagePixels decoded;
        int index;

        for (index = 0; index < 64; ++index)
            gray_gif[index] = (uint8_t)(index * 4);
        memset(&gray_image, 0, sizeof(gray_image));
        gray_image.pixels = gray_gif;
        gray_image.size = sizeof(gray_gif);
        gray_image.stride = 8u;
        gray_image.width = 8u;
        gray_image.height = 8u;
        gray_image.format = QWIMAGE_PIXEL_GRAY8;
        if (qwimage_pixels_encode(&gray_image, QWIMAGE_ENCODE_GIF, &encoded,
                            &encoded_size) != QW_STATUS_OK ||
            !encoded || encoded_size < 6u ||
            memcmp(encoded, "GIF89a", 6u) != 0)
            fail("GIF encode failed");
        memset(&decoded, 0, sizeof(decoded));
        if (qwimage_pixels_decode(encoded, encoded_size, &decoded) != QW_STATUS_OK ||
            decoded.width != 8u || decoded.height != 8u || !decoded.pixels) {
            qwimage_pixels_buffer_release(encoded);
            fail("GIF did not decode");
        }
        for (index = 0; index < 64; ++index) {
            int value = decoded.format == QWIMAGE_PIXEL_GRAY8
                            ? decoded.pixels[index]
                            : decoded.pixels[index * 3];
            if (value < (int)gray_gif[index] - 2 ||
                value > (int)gray_gif[index] + 2) {
                qwimage_pixels_release(&decoded);
                qwimage_pixels_buffer_release(encoded);
                fail("GIF gray value drifted");
            }
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);

        encoded = NULL;
        encoded_size = 0u;
        if (qwimage_pixels_encode(&rgb, QWIMAGE_ENCODE_GIF, &encoded,
                            &encoded_size) != QW_STATUS_OK)
            fail("RGB GIF encode failed");
        memset(&decoded, 0, sizeof(decoded));
        if (qwimage_pixels_decode(encoded, encoded_size, &decoded) != QW_STATUS_OK ||
            !decoded.pixels) {
            qwimage_pixels_buffer_release(encoded);
            fail("RGB GIF did not decode");
        }
        for (index = 0; index < 4; ++index) {
            const uint8_t *actual =
                decoded.pixels +
                (size_t)(index / 2) * decoded.stride +
                (size_t)(index % 2) * 3u;
            const uint8_t *wanted = rgb_pixels + (size_t)index * 3u;
            int channel;
            for (channel = 0; channel < 3; ++channel) {
                if (abs((int)actual[channel] - wanted[channel]) > 40) {
                    qwimage_pixels_release(&decoded);
                    qwimage_pixels_buffer_release(encoded);
                    fail("RGB GIF color drifted too far");
                }
            }
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
    }

    /* Baseline JPEG is lossy: encode uniform 8x8 blocks so every pixel lands
     * in one DCT block, then check the decoded color within a tolerance. */
    {
        static uint8_t red_pixels[8u * 8u * 3u];
        static uint8_t gray_block[8u * 8u];
        QwImagePixels red;
        QwImagePixels gray_image;
        uint8_t *encoded = NULL;
        size_t encoded_size = 0u;
        QwImagePixels decoded;
        int row;
        int column;

        memset(red_pixels, 0, sizeof(red_pixels));
        memset(gray_block, 200, sizeof(gray_block));
        for (row = 0; row < 8; ++row) {
            for (column = 0; column < 8; ++column) {
                red_pixels[(row * 8 + column) * 3u + 0u] = 255u;
            }
        }
        memset(&red, 0, sizeof(red));
        red.pixels = red_pixels;
        red.size = sizeof(red_pixels);
        red.stride = 24u;
        red.width = 8u;
        red.height = 8u;
        red.format = QWIMAGE_PIXEL_RGB24;
        memset(&gray_image, 0, sizeof(gray_image));
        gray_image.pixels = gray_block;
        gray_image.size = sizeof(gray_block);
        gray_image.stride = 8u;
        gray_image.width = 8u;
        gray_image.height = 8u;
        gray_image.format = QWIMAGE_PIXEL_GRAY8;

        if (qwimage_pixels_encode(&red, QWIMAGE_ENCODE_JPEG, &encoded,
                            &encoded_size) != QW_STATUS_OK ||
            !encoded || encoded_size < 4u || encoded[0] != 0xffu ||
            encoded[1] != 0xd8u)
            fail("JPEG encode failed");
        memset(&decoded, 0, sizeof(decoded));
        if (qwimage_pixels_decode(encoded, encoded_size, &decoded) != QW_STATUS_OK ||
            decoded.width != 8u || decoded.height != 8u || !decoded.pixels) {
            if (decoded.pixels) qwimage_pixels_release(&decoded);
            qwimage_pixels_buffer_release(encoded);
            fail("JPEG output did not decode");
        }
        for (row = 0; row < 8; ++row) {
            for (column = 0; column < 8; ++column) {
                const uint8_t *pixel = decoded.pixels +
                                       (size_t)row * decoded.stride +
                                       (size_t)column * 3u;
                if (pixel[0] < 240u || pixel[1] > 20u || pixel[2] > 20u) {
                    fprintf(stderr,
                            "JPEG red block drifted: (%u,%u,%u) at %d,%d\n",
                            pixel[0], pixel[1], pixel[2], row, column);
                    qwimage_pixels_release(&decoded);
                    qwimage_pixels_buffer_release(encoded);
                    fail("JPEG color drifted");
                }
            }
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);

        encoded = NULL;
        encoded_size = 0u;
        if (qwimage_pixels_encode(&gray_image, QWIMAGE_ENCODE_JPEG, &encoded,
                            &encoded_size) != QW_STATUS_OK)
            fail("gray JPEG encode failed");
        memset(&decoded, 0, sizeof(decoded));
        if (qwimage_pixels_decode(encoded, encoded_size, &decoded) != QW_STATUS_OK ||
            !decoded.pixels) {
            if (decoded.pixels) qwimage_pixels_release(&decoded);
            qwimage_pixels_buffer_release(encoded);
            fail("gray JPEG did not decode");
        }
        for (row = 0; row < 8; ++row) {
            for (column = 0; column < 8; ++column) {
                unsigned value =
                    decoded.pixels[(size_t)row * decoded.stride +
                                   (size_t)column];
                if (value < 185u || value > 215u) {
                    qwimage_pixels_release(&decoded);
                    qwimage_pixels_buffer_release(encoded);
                    fail("gray JPEG value drifted");
                }
            }
        }
        qwimage_pixels_release(&decoded);
        qwimage_pixels_buffer_release(encoded);
    }

    if (qwimage_pixels_encode(NULL, QWIMAGE_ENCODE_PNG, NULL, NULL) !=
        QW_STATUS_ERR_INVALID_ARGUMENT)
        fail("NULL arguments were accepted");
    qwimage_pixels_buffer_release(NULL);
    puts("Quirewise image encoder tests passed");
    return 0;
}
