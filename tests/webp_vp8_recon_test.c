/* WebP VP8 reconstruction tests: macroblock consumers, keyframe headers,
 * B_PRED above/right handling, coefficient and probability contexts. */

#include "image_internal.h"
#include "../src/formats/image/webp_vp8_probs.h"

#include <quirewise/image/internal/image.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "webp_test_support.h"

typedef struct TestVP8MacroblockConsumerState {
    size_t columns;
    size_t rows;
    size_t count;
} TestVP8MacroblockConsumerState;

static int test_vp8_macroblock_consumer(
    void *context,
    size_t macroblock_x,
    size_t macroblock_y,
    const QwWebPVP8Macroblock *macroblock,
    const int16_t coefficients[25][16])
{
    TestVP8MacroblockConsumerState *state =
        (TestVP8MacroblockConsumerState *)context;
    if (!state || !macroblock || !coefficients ||
        macroblock_x >= state->columns || macroblock_y >= state->rows) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (macroblock->skip_coeff) {
        for (size_t block = 0u; block < 25u; ++block) {
            for (size_t coefficient = 0u; coefficient < 16u; ++coefficient) {
                if (coefficients[block][coefficient] != 0) {
                    return QW_STATUS_ERR_FORMAT;
                }
            }
        }
    }
    ++state->count;
    return QW_STATUS_OK;
}

