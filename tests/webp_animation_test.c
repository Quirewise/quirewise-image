#include "image_internal.h"
#include "../src/formats/image/webp_vp8_probs.h"

#include <quirewise/image/internal/image.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "webp_test_support.h"

#ifndef QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR
#define QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR "tests/data/webp"
#endif

int read_fixture(const char *name, uint8_t **out_bytes, size_t *out_size)
{
    char path[1024];
    FILE *file;
    long length;
    uint8_t *bytes;
    int written = snprintf(path, sizeof(path), "%s/%s",
                           QUIREWISE_IMAGE_WEBP_TEST_DATA_DIR, name);
    if (written < 0 || (size_t)written >= sizeof(path)) return 0;
    file = fopen(path, "rb");
    if (!file) return 0;
    if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) <= 0 ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 0;
    }
    bytes = (uint8_t *)malloc((size_t)length);
    if (!bytes) {
        fclose(file);
        return 0;
    }
    if (fread(bytes, 1u, (size_t)length, file) != (size_t)length) {
        free(bytes);
        fclose(file);
        return 0;
    }
    fclose(file);
    *out_bytes = bytes;
    *out_size = (size_t)length;
    return 1;
}

uint64_t checksum(const uint8_t *bytes, size_t size)
{
    uint64_t value = UINT64_C(1469598103934665603);
    for (size_t i = 0u; i < size; ++i) {
        value ^= bytes[i];
        value *= UINT64_C(1099511628211);
    }
    return value;
}

