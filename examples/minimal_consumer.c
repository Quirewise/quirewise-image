/*
 * Minimal installed-package consumer for Quirewise::Image.
 *
 * Built only against the installed public headers and the installed
 * Quirewise::Image CMake package; no private header directory is on the
 * include path.  Exercises the full public pixel path:
 *
 *   probe -> decode -> encode -> release
 *
 * The embedded input is a deterministic 1x1 opaque red RGBA PNG (the same
 * bytes used by the in-tree image_test.c).
 */

#include <quirewise/image/image.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const uint8_t kRedPng[] = {
    0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u,
    0x00u, 0x0Du, 0x49u, 0x48u, 0x44u, 0x52u, 0x00u, 0x00u, 0x00u, 0x01u,
    0x00u, 0x00u, 0x00u, 0x01u, 0x08u, 0x06u, 0x00u, 0x00u, 0x00u, 0x1Fu,
    0x15u, 0xC4u, 0x89u, 0x00u, 0x00u, 0x00u, 0x0Du, 0x49u, 0x44u, 0x41u,
    0x54u, 0x78u, 0x9Cu, 0x63u, 0xF8u, 0xCFu, 0xC0u, 0xF0u, 0x1Fu, 0x00u,
    0x05u, 0x00u, 0x01u, 0xFFu, 0x89u, 0x99u, 0x3Du, 0x1Du, 0x00u, 0x00u,
    0x00u, 0x00u, 0x49u, 0x45u, 0x4Eu, 0x44u, 0xAEu, 0x42u, 0x60u, 0x82u};

int main(void)
{
    QwImagePixels decoded;
    QwImagePixels redecoded;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    QwStatus status;

    printf("quirewise-image minimal consumer\n");
    printf("pixels abi: %u\n", (unsigned)qwimage_pixels_abi_version());
    if (quirewise_image_provider() == NULL) {
        fprintf(stderr, "provider surface unavailable\n");
        return 1;
    }

    if (qwimage_pixels_probe(kRedPng, sizeof(kRedPng)) != 1) {
        fprintf(stderr, "probe did not recognise the embedded PNG\n");
        return 1;
    }
    printf("probe: ok\n");

    memset(&decoded, 0, sizeof(decoded));
    status = qwimage_pixels_decode(kRedPng, sizeof(kRedPng), &decoded);
    if (status != QW_STATUS_OK) {
        fprintf(stderr, "decode failed: %s (%d)\n", qw_status_name(status),
                (int)status);
        return 1;
    }
    printf("decode: %ux%u format=%d stride=%zu size=%zu\n",
           (unsigned)decoded.width, (unsigned)decoded.height,
           (int)decoded.format, decoded.stride, decoded.size);
    if (decoded.width != 1u || decoded.height != 1u ||
        decoded.pixels == NULL || decoded.size != decoded.stride * decoded.height) {
        fprintf(stderr, "decoded image breaks the pixel contract\n");
        qwimage_pixels_release(&decoded);
        return 1;
    }

    status = qwimage_pixels_encode(&decoded, QWIMAGE_ENCODE_PNG, &encoded,
                                   &encoded_size);
    if (status != QW_STATUS_OK || encoded == NULL || encoded_size == 0u) {
        fprintf(stderr, "encode failed: %s (%d)\n", qw_status_name(status),
                (int)status);
        qwimage_pixels_release(&decoded);
        return 1;
    }
    printf("encode: png bytes=%zu\n", encoded_size);

    memset(&redecoded, 0, sizeof(redecoded));
    status = qwimage_pixels_decode(encoded, encoded_size, &redecoded);
    if (status != QW_STATUS_OK) {
        fprintf(stderr, "re-decode failed: %s (%d)\n", qw_status_name(status),
                (int)status);
        qwimage_pixels_buffer_release(encoded);
        qwimage_pixels_release(&decoded);
        return 1;
    }
    if (redecoded.width != decoded.width || redecoded.height != decoded.height ||
        redecoded.format != decoded.format || redecoded.size != decoded.size ||
        memcmp(redecoded.pixels, decoded.pixels, decoded.size) != 0) {
        fprintf(stderr, "encode/decode round trip changed the pixels\n");
        qwimage_pixels_release(&redecoded);
        qwimage_pixels_buffer_release(encoded);
        qwimage_pixels_release(&decoded);
        return 1;
    }
    printf("roundtrip: ok\n");

    qwimage_pixels_release(&redecoded);
    qwimage_pixels_buffer_release(encoded);
    qwimage_pixels_release(&decoded);
    printf("release: ok\n");
    return 0;
}