int test_vp8_keyframe_header(void)
{
    QwWebPDocument document = {0};
    QwWebPVP8Header header = {0};
    QwWebPVP8Macroblock *macroblocks = NULL;
    QwWebPVP8TokenPartition token_partitions[8] = {0};
    uint8_t *bytes = NULL;
    uint8_t *malformed = NULL;
    size_t size = 0u;
    size_t macroblock_count = 0u;
    size_t token_partition_count = 0u;
    TestVP8MacroblockConsumerState consumer_state = {0};
    const QwWebPFrame *frame;
    int rc;

    if (!read_fixture("rgba_alpha.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8) {
        fprintf(stderr, "VP8 fixture parse failed (%d)\n", rc);
        goto fail;
    }
    frame = &document.frames[0];
    rc = qwimage_webp_vp8_parse_keyframe_header(
        frame->image_data, frame->image_size,
        frame->width, frame->height, &header);
    if (rc != QW_STATUS_OK || header.width != frame->width ||
        header.height != frame->height || header.version > 3u ||
        header.color_space != 0u || header.clamp_type > 1u ||
        header.loop_filter_level > 63u ||
        header.loop_filter_sharpness > 7u ||
        (header.token_partition_count != 1u &&
         header.token_partition_count != 2u &&
         header.token_partition_count != 4u &&
         header.token_partition_count != 8u) ||
        !header.first_partition_size ||
        header.first_partition_offset > frame->image_size ||
        header.first_partition_position < 2u ||
        header.first_partition_position > header.first_partition_size ||
        header.first_partition_range < 128u ||
        header.first_partition_range > 255u ||
        (!header.skip_coeff_enabled && header.skip_coeff_probability != 0u)) {
        fprintf(stderr, "VP8 keyframe header parse failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_decode_macroblock_modes(
        frame->image_data, frame->image_size, &header,
        &macroblocks, &macroblock_count);
    if (rc != QW_STATUS_OK || macroblock_count !=
            ((size_t)(frame->width + 15u) / 16u) *
            ((size_t)(frame->height + 15u) / 16u)) {
        fprintf(stderr, "VP8 macroblock mode parse failed (%d, %zu)\n",
                rc, macroblock_count);
        goto fail;
    }
    for (size_t i = 0u; i < macroblock_count; ++i) {
        const QwWebPVP8Macroblock *macroblock = &macroblocks[i];
        if (macroblock->segment_id > 3u || macroblock->skip_coeff > 1u ||
            macroblock->y_mode > 4u || macroblock->uv_mode > 3u) {
            fprintf(stderr, "VP8 macroblock mode value out of range\n");
            goto fail;
        }
        for (size_t block = 0u; block < 16u; ++block) {
            if (macroblock->b_mode[block] > 9u) {
                fprintf(stderr, "VP8 subblock mode value out of range\n");
                goto fail;
            }
        }
    }
    rc = qwimage_webp_vp8_parse_token_partitions(
        frame->image_data, frame->image_size, &header,
        token_partitions, &token_partition_count);
    if (rc != QW_STATUS_OK ||
        token_partition_count != header.token_partition_count) {
        fprintf(stderr, "VP8 token partition parse failed (%d, %zu)\n",
                rc, token_partition_count);
        goto fail;
    }
    for (size_t i = 0u; i < token_partition_count; ++i) {
        if (!token_partitions[i].data || token_partitions[i].size < 2u) {
            fprintf(stderr, "VP8 token partition range is invalid\n");
            goto fail;
        }
    }
    rc = qwimage_webp_vp8_decode_token_coefficients(
        frame->image_data, frame->image_size, &header,
        macroblocks, macroblock_count);
    if (rc != QW_STATUS_OK) {
        fprintf(stderr, "VP8 coefficient token decode failed (%d)\n", rc);
        goto fail;
    }
    consumer_state.columns = ((size_t)frame->width + 15u) / 16u;
    consumer_state.rows = ((size_t)frame->height + 15u) / 16u;
    rc = qwimage_webp_vp8_decode_coefficients(
        frame->image_data, frame->image_size, &header,
        macroblocks, macroblock_count, test_vp8_macroblock_consumer,
        &consumer_state);
    if (rc != QW_STATUS_OK || consumer_state.count != macroblock_count) {
        fprintf(stderr, "VP8 coefficient consumer failed (%d, %zu)\n",
                rc, consumer_state.count);
        goto fail;
    }
    if (frame->image_size < 10u) goto fail;
    malformed = (uint8_t *)malloc(frame->image_size);
    if (!malformed) goto fail;
    memcpy(malformed, frame->image_data, frame->image_size);
    malformed[3] ^= 1u;
    rc = qwimage_webp_vp8_parse_keyframe_header(
        malformed, frame->image_size, frame->width, frame->height, &header);
    if (rc != QW_STATUS_ERR_FORMAT) {
        fprintf(stderr, "VP8 invalid start code was accepted (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        frame->image_data, 9u, frame->width, frame->height, &header);
    if (rc != QW_STATUS_ERR_FORMAT) {
        fprintf(stderr, "VP8 truncated keyframe header was accepted (%d)\n", rc);
        goto fail;
    }
    memcpy(malformed, frame->image_data, frame->image_size);
    malformed[0] = (uint8_t)((malformed[0] & 0x1fu) | 0x20u);
    malformed[1] = 0u;
    malformed[2] = 0u;
    rc = qwimage_webp_vp8_parse_keyframe_header(
        malformed, frame->image_size, frame->width, frame->height, &header);
    if (rc != QW_STATUS_ERR_FORMAT) {
        fprintf(stderr, "VP8 undersized first partition was accepted (%d)\n", rc);
        goto fail;
    }
    memcpy(malformed, frame->image_data, frame->image_size);
    malformed[0] = (uint8_t)((malformed[0] & 0x1fu) | 0x40u);
    malformed[1] = 0u;
    malformed[2] = 0u;
    rc = qwimage_webp_vp8_parse_keyframe_header(
        malformed, frame->image_size, frame->width, frame->height, &header);
    if (rc != QW_STATUS_ERR_FORMAT) {
        fprintf(stderr, "truncated VP8 coded frame header was accepted (%d)\n", rc);
        goto fail;
    }

    free(macroblocks);
    free(malformed);
    qwimage_webp_document_clear(&document);
    free(bytes);
    return 1;

fail:
    free(macroblocks);
    free(malformed);
    qwimage_webp_document_clear(&document);
    free(bytes);
    return 0;
}

int test_vp8_bpred_above_right(void)
{
    uint8_t plane[48u * 32u];
    uint8_t samples[4];
    static const uint8_t expected_middle[4] = {107u, 108u, 109u, 110u};
    for (size_t y = 0u; y < 32u; ++y) {
        for (size_t x = 0u; x < 48u; ++x)
            plane[y * 48u + x] = (uint8_t)(y * 5u + x);
    }
    for (size_t i = 0u; i < 4u; ++i)
        plane[19u * 48u + 32u + i] = (uint8_t)(240u + i);

    if (qwimage_webp_vp8_bpred_above_right(
            plane, 48u, 3u, 1u, 1u, samples) != QW_STATUS_OK ||
        memcmp(samples, expected_middle, sizeof(expected_middle)) != 0) {
        fprintf(stderr, "VP8 B_PRED above-right copy-down check failed\n");
        return 0;
    }
    if (qwimage_webp_vp8_bpred_above_right(
            plane, 48u, 3u, 2u, 1u, samples) != QW_STATUS_OK ||
        samples[0] != 122u || samples[1] != 122u ||
        samples[2] != 122u || samples[3] != 122u) {
        fprintf(stderr, "VP8 B_PRED frame-right edge check failed\n");
        return 0;
    }
    if (qwimage_webp_vp8_bpred_above_right(
            plane, 48u, 3u, 1u, 0u, samples) != QW_STATUS_OK ||
        samples[0] != 127u || samples[1] != 127u ||
        samples[2] != 127u || samples[3] != 127u) {
        fprintf(stderr, "VP8 B_PRED frame-top edge check failed\n");
        return 0;
    }
    if (qwimage_webp_vp8_bpred_above_right(
            plane, 48u, 3u, 3u, 1u, samples) !=
        QW_STATUS_ERR_INVALID_ARGUMENT) {
        fprintf(stderr, "VP8 B_PRED invalid macroblock was accepted\n");
        return 0;
    }
    return 1;
}



typedef struct {
    size_t macroblock_columns;
    uint8_t token_partition_count;
    uint8_t *above_context;
    uint8_t left_context[8][9];
    size_t token_context_counts[4][3];
} TestVP8CoefficientContextProbe;

typedef struct {
    size_t token_context_counts[4][3];
    uint32_t b_mode_context_mask[4];
    size_t b_mode_context_count;
    size_t exact_pixel_vectors;
} TestVP8ProbabilityContextCoverage;

static int test_vp8_probe_coefficient_block(
    TestVP8CoefficientContextProbe *probe,
    uint8_t left_context[9],
    uint8_t above_context[9],
    size_t token_type,
    size_t block,
    const int16_t coefficients[16])
{
    static const uint8_t left_context_index[25] = {
        0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u,
        2u, 2u, 2u, 2u, 3u, 3u, 3u, 3u,
        4u, 4u, 5u, 5u, 6u, 6u, 7u, 7u, 8u
    };
    static const uint8_t above_context_index[25] = {
        0u, 1u, 2u, 3u, 0u, 1u, 2u, 3u,
        0u, 1u, 2u, 3u, 0u, 1u, 2u, 3u,
        4u, 5u, 4u, 5u, 6u, 7u, 6u, 7u, 8u
    };
    size_t context;
    int has_coefficients = 0;

    if (!probe || !left_context || !above_context || !coefficients ||
        token_type >= 4u || block >= 25u) {
        return 0;
    }
    context = (size_t)left_context[left_context_index[block]] +
              above_context[above_context_index[block]];
    if (context >= 3u) return 0;
    ++probe->token_context_counts[token_type][context];
    for (size_t coefficient = 0u; coefficient < 16u; ++coefficient) {
        if (coefficients[coefficient] != 0) {
            has_coefficients = 1;
            break;
        }
    }
    left_context[left_context_index[block]] = (uint8_t)has_coefficients;
    above_context[above_context_index[block]] = (uint8_t)has_coefficients;
    return 1;
}

static int test_vp8_probe_coefficient_contexts(
    void *context,
    size_t macroblock_x,
    size_t macroblock_y,
    const QwWebPVP8Macroblock *macroblock,
    const int16_t coefficients[25][16])
{
    TestVP8CoefficientContextProbe *probe =
        (TestVP8CoefficientContextProbe *)context;
    uint8_t *left;
    uint8_t *above;
    size_t partition;

    if (!probe || !macroblock || !coefficients ||
        macroblock_x >= probe->macroblock_columns ||
        probe->token_partition_count == 0u ||
        probe->token_partition_count > 8u || macroblock->y_mode > 4u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    partition = macroblock_y % probe->token_partition_count;
    left = probe->left_context[partition];
    above = probe->above_context + macroblock_x * 9u;
    if (macroblock_x == 0u) memset(left, 0, 9u);
    if (macroblock->skip_coeff) {
        memset(left, 0, 8u);
        memset(above, 0, 8u);
        if (macroblock->y_mode != 4u) {
            left[8] = 0u;
            above[8] = 0u;
        }
        return QW_STATUS_OK;
    }
    if (macroblock->y_mode != 4u &&
        !test_vp8_probe_coefficient_block(
            probe, left, above, 1u, 24u, coefficients[24])) {
        return QW_STATUS_ERR_FORMAT;
    }
    for (size_t block = 0u; block < 16u; ++block) {
        size_t token_type = macroblock->y_mode == 4u ? 3u : 0u;
        if (!test_vp8_probe_coefficient_block(
                probe, left, above, token_type, block, coefficients[block])) {
            return QW_STATUS_ERR_FORMAT;
        }
    }
    for (size_t block = 16u; block < 24u; ++block) {
        if (!test_vp8_probe_coefficient_block(
                probe, left, above, 2u, block, coefficients[block])) {
            return QW_STATUS_ERR_FORMAT;
        }
    }
    return QW_STATUS_OK;
}

static int test_vp8_collect_b_mode_contexts(
    const QwWebPVP8Macroblock *macroblocks,
    size_t macroblock_columns,
    size_t macroblock_rows,
    TestVP8ProbabilityContextCoverage *coverage)
{
    static const uint8_t coarse_mode_to_b_mode[4] = {0u, 2u, 3u, 1u};
    uint8_t *above_modes;
    size_t above_count;

    if (!macroblocks || !coverage || !macroblock_columns ||
        !macroblock_rows || macroblock_columns > SIZE_MAX / 4u) {
        return 0;
    }
    above_count = macroblock_columns * 4u;
    above_modes = (uint8_t *)calloc(above_count, sizeof(*above_modes));
    if (!above_modes) return 0;

    for (size_t mb_y = 0u; mb_y < macroblock_rows; ++mb_y) {
        uint8_t left_modes[4] = {0u, 0u, 0u, 0u};
        for (size_t mb_x = 0u; mb_x < macroblock_columns; ++mb_x) {
            const QwWebPVP8Macroblock *macroblock =
                &macroblocks[mb_y * macroblock_columns + mb_x];
            if (macroblock->y_mode > 4u) {
                free(above_modes);
                return 0;
            }
            if (macroblock->y_mode == 4u) {
                for (size_t block_y = 0u; block_y < 4u; ++block_y) {
                    for (size_t block_x = 0u; block_x < 4u; ++block_x) {
                        size_t block = block_y * 4u + block_x;
                        uint8_t above_mode = block_y
                            ? macroblock->b_mode[block - 4u]
                            : above_modes[mb_x * 4u + block_x];
                        uint8_t left_mode = block_x
                            ? macroblock->b_mode[block - 1u]
                            : left_modes[block_y];
                        size_t pair_index;
                        if (above_mode >= 10u || left_mode >= 10u) {
                            free(above_modes);
                            return 0;
                        }
                        pair_index = (size_t)above_mode * 10u + left_mode;
                        if (!(coverage->b_mode_context_mask[pair_index / 32u] &
                              (UINT32_C(1) << (pair_index % 32u)))) {
                            ++coverage->b_mode_context_count;
                            coverage->b_mode_context_mask[pair_index / 32u] |=
                                UINT32_C(1) << (pair_index % 32u);
                        }
                    }
                }
                for (size_t block_x = 0u; block_x < 4u; ++block_x) {
                    above_modes[mb_x * 4u + block_x] =
                        macroblock->b_mode[12u + block_x];
                }
                for (size_t block_y = 0u; block_y < 4u; ++block_y) {
                    left_modes[block_y] = macroblock->b_mode[block_y * 4u + 3u];
                }
            } else {
                uint8_t block_mode =
                    coarse_mode_to_b_mode[macroblock->y_mode];
                for (size_t block_x = 0u; block_x < 4u; ++block_x) {
                    above_modes[mb_x * 4u + block_x] = block_mode;
                }
                for (size_t block_y = 0u; block_y < 4u; ++block_y) {
                    left_modes[block_y] = block_mode;
                }
            }
        }
    }
    free(above_modes);
    return 1;
}

int test_vp8_probability_context_coverage(void)
{
    static const char *const fixture_names[] = {
        "rgba_alpha.webp",
        "multi_mb_bpred.webp",
        "odd_vp8_31x17.webp",
        "vp8_filter_level15_q70_31x17.webp",
        "vp8_filter_level27_31x17.webp",
        "vp8_filter_strength100_q127_31x17.webp",
        "vp8_quantizer_q0_31x17.webp",
        "vp8_quantizer_q5_31x17.webp",
        "vp8_quantizer_q127_31x17.webp",
        "vp8_segmentation_q70_31x17.webp",
        "vp8_segmentation_delta_q70_31x17.webp",
        "vp8_simple_filter_q55_31x17.webp",
        "vp8_filter_sharpness7_q70_31x17.webp",
        "vp8_loop_filter_delta_q70_31x17.webp",
        "vp8_multipartition_p1_128x128.webp",
        "vp8_multipartition_p2_128x128.webp",
        "vp8_multipartition_p3_128x128.webp",
        "vp8_prediction_yramp_q70_31x17.webp",
        "vp8_prediction_xramp_q70_31x17.webp",
        "vp8_prediction_diagonal_q70_31x17.webp",
        "vp8_context_blocks_q35.webp",
        "vp8_context_blocks_q55.webp",
        "vp8_context_blocks_q75.webp",
        "vp8_context_checker_q35.webp",
        "vp8_context_checker_q55.webp",
        "vp8_context_checker_q75.webp",
        "vp8_context_noise_q35.webp",
        "vp8_context_noise_q55.webp",
        "vp8_context_noise_q75.webp",
        "vp8_context_ramps_q35.webp",
        "vp8_context_ramps_q55.webp",
        "vp8_context_ramps_q75.webp",
        "vp8_context_stripes_q35.webp",
        "vp8_context_stripes_q55.webp",
        "vp8_context_stripes_q75.webp",
        "vp8_context_random_rgb_seed000_q35_pair_86.webp",
        "vp8_context_random_rgb_seed000_q55_pair_66.webp"
    };
    static const uint64_t expected_context_rgb_checksums[17] = {
        UINT64_C(12616517728337661522), UINT64_C(1858007197893321748),
        UINT64_C(13070676152755274337), UINT64_C(12009927220139722471),
        UINT64_C(5607397932434198737), UINT64_C(9612038741701586629),
        UINT64_C(2971277250452558581), UINT64_C(10601102309909307404),
        UINT64_C(11272938509298435628), UINT64_C(13740190718371798985),
        UINT64_C(12972017961049866761), UINT64_C(12738557293009468166),
        UINT64_C(3183261253189695424), UINT64_C(3786868313083002318),
        UINT64_C(4890746599539190157), UINT64_C(2233326664694499281),
        UINT64_C(868025976122733904)
    };
    TestVP8ProbabilityContextCoverage coverage = {0};
    int has_full_coefficient_context_coverage = 1;
    size_t context_vector_index = 0u;

    for (size_t fixture_index = 0u;
         fixture_index < sizeof(fixture_names) / sizeof(fixture_names[0]);
         ++fixture_index) {
        uint8_t *bytes = NULL;
        size_t size = 0u;
        QwWebPDocument document = {0};
        QwWebPVP8Header header = {0};
        QwWebPVP8Macroblock *macroblocks = NULL;
        size_t macroblock_count = 0u;
        size_t columns;
        size_t rows;
        TestVP8CoefficientContextProbe probe = {0};
        size_t mode_contexts_before;
        int rc;

        if (!read_fixture(fixture_names[fixture_index], &bytes, &size)) {
            fprintf(stderr, "VP8 context fixture read failed: %s\n",
                    fixture_names[fixture_index]);
            goto fixture_fail;
        }
        rc = qwimage_webp_document_parse(bytes, size, &document);
        if (rc != QW_STATUS_OK || document.frame_count != 1u ||
            document.frames[0].codec != QW_WEBP_CODEC_VP8) {
            fprintf(stderr, "VP8 context fixture parse failed: %s (%d)\n",
                    fixture_names[fixture_index], rc);
            goto fixture_fail;
        }
        rc = qwimage_webp_vp8_parse_keyframe_header(
            document.frames[0].image_data, document.frames[0].image_size,
            document.width, document.height, &header);
        if (rc != QW_STATUS_OK) goto fixture_fail;
        rc = qwimage_webp_vp8_decode_macroblock_modes(
            document.frames[0].image_data, document.frames[0].image_size,
            &header, &macroblocks, &macroblock_count);
        if (rc != QW_STATUS_OK) goto fixture_fail;
        columns = ((size_t)document.width + 15u) / 16u;
        rows = ((size_t)document.height + 15u) / 16u;
        mode_contexts_before = coverage.b_mode_context_count;
        if (macroblock_count != columns * rows ||
            !test_vp8_collect_b_mode_contexts(
                macroblocks, columns, rows, &coverage) ||
            columns > SIZE_MAX / 9u) {
            fprintf(stderr, "VP8 mode-context inspection failed: %s\n",
                    fixture_names[fixture_index]);
            goto fixture_fail;
        }
        probe.macroblock_columns = columns;
        probe.token_partition_count = header.token_partition_count;
        probe.above_context = (uint8_t *)calloc(columns, 9u);
        if (!probe.above_context) goto fixture_fail;
        rc = qwimage_webp_vp8_decode_coefficients(
            document.frames[0].image_data, document.frames[0].image_size,
            &header, macroblocks, macroblock_count,
            test_vp8_probe_coefficient_contexts, &probe);
        if (rc != QW_STATUS_OK) {
            fprintf(stderr, "VP8 coefficient-context probe failed: %s (%d)\n",
                    fixture_names[fixture_index], rc);
            goto fixture_fail;
        }
        if (strncmp(fixture_names[fixture_index], "vp8_context_", 12u) == 0) {
            uint8_t *rgba = NULL;
            QwImage reference = {0};
            rc = qwimage_webp_vp8_decode_rgba(
                document.frames[0].image_data,
                document.frames[0].image_size,
                document.width, document.height, &rgba);
            if (rc != QW_STATUS_OK || !rgba ||
                qwimage_decode(bytes, size, &reference) != QWIMAGE_OK ||
                reference.width != document.width ||
                reference.height != document.height ||
                reference.size != (size_t)document.width *
                                  document.height * 3u) {
                fprintf(stderr, "VP8 context pixel oracle setup failed: %s\n",
                        fixture_names[fixture_index]);
                free(rgba);
                qwimage_free(&reference);
                goto fixture_fail;
            }
            if (context_vector_index >=
                    sizeof(expected_context_rgb_checksums) /
                        sizeof(expected_context_rgb_checksums[0]) ||
                checksum(reference.pixels, reference.size) !=
                    expected_context_rgb_checksums[context_vector_index]) {
                fprintf(stderr, "VP8 context RGB golden failed: %s\n",
                        fixture_names[fixture_index]);
                free(rgba);
                qwimage_free(&reference);
                goto fixture_fail;
            }
            fprintf(stderr, "  %s pinned RGB checksum: %llu\n",
                    fixture_names[fixture_index],
                    (unsigned long long)expected_context_rgb_checksums[
                        context_vector_index]);
            for (size_t pixel = 0u;
                 pixel < (size_t)document.width * document.height; ++pixel) {
                for (size_t channel = 0u; channel < 3u; ++channel) {
                    if (rgba[pixel * 4u + channel] !=
                        reference.pixels[pixel * 3u + channel]) {
                        fprintf(stderr,
                                "VP8 context vector pixel mismatch: %s pixel=%zu channel=%zu\n",
                                fixture_names[fixture_index], pixel, channel);
                        free(rgba);
                        qwimage_free(&reference);
                        goto fixture_fail;
                    }
                }
            }
            ++coverage.exact_pixel_vectors;
            ++context_vector_index;
            free(rgba);
            qwimage_free(&reference);
        }
        for (size_t type = 0u; type < 4u; ++type) {
            for (size_t context = 0u; context < 3u; ++context) {
                coverage.token_context_counts[type][context] +=
                    probe.token_context_counts[type][context];
            }
        }
        if (strncmp(fixture_names[fixture_index], "vp8_context_", 12u) == 0) {
            fprintf(stderr, "  %s coefficient contexts:",
                    fixture_names[fixture_index]);
            for (size_t type = 0u; type < 4u; ++type) {
                unsigned mask = 0u;
                for (size_t context = 0u; context < 3u; ++context) {
                    if (probe.token_context_counts[type][context])
                        mask |= 1u << context;
                }
                fprintf(stderr, " type%zu=%x", type, mask);
            }
            fprintf(stderr, "; new B_PRED pairs=%zu\n",
                    coverage.b_mode_context_count - mode_contexts_before);
        }
        free(probe.above_context);
        free(macroblocks);
        qwimage_webp_document_clear(&document);
        free(bytes);
        continue;

fixture_fail:
        free(probe.above_context);
        free(macroblocks);
        qwimage_webp_document_clear(&document);
        free(bytes);
        return 0;
    }

    fprintf(stderr, "VP8 coefficient probability contexts:");
    for (size_t type = 0u; type < 4u; ++type) {
        unsigned mask = 0u;
        for (size_t context = 0u; context < 3u; ++context) {
            if (coverage.token_context_counts[type][context])
                mask |= 1u << context;
        }
        fprintf(stderr, " type%zu=%x", type, mask);
        if (mask != 7u) {
            fprintf(stderr, " (counts %zu,%zu,%zu)",
                    coverage.token_context_counts[type][0],
                    coverage.token_context_counts[type][1],
                    coverage.token_context_counts[type][2]);
            has_full_coefficient_context_coverage = 0;
        }
    }
    fprintf(stderr, "\nVP8 B_PRED above/left mode-probability contexts: %zu of 100 pairs\n",
            coverage.b_mode_context_count);
    if (coverage.b_mode_context_count < 100u) {
        fprintf(stderr, "  missing B_PRED pairs:");
        for (size_t above_mode = 0u; above_mode < 10u; ++above_mode) {
            for (size_t left_mode = 0u; left_mode < 10u; ++left_mode) {
                size_t pair_index = above_mode * 10u + left_mode;
                if (!(coverage.b_mode_context_mask[pair_index / 32u] &
                      (UINT32_C(1) << (pair_index % 32u)))) {
                    fprintf(stderr, " (%zu,%zu)", above_mode, left_mode);
                }
            }
        }
        fputc('\n', stderr);
    }
    fprintf(stderr, "VP8 context vectors matching pinned RGB goldens: %zu\n",
            coverage.exact_pixel_vectors);
    if (!has_full_coefficient_context_coverage ||
        coverage.b_mode_context_count < 98u ||
        coverage.exact_pixel_vectors != 17u || context_vector_index != 17u) {
        fprintf(stderr, "VP8 B_PRED probability-context coverage regressed\n");
        return 0;
    }
    return 1;
}