static uint32_t test_read_u32_le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void test_write_u32_le(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static int expect_webp_parse_status(const char *case_name,
                                    const void *data,
                                    size_t size,
                                    int expected_status)
{
    QwWebPDocument document = {0};
    uint32_t width = 0u;
    uint32_t height = 0u;
    int has_animation = 0;
    int rc = qwimage_webp_parse(data, size, &width, &height, &has_animation);

    if (rc != expected_status) {
        fprintf(stderr,
                "WebP %s parse returned %d, expected %d\n",
                case_name, rc, expected_status);
        return 0;
    }
    rc = qwimage_webp_document_parse(data, size, &document);
    if (rc != expected_status || document.frames || document.frame_count ||
        document.width || document.height) {
        fprintf(stderr,
                "WebP %s document parse returned %d, expected %d\n",
                case_name, rc, expected_status);
        qwimage_webp_document_clear(&document);
        return 0;
    }
    qwimage_webp_document_clear(&document);
    return 1;
}

static int test_webp_malformed_inputs_and_limits(void)
{
    static const uint8_t bad_padding_webp[22] = {
        'R', 'I', 'F', 'F', 14u, 0u, 0u, 0u,
        'W', 'E', 'B', 'P', 'J', 'U', 'N', 'K',
        1u, 0u, 0u, 0u, 0x42u, 0x7fu
    };
    uint8_t *valid = NULL;
    uint8_t *mutated = NULL;
    uint8_t *animation = NULL;
    uint8_t *many_frames = NULL;
    size_t valid_size = 0u;
    size_t animation_size = 0u;
    size_t many_frames_size = 0u;
    int rc;

    if (!expect_webp_parse_status("null input", NULL, 0u,
                                  QW_STATUS_ERR_FORMAT) ||
        qwimage_webp_document_parse(NULL, 0u, NULL) !=
            QW_STATUS_ERR_INVALID_ARGUMENT ||
        !read_fixture("vp8_quantizer_q5_31x17.webp", &valid, &valid_size)) {
        return 0;
    }
    mutated = (uint8_t *)malloc(valid_size);
    if (!mutated) goto fail;

    if (!expect_webp_parse_status("empty payload", valid, 0u,
                                  QW_STATUS_ERR_FORMAT) ||
        !expect_webp_parse_status("truncated RIFF header", valid, 11u,
                                  QW_STATUS_ERR_FORMAT)) {
        goto fail;
    }

    memcpy(mutated, valid, valid_size);
    mutated[0] ^= 1u;
    if (!expect_webp_parse_status("bad RIFF signature", mutated, valid_size,
                                  QW_STATUS_ERR_FORMAT)) {
        goto fail;
    }
    memcpy(mutated, valid, valid_size);
    mutated[8] ^= 1u;
    if (!expect_webp_parse_status("bad WEBP signature", mutated, valid_size,
                                  QW_STATUS_ERR_FORMAT)) {
        goto fail;
    }
    memcpy(mutated, valid, valid_size);
    mutated[4] |= 1u;
    if (!expect_webp_parse_status("odd RIFF size", mutated, valid_size,
                                  QW_STATUS_ERR_FORMAT)) {
        goto fail;
    }
    memcpy(mutated, valid, valid_size);
    test_write_u32_le(mutated + 4u, UINT32_MAX);
    if (!expect_webp_parse_status("RIFF size beyond input", mutated,
                                  valid_size, QW_STATUS_ERR_FORMAT)) {
        goto fail;
    }
    memcpy(mutated, valid, valid_size);
    test_write_u32_le(mutated + 16u, UINT32_MAX);
    if (!expect_webp_parse_status("chunk size beyond RIFF", mutated,
                                  valid_size, QW_STATUS_ERR_FORMAT)) {
        goto fail;
    }
    memcpy(mutated, valid, valid_size);
    memcpy(mutated + 12u, "JUNK", 4u);
    if (!expect_webp_parse_status("unsupported first chunk", mutated,
                                  valid_size, QW_STATUS_ERR_FORMAT) ||
        !expect_webp_parse_status("nonzero odd-chunk padding",
                                  bad_padding_webp,
                                  sizeof(bad_padding_webp),
                                  QW_STATUS_ERR_FORMAT)) {
        goto fail;
    }

    memcpy(mutated, valid, valid_size);
    test_write_u32_le(mutated + 16u, UINT32_MAX);
    {
        QwImage image = {0};
        rc = qwimage_decode(mutated, valid_size, &image);
        if (rc != QWIMAGE_ERR_FORMAT || image.pixels || image.size ||
            image.width || image.height) {
            fprintf(stderr,
                    "public WebP decode malformed-input result mismatch (%d)\n",
                    rc);
            qwimage_free(&image);
            goto fail;
        }
    }
    {
        QwWebPAnimation *result = NULL;
        size_t frame_count = 99u;
        rc = qwimage_webp_animation_create(mutated, valid_size, &result,
                                      &frame_count);
        if (rc != QW_STATUS_ERR_FORMAT || result || frame_count != 0u) {
            fprintf(stderr,
                    "public WebP animation malformed-input result mismatch (%d, %zu)\n",
                    rc, frame_count);
            qwimage_webp_animation_free(result);
            goto fail;
        }
    }

    if (!read_fixture("rgb_frames_u1.webp", &animation, &animation_size) ||
        animation_size < 30u || memcmp(animation + 12u, "VP8X", 4u) != 0) {
        fprintf(stderr, "WebP animation resource-limit fixture invalid\n");
        goto fail;
    }
    {
        uint8_t *resized = (uint8_t *)realloc(mutated, animation_size);
        if (!resized) goto fail;
        mutated = resized;
    }
    memcpy(mutated, animation, animation_size);
    mutated[24] = 0xffu;
    mutated[25] = 0xffu;
    mutated[26] = 0xffu;
    if (!expect_webp_parse_status("oversized animation canvas", mutated,
                                  animation_size,
                                  QW_STATUS_ERR_RESOURCE_LIMIT)) {
        goto fail;
    }

    {
        size_t riff_end = (size_t)test_read_u32_le(animation + 4u) + 8u;
        size_t position = 12u;
        size_t prefix_size = 0u;
        size_t frame_offset = 0u;
        size_t frame_chunk_size = 0u;
        const size_t frame_limit_plus_one = 4097u;

        while (position <= riff_end && riff_end - position >= 8u) {
            uint32_t payload_size = test_read_u32_le(animation + position + 4u);
            size_t padded_size;
            size_t chunk_size;
            if ((size_t)payload_size >
                SIZE_MAX - (size_t)(payload_size & 1u)) {
                goto fail;
            }
            padded_size = (size_t)payload_size +
                          (size_t)(payload_size & 1u);
            if (padded_size > SIZE_MAX - 8u) goto fail;
            chunk_size = 8u + padded_size;
            if (chunk_size > riff_end - position) goto fail;
            if (memcmp(animation + position, "ANMF", 4u) == 0) {
                prefix_size = position;
                frame_offset = position;
                frame_chunk_size = chunk_size;
                break;
            }
            position += chunk_size;
        }
        if (!frame_chunk_size ||
            frame_chunk_size >
                (SIZE_MAX - prefix_size) / frame_limit_plus_one) {
            fprintf(stderr, "WebP animation frame-limit source invalid\n");
            goto fail;
        }
        many_frames_size = prefix_size +
                           frame_chunk_size * frame_limit_plus_one;
        if (many_frames_size < 8u ||
            many_frames_size - 8u > UINT32_MAX) {
            fprintf(stderr, "WebP animation frame-limit size overflow\n");
            goto fail;
        }
        many_frames = (uint8_t *)malloc(many_frames_size);
        if (!many_frames) goto fail;
        memcpy(many_frames, animation, prefix_size);
        for (size_t i = 0u; i < frame_limit_plus_one; ++i) {
            memcpy(many_frames + prefix_size + i * frame_chunk_size,
                   animation + frame_offset, frame_chunk_size);
        }
        test_write_u32_le(many_frames + 4u,
                          (uint32_t)(many_frames_size - 8u));
        if (!expect_webp_parse_status("animation frame-count limit",
                                      many_frames, many_frames_size,
                                      QW_STATUS_ERR_RESOURCE_LIMIT)) {
            goto fail;
        }
    }

    fprintf(stderr,
            "WebP malformed-input and resource tests: RIFF/chunk failures, public decode errors, canvas cap, and 4096-frame cap passed\n");
    free(many_frames);
    free(animation);
    free(mutated);
    free(valid);
    return 1;

fail:
    free(many_frames);
    free(animation);
    free(mutated);
    free(valid);
    return 0;
}

static uint32_t test_mutation_next_u32(uint32_t *state)
{
    *state = *state * UINT32_C(1664525) + UINT32_C(1013904223);
    return *state;
}

static int test_webp_deterministic_mutations(void)
{
    const uint32_t initial_seed = UINT32_C(0x51a9f00d);
    uint32_t random_state = initial_seed;
    uint8_t *fixture = NULL;
    uint8_t *mutated = NULL;
    size_t fixture_size = 0u;
    size_t parsed_documents = 0u;
    size_t decode_attempts = 0u;
    const size_t iteration_count = 512u;
    int rc;

    if (!read_fixture("vp8_quantizer_q5_31x17.webp", &fixture,
                      &fixture_size)) {
        return 0;
    }
    mutated = (uint8_t *)malloc(fixture_size);
    if (!mutated) goto fail;

    for (size_t iteration = 0u; iteration < iteration_count; ++iteration) {
        QwWebPDocument document = {0};
        uint32_t width = 0u;
        uint32_t height = 0u;
        int has_animation = 0;
        size_t input_size = fixture_size;
        int parse_rc;
        int document_rc;

        memcpy(mutated, fixture, fixture_size);
        for (uint32_t edit = 0u;
             edit < 1u + test_mutation_next_u32(&random_state) % 8u;
             ++edit) {
            size_t offset = (size_t)(
                test_mutation_next_u32(&random_state) % fixture_size);
            uint8_t bit = (uint8_t)(1u << (
                test_mutation_next_u32(&random_state) % 8u));
            mutated[offset] ^= bit;
        }
        if ((iteration & 3u) == 0u) {
            input_size = (size_t)(
                test_mutation_next_u32(&random_state) % (fixture_size + 1u));
        }

        parse_rc = qwimage_webp_parse(mutated, input_size, &width, &height,
                                 &has_animation);
        document_rc = qwimage_webp_document_parse(mutated, input_size, &document);
        if (document_rc != parse_rc &&
            document_rc != QW_STATUS_ERR_OUT_OF_MEMORY) {
            fprintf(stderr,
                    "WebP mutation %zu parser/document status mismatch (%d, %d)\n",
                    iteration, parse_rc, document_rc);
            qwimage_webp_document_clear(&document);
            goto fail;
        }
        if (document_rc == QW_STATUS_OK) {
            QwImage image = {0};
            ++parsed_documents;
            if (!document.width || !document.height ||
                !document.frame_count || !document.frames ||
                document.frame_count > 4096u) {
                fprintf(stderr,
                        "WebP mutation %zu produced invalid document state\n",
                        iteration);
                qwimage_webp_document_clear(&document);
                goto fail;
            }
            ++decode_attempts;
            rc = qwimage_decode(mutated, input_size, &image);
            if (rc == QWIMAGE_OK) {
                if (!image.pixels || !image.width || !image.height ||
                    !image.size || !image.stride) {
                    fprintf(stderr,
                            "WebP mutation %zu produced an invalid image\n",
                            iteration);
                    qwimage_free(&image);
                    qwimage_webp_document_clear(&document);
                    goto fail;
                }
            } else if (image.pixels || image.width || image.height ||
                       image.size || image.stride) {
                fprintf(stderr,
                        "WebP mutation %zu left partial image output (%d)\n",
                        iteration, rc);
                qwimage_free(&image);
                qwimage_webp_document_clear(&document);
                goto fail;
            }
            qwimage_free(&image);
        } else if (document.frames || document.frame_count ||
                   document.width || document.height) {
            fprintf(stderr,
                    "WebP mutation %zu left partial document output (%d)\n",
                    iteration, document_rc);
            qwimage_webp_document_clear(&document);
            goto fail;
        }
        qwimage_webp_document_clear(&document);
    }

    fprintf(stderr,
            "WebP deterministic mutation smoke: %zu cases seed=0x%08x, parsed=%zu, decode attempts=%zu\n",
            iteration_count, initial_seed, parsed_documents, decode_attempts);
    free(mutated);
    free(fixture);
    return 1;

fail:
    free(mutated);
    free(fixture);
    return 0;
}

static int test_still_image(void)
{
    uint8_t *bytes = NULL;
    size_t size = 0u;
    QwWebPDocument document = {0};
    QwImage image = {0};
    uint8_t *rgba = NULL;
    size_t mismatch_count = 0u;
    int rc;
    if (!read_fixture("rgb_u1.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.width != 31u ||
        document.height != 32u || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8L) {
        fprintf(stderr, "still WebP metadata check failed (%d)\n", rc);
        qwimage_webp_document_clear(&document);
        free(bytes);
        return 0;
    }
    rc = qwimage_webp_vp8l_decode(document.frames[0].image_data,
                             document.frames[0].image_size,
                             document.width, document.height, &rgba);
    if (rc != QW_STATUS_OK || !rgba ||
        checksum(rgba, 31u * 32u * 4u) !=
            UINT64_C(14343047214590250468)) {
        fprintf(stderr, "internal VP8L decode/golden check failed (%d)\n", rc);
        free(rgba);
        qwimage_webp_document_clear(&document);
        free(bytes);
        return 0;
    }
    rc = qwimage_decode(bytes, size, &image);
    if (rc != QWIMAGE_OK || image.width != 31u || image.height != 32u ||
        image.format != QWIMAGE_PIXEL_RGB24 || image.stride != 31u * 3u ||
        image.size != 31u * 32u * 3u ||
        checksum(image.pixels, image.size) != UINT64_C(5470596801655083028)) {
        fprintf(stderr, "still WebP decode check failed (%d)\n", rc);
        free(rgba);
        qwimage_free(&image);
        qwimage_webp_document_clear(&document);
        free(bytes);
        return 0;
    }
    for (size_t i = 0u; i < 31u * 32u; ++i) {
        uint32_t alpha = rgba[i * 4u + 3u];
        for (size_t channel = 0u; channel < 3u; ++channel) {
            uint8_t expected = (uint8_t)(
                ((uint32_t)rgba[i * 4u + channel] * alpha +
                 255u * (255u - alpha) + 127u) / 255u);
            if (image.pixels[i * 3u + channel] != expected) {
                if (mismatch_count < 8u) {
                    fprintf(stderr,
                            "internal VP8L pixel mismatch at %zu/%zu: got=%u expected=%u rgba=%u,%u,%u,%u\n",
                            i, channel, image.pixels[i * 3u + channel], expected,
                            rgba[i * 4u], rgba[i * 4u + 1u],
                            rgba[i * 4u + 2u], rgba[i * 4u + 3u]);
                }
                ++mismatch_count;
            }
        }
    }
    if (mismatch_count) {
        fprintf(stderr, "internal VP8L total channel mismatches: %zu\n",
                mismatch_count);
        free(rgba);
        qwimage_free(&image);
        qwimage_webp_document_clear(&document);
        free(bytes);
        return 0;
    }
    printf("still WebP: %ux%u checksum=%llu\n", image.width, image.height,
           (unsigned long long)checksum(image.pixels, image.size));
    free(rgba);
    qwimage_free(&image);
    qwimage_webp_document_clear(&document);
    free(bytes);
    return 1;
}

static int test_animation(void)
{
    static const uint64_t expected_rgb_checksums[11] = {
        UINT64_C(5470596801655083028), UINT64_C(271011114156094671),
        UINT64_C(2682042060637973892), UINT64_C(5051291675727940161),
        UINT64_C(8892731812114302595), UINT64_C(12391003480602562399),
        UINT64_C(5815960801826482567), UINT64_C(15813960959045415402),
        UINT64_C(11722307100702831672), UINT64_C(2998413612456744324),
        UINT64_C(10866955581310141172)
    };
    uint8_t *bytes = NULL;
    size_t size = 0u;
    size_t frame_count = 0u;
    uint64_t first_checksum = 0u;
    uint64_t last_checksum = 0u;
    QwWebPDocument document = {0};
    QwWebPAnimation *animation = NULL;
    int rc;
    if (!read_fixture("rgb_frames_u1.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || !document.has_animation ||
        document.width != 31u || document.height != 32u ||
        document.frame_count != 11u || document.loop_count != 0u) {
        fprintf(stderr, "lossless animation metadata failed (%d)\n", rc);
        qwimage_webp_document_clear(&document);
        free(bytes);
        return 0;
    }
    for (size_t i = 0u; i < document.frame_count; ++i) {
        const QwWebPFrame *frame = &document.frames[i];
        if (frame->codec != QW_WEBP_CODEC_VP8L || frame->x != 0u ||
            frame->y != 0u || frame->width != 31u || frame->height != 32u ||
            frame->duration_ms != 100u || frame->has_alpha) {
            fprintf(stderr, "lossless animation frame metadata failed at %zu\n",
                    i);
            qwimage_webp_document_clear(&document);
            free(bytes);
            return 0;
        }
    }
    qwimage_webp_document_clear(&document);
    rc = qwimage_webp_animation_create(bytes, size, &animation, &frame_count);
    free(bytes);
    if (rc != QW_STATUS_OK || frame_count != 11u) {
        fprintf(stderr, "animation create failed (%d, %zu frames)\n",
                rc, frame_count);
        qwimage_webp_animation_free(animation);
        return 0;
    }
    for (size_t i = 0u; i < frame_count; ++i) {
        QwPageImage page = {0};
        uint32_t duration_ms = 0u;
        rc = qwimage_webp_animation_frame_duration(animation, i, &duration_ms);
        if (rc != QW_STATUS_OK || duration_ms != 100u) {
            fprintf(stderr, "frame %zu duration check failed (%d, %u)\n",
                    i, rc, duration_ms);
            qwimage_webp_animation_free(animation);
            return 0;
        }
        rc = qwimage_webp_animation_read(animation, i, &page);
        if (rc != QW_STATUS_OK || page.width != 31u || page.height != 32u ||
            page.kind != QW_PAGE_IMAGE_RGB24 ||
            page.size != 31u * 32u * 3u || !page.data) {
            fprintf(stderr, "frame %zu decode check failed (%d)\n", i, rc);
            qwimage_release_page(&page);
            qwimage_webp_animation_free(animation);
            return 0;
        }
        {
            uint64_t actual_checksum = checksum(page.data, page.size);
            if (actual_checksum != expected_rgb_checksums[i]) {
                fprintf(stderr,
                        "lossless animation RGB golden failed at %zu: %llu\n",
                        i, (unsigned long long)actual_checksum);
                qwimage_release_page(&page);
                qwimage_webp_animation_free(animation);
                return 0;
            }
            if (i == 0u) first_checksum = actual_checksum;
            if (i + 1u == frame_count) last_checksum = actual_checksum;
        }
        qwimage_release_page(&page);
    }
    if (first_checksum == last_checksum) {
        fprintf(stderr, "animation fixture did not produce distinct frames\n");
        qwimage_webp_animation_free(animation);
        return 0;
    }
    {
        QwPageImage repeated = {0};
        rc = qwimage_webp_animation_read(animation, 0u, &repeated);
        if (rc != QW_STATUS_OK || checksum(repeated.data, repeated.size) !=
                                  expected_rgb_checksums[0]) {
            fprintf(stderr, "animation seek/reset check failed (%d)\n", rc);
            qwimage_release_page(&repeated);
            qwimage_webp_animation_free(animation);
            return 0;
        }
        qwimage_release_page(&repeated);
    }
    printf("animation WebP: %zu frames, duration=100ms, first=%llu last=%llu\n",
           frame_count, (unsigned long long)first_checksum,
           (unsigned long long)last_checksum);
    qwimage_webp_animation_free(animation);
    return 1;
}

static int test_lossy_vp8_animation(void)
{
    static const uint32_t expected_durations[3] = {100u, 120u, 140u};
    static const uint64_t expected_rgb_checksums[3] = {
        UINT64_C(12616517728337661522),
        UINT64_C(12738557293009468166),
        UINT64_C(10601102309909307404)
    };
    uint8_t *bytes = NULL;
    size_t size = 0u;
    size_t frame_count = 0u;
    QwWebPDocument document = {0};
    QwWebPAnimation *animation = NULL;
    int rc;

    if (!read_fixture("vp8_context_animation.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || !document.has_animation ||
        document.width != 64u || document.height != 64u ||
        document.frame_count != 3u || document.loop_count != 2u) {
        fprintf(stderr, "lossy VP8 animation metadata failed (%d)\n", rc);
        goto fail;
    }
    for (size_t i = 0u; i < document.frame_count; ++i) {
        if (document.frames[i].codec != QW_WEBP_CODEC_VP8 ||
            document.frames[i].width != 64u ||
            document.frames[i].height != 64u ||
            document.frames[i].duration_ms != expected_durations[i]) {
            fprintf(stderr, "lossy VP8 animation frame metadata failed at %zu\n",
                    i);
            goto fail;
        }
    }
    rc = qwimage_webp_animation_create(bytes, size, &animation, &frame_count);
    qwimage_webp_document_clear(&document);
    if (rc != QW_STATUS_OK || frame_count != 3u || !animation) {
        fprintf(stderr, "lossy VP8 animation create failed (%d, %zu)\n",
                rc, frame_count);
        goto fail;
    }
    free(bytes);
    bytes = NULL;

    for (size_t i = 0u; i < frame_count; ++i) {
        QwPageImage page = {0};
        uint32_t duration = 0u;
        rc = qwimage_webp_animation_frame_duration(animation, i, &duration);
        if (rc != QW_STATUS_OK || duration != expected_durations[i]) {
            fprintf(stderr, "lossy VP8 animation duration failed at %zu (%d)\n",
                    i, rc);
            qwimage_webp_animation_free(animation);
            return 0;
        }
        rc = qwimage_webp_animation_read(animation, i, &page);
        if (rc != QW_STATUS_OK || page.width != 64u || page.height != 64u ||
            page.kind != QW_PAGE_IMAGE_RGB24 ||
            page.size != 64u * 64u * 3u || !page.data ||
            checksum(page.data, page.size) != expected_rgb_checksums[i]) {
            fprintf(stderr, "lossy VP8 animation RGB golden failed at %zu (%d)\n",
                    i, rc);
            qwimage_release_page(&page);
            qwimage_webp_animation_free(animation);
            return 0;
        }
        qwimage_release_page(&page);
    }
    {
        QwPageImage repeated = {0};
        rc = qwimage_webp_animation_read(animation, 0u, &repeated);
        if (rc != QW_STATUS_OK || checksum(repeated.data, repeated.size) !=
                                  expected_rgb_checksums[0]) {
            fprintf(stderr, "lossy VP8 animation reset check failed (%d)\n", rc);
            qwimage_release_page(&repeated);
            qwimage_webp_animation_free(animation);
            return 0;
        }
        qwimage_release_page(&repeated);
    }
    fprintf(stderr,
            "lossy VP8 animation: three internal VP8 frames, durations 100/120/140 ms, RGB goldens and reset passed\n");
    qwimage_webp_animation_free(animation);
    return 1;

fail:
    qwimage_webp_document_clear(&document);
    qwimage_webp_animation_free(animation);
    free(bytes);
    return 0;
}

static int test_vp8l_alpha_fixture(void)
{
    uint8_t *bytes = NULL;
    uint8_t *rgba = NULL;
    size_t size = 0u;
    QwWebPDocument document = {0};
    QwImage image = {0};
    int rc;

    if (!read_fixture("rgba_lossless.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.width != 8u || document.height != 4u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8L ||
        !document.frames[0].has_alpha) {
        fprintf(stderr, "lossless alpha metadata check failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8l_decode(document.frames[0].image_data,
                             document.frames[0].image_size,
                             document.width, document.height, &rgba);
    if (rc != QW_STATUS_OK || !rgba ||
        checksum(rgba, 8u * 4u * 4u) !=
            UINT64_C(9196594025185228323)) {
        fprintf(stderr, "lossless alpha decode/golden check failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &image);
    if (rc != QWIMAGE_OK || image.width != 8u || image.height != 4u ||
        image.stride != 8u * 3u || image.size != 8u * 4u * 3u ||
        checksum(image.pixels, image.size) != UINT64_C(3875992943014453876)) {
        fprintf(stderr, "lossless alpha public decode failed (%d)\n", rc);
        goto fail;
    }
    for (uint32_t y = 0u; y < 4u; ++y) {
        for (uint32_t x = 0u; x < 8u; ++x) {
            size_t i = (size_t)y * 8u + x;
            uint8_t source[4] = {
                (uint8_t)(x * 31u + y * 7u),
                (uint8_t)(y * 61u + x * 9u),
                (uint8_t)(x * 17u + y * 43u),
                (uint8_t)(x * 29u + y * 47u)
            };
            uint32_t alpha = source[3];
            for (size_t channel = 0u; channel < 4u; ++channel) {
                if (rgba[i * 4u + channel] != source[channel]) {
                    fprintf(stderr, "lossless alpha RGBA mismatch at %zu/%zu\n",
                            i, channel);
                    goto fail;
                }
            }
            for (size_t channel = 0u; channel < 3u; ++channel) {
                uint8_t expected = (uint8_t)(
                    ((uint32_t)source[channel] * alpha +
                     255u * (255u - alpha) + 127u) / 255u);
                if (image.pixels[i * 3u + channel] != expected) {
                    fprintf(stderr,
                            "lossless alpha composition mismatch at %zu/%zu\n",
                            i, channel);
                    goto fail;
                }
            }
        }
    }
    qwimage_free(&image);
    qwimage_webp_document_clear(&document);
    free(rgba);
    free(bytes);
    return 1;

fail:
    qwimage_free(&image);
    qwimage_webp_document_clear(&document);
    free(rgba);
    free(bytes);
    return 0;
}

static int test_alpha_chunk(void)
{
    static const uint8_t expected_alpha[32] = {
        0u, 29u, 58u, 87u, 116u, 145u, 174u, 203u,
        47u, 76u, 105u, 134u, 163u, 192u, 221u, 250u,
        94u, 123u, 152u, 181u, 210u, 239u, 12u, 41u,
        141u, 170u, 199u, 228u, 1u, 30u, 59u, 88u
    };
    uint8_t *bytes = NULL;
    uint8_t *internal_alpha = NULL;
    size_t size = 0u;
    QwWebPDocument document = {0};
    QwImage image = {0};
    int rc;

    if (!read_fixture("rgba_alpha.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8 ||
        !document.frames[0].alpha_data) {
        fprintf(stderr, "VP8 alpha chunk metadata check failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_alpha_decode(document.frames[0].alpha_data,
                              document.frames[0].alpha_size,
                              document.width, document.height,
                              &internal_alpha);
    if (rc != QW_STATUS_OK || !internal_alpha || document.width != 8u ||
        document.height != 4u) {
        fprintf(stderr, "VP8 alpha chunk decode failed (%d)\n", rc);
        goto fail;
    }
    for (size_t i = 0u; i < sizeof(expected_alpha); ++i) {
        if (expected_alpha[i] != internal_alpha[i]) {
            fprintf(stderr, "VP8 alpha mismatch at %zu: got=%u expected=%u\n",
                    i, internal_alpha[i], expected_alpha[i]);
            goto fail;
        }
    }
    if (checksum(internal_alpha, sizeof(expected_alpha)) !=
        UINT64_C(3807058776228185547)) {
        fprintf(stderr, "VP8 alpha plane golden hash mismatch\n");
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &image);
    if (rc != QWIMAGE_OK || image.width != document.width ||
        image.height != document.height || image.stride != 8u * 3u ||
        image.size != 8u * 4u * 3u ||
        checksum(image.pixels, image.size) != UINT64_C(16152885979878361395)) {
        fprintf(stderr, "internal ALPH still decode failed (%d)\n", rc);
        goto fail;
    }
    printf("VP8 alpha chunk: %ux%u checksum=%llu\n", image.width,
           image.height, (unsigned long long)checksum(image.pixels, image.size));
    qwimage_free(&image);
    qwimage_webp_document_clear(&document);
    free(internal_alpha);
    free(bytes);
    return 1;

fail:
    qwimage_free(&image);
    qwimage_webp_document_clear(&document);
    free(internal_alpha);
    free(bytes);
    return 0;
}

typedef struct {
    int16_t u_dc[4];
    int16_t v_dc[4];
} TestWebPVP8ChromaDc;

static int test_vp8_probe_chroma_dc(
    void *context,
    size_t macroblock_x,
    size_t macroblock_y,
    const QwWebPVP8Macroblock *macroblock,
    const int16_t coefficients[25][16])
{
    TestWebPVP8ChromaDc *probe = (TestWebPVP8ChromaDc *)context;
    if (!probe || !macroblock || !coefficients ||
        macroblock_x != 0u || macroblock_y != 0u) {
        return QW_STATUS_ERR_FORMAT;
    }
    for (size_t block = 0u; block < 4u; ++block) {
        probe->u_dc[block] = coefficients[16u + block][0];
        probe->v_dc[block] = coefficients[20u + block][0];
    }
    return QW_STATUS_OK;
}

static int test_vp8_reconstruction_diagnostic(void)
{
    uint8_t *bytes = NULL;
    uint8_t *reconstructed = NULL;
    uint8_t *alpha = NULL;
    size_t size = 0u;
    size_t max_channel_error = 0u;
    size_t total_channel_error = 0u;
    size_t pixels;
    QwWebPVP8Header header = {0};
    QwWebPVP8Macroblock *macroblocks = NULL;
    size_t macroblock_count = 0u;
    TestWebPVP8ChromaDc chroma_dc = {{0}, {0}};
    QwWebPDocument document = {0};
    QwImage reference = {0};
    int rc;

    if (!read_fixture("rgba_alpha.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8 ||
        !document.frames[0].alpha_data) {
        fprintf(stderr, "VP8 reconstruction fixture parse failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        document.frames[0].image_data, document.frames[0].image_size,
        document.width, document.height, &header);
    if (rc == QW_STATUS_OK)
        rc = qwimage_webp_vp8_decode_macroblock_modes(
            document.frames[0].image_data, document.frames[0].image_size,
            &header, &macroblocks, &macroblock_count);
    if (rc != QW_STATUS_OK || macroblock_count != 1u ||
        macroblocks[0].y_mode != 4u || macroblocks[0].uv_mode != 2u) {
        fprintf(stderr,
                "VP8 diagnostic header parse failed (%d, %zu, y=%u, uv=%u)\n",
                rc, macroblock_count,
                macroblocks ? macroblocks[0].y_mode : 255u,
                macroblocks ? macroblocks[0].uv_mode : 255u);
        goto fail;
    }
    rc = qwimage_webp_vp8_decode_coefficients(
        document.frames[0].image_data, document.frames[0].image_size,
        &header, macroblocks, macroblock_count,
        test_vp8_probe_chroma_dc, &chroma_dc);
    if (rc != QW_STATUS_OK) {
        fprintf(stderr, "VP8 diagnostic coefficient decode failed (%d)\n", rc);
        goto fail;
    }
    {
        static const int16_t expected_v_dc[4] = {-5, 3, -8, -1};
        /* This fixture verifies that UV coefficient zero is decoded. */
        for (size_t block = 0u; block < 4u; ++block) {
            if (chroma_dc.u_dc[block] != 0 ||
                chroma_dc.v_dc[block] != expected_v_dc[block]) {
                fprintf(stderr,
                        "VP8 chroma DC coefficient check failed at block %zu: U=%d V=%d expected U=0 V=%d\n",
                        block, (int)chroma_dc.u_dc[block],
                        (int)chroma_dc.v_dc[block],
                        (int)expected_v_dc[block]);
                goto fail;
            }
        }
    }
    free(macroblocks);
    macroblocks = NULL;
    rc = qwimage_webp_vp8_decode_rgba(document.frames[0].image_data,
                                 document.frames[0].image_size,
                                 document.width, document.height,
                                 &reconstructed);
    if (rc != QW_STATUS_OK || !reconstructed) {
        fprintf(stderr, "internal VP8 reconstruction failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_alpha_decode(document.frames[0].alpha_data,
                              document.frames[0].alpha_size,
                              document.width, document.height, &alpha);
    if (rc != QW_STATUS_OK || !alpha) {
        fprintf(stderr, "internal VP8 alpha decode failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &reference);
    pixels = (size_t)document.width * document.height;
    if (rc != QWIMAGE_OK || reference.size != pixels * 3u) {
        fprintf(stderr, "VP8 reconstruction reference decode failed (%d)\n", rc);
        goto fail;
    }
    for (size_t i = 0u; i < pixels; ++i) {
        for (size_t channel = 0u; channel < 3u; ++channel) {
            uint8_t value = (uint8_t)(
                ((uint32_t)reconstructed[i * 4u + channel] * alpha[i] +
                 255u * (255u - alpha[i]) + 127u) / 255u);
            uint8_t expected = reference.pixels[i * 3u + channel];
            size_t error = value > expected ? value - expected : expected - value;
            if (error > max_channel_error) max_channel_error = error;
            total_channel_error += error;
        }
    }
    printf("VP8 reconstruction diagnostic: %ux%u, max RGB error=%zu, mean RGB error=%.3f\n",
           document.width, document.height, max_channel_error,
           (double)total_channel_error / (double)(pixels * 3u));
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(alpha);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 1;

fail:
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(alpha);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 0;
}

static int test_alpha_raw_filters(void)
{
    static const uint8_t expected[6] = {10u, 20u, 30u, 40u, 50u, 60u};
    static const uint8_t encoded[4][7] = {
        {0u, 10u, 20u, 30u, 40u, 50u, 60u},
        {4u, 10u, 10u, 10u, 30u, 10u, 10u},
        {8u, 10u, 10u, 10u, 30u, 30u, 30u},
        {12u, 10u, 10u, 10u, 30u, 0u, 0u}
    };
    for (size_t filter = 0u; filter < 4u; ++filter) {
        uint8_t *alpha = NULL;
        int rc = qwimage_webp_alpha_decode(encoded[filter], sizeof(encoded[filter]),
                                      3u, 2u, &alpha);
        if (rc != QW_STATUS_OK || !alpha ||
            memcmp(alpha, expected, sizeof(expected)) != 0) {
            fprintf(stderr, "raw ALPH filter %zu failed (%d)\n", filter, rc);
            free(alpha);
            return 0;
        }
        free(alpha);
    }
    return 1;
}



int main(void)
{
    if (!test_webp_malformed_inputs_and_limits()) return 1;
    if (!test_webp_deterministic_mutations()) return 1;
    if (!test_still_image()) return 1;
    if (!test_vp8l_alpha_fixture()) return 1;
    if (!test_alpha_chunk()) return 1;
    if (!test_vp8_reconstruction_diagnostic()) return 1;
    if (!test_alpha_raw_filters()) return 1;
    if (!test_vp8_bpred_above_right()) return 1;
    if (!test_vp8_probability_context_coverage()) return 1;
    if (!test_vp8_multimb_bpred_fixture()) return 1;
    if (!test_vp8_odd_dimensions()) return 1;
    if (!test_vp8_nonzero_loop_filter()) return 1;
    if (!test_vp8_coverage_vectors()) return 1;
    if (!test_vp8_multipartition_fixture()) return 1;
    if (!test_vp8_additional_partition_counts()) return 1;
    if (!test_vp8_keyframe_header()) return 1;
    if (!test_animation()) return 1;
    if (!test_lossy_vp8_animation()) return 1;
    return 0;
}
