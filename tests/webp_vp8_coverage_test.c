/* WebP VP8 coverage tests: multi-macroblock fixtures, odd dimensions,
 * loop filtering, vector coverage and partition fixtures. */

#include "image_internal.h"
#include "../src/formats/image/webp_vp8_probs.h"

#include <quirewise/image/internal/image.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "webp_test_support.h"

typedef struct {
    size_t nonzero_coefficients[6][4];
    size_t nonzero_per_block[6][25];
    int16_t first_macroblock_coefficients[25][16];
    uint64_t coefficient_checksum;
} TestWebPVP8CoeffCounts;

static int test_vp8_count_coefficients(
    void *context,
    size_t macroblock_x,
    size_t macroblock_y,
    const QwWebPVP8Macroblock *macroblock,
    const int16_t coefficients[25][16])
{
    TestWebPVP8CoeffCounts *counts = (TestWebPVP8CoeffCounts *)context;
    size_t macroblock_index = macroblock_y * 3u + macroblock_x;
    if (!counts || !macroblock || !coefficients ||
        macroblock_x >= 3u || macroblock_y >= 2u || macroblock_index >= 6u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (macroblock_index == 0u) {
        memcpy(counts->first_macroblock_coefficients, coefficients,
               sizeof(counts->first_macroblock_coefficients));
    }
    for (size_t block = 0u; block < 25u; ++block) {
        size_t plane = block < 16u ? 0u :
                       (block < 20u ? 1u :
                        (block < 24u ? 2u : 3u));
        for (size_t coefficient = 0u; coefficient < 16u; ++coefficient) {
            uint16_t encoded = (uint16_t)coefficients[block][coefficient];
            counts->coefficient_checksum ^= (uint8_t)encoded;
            counts->coefficient_checksum *= UINT64_C(1099511628211);
            counts->coefficient_checksum ^= (uint8_t)(encoded >> 8u);
            counts->coefficient_checksum *= UINT64_C(1099511628211);
            if (coefficients[block][coefficient] != 0) {
                ++counts->nonzero_coefficients[macroblock_index][plane];
                ++counts->nonzero_per_block[macroblock_index][block];
            }
        }
    }
    return QW_STATUS_OK;
}

int test_vp8_multimb_bpred_fixture(void)
{
    static const uint8_t expected_uv_modes[6] = {2u, 1u, 1u, 2u, 0u, 0u};
    static const uint8_t expected_b_modes[6][16] = {
        {0u, 9u, 3u, 0u, 0u, 0u, 0u, 9u, 1u, 7u, 2u, 4u, 0u, 0u, 0u, 7u},
        {0u, 4u, 4u, 4u, 1u, 9u, 0u, 4u, 4u, 4u, 0u, 0u, 6u, 3u, 0u, 9u},
        {4u, 0u, 0u, 0u, 7u, 1u, 0u, 0u, 9u, 7u, 0u, 0u, 5u, 0u, 0u, 2u},
        {6u, 6u, 7u, 0u, 5u, 0u, 0u, 0u, 2u, 0u, 9u, 0u, 2u, 0u, 2u, 0u},
        {8u, 2u, 0u, 9u, 0u, 0u, 0u, 9u, 0u, 9u, 0u, 0u, 0u, 4u, 0u, 7u},
        {3u, 0u, 0u, 0u, 3u, 5u, 0u, 0u, 0u, 3u, 0u, 0u, 0u, 0u, 0u, 8u}
    };
    uint8_t *bytes = NULL;
    uint8_t *reconstructed = NULL;
    size_t size = 0u;
    size_t macroblock_count = 0u;
    uint64_t total_error = 0u;
    uint64_t channel_error[3] = {0u, 0u, 0u};
    uint64_t internal_channel_sum[3] = {0u, 0u, 0u};
    uint64_t reference_channel_sum[3] = {0u, 0u, 0u};
    int64_t signed_channel_error[3] = {0, 0, 0};
    uint64_t macroblock_error[6] = {0u, 0u, 0u, 0u, 0u, 0u};
    uint64_t target_block_error = 0u;
    size_t maximum_error = 0u;
    size_t maximum_error_pixel = 0u;
    size_t maximum_error_macroblock = 0u;
    size_t target_block_maximum_error = 0u;
    size_t non_gray_reference_pixels = 0u;
    TestWebPVP8CoeffCounts coefficient_counts = {0};
    QwWebPDocument document = {0};
    QwWebPVP8Header header = {0};
    QwWebPVP8Macroblock *macroblocks = NULL;
    QwImage reference = {0};
    int rc;

    if (!read_fixture("multi_mb_bpred.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8) {
        fprintf(stderr, "multi-macroblock VP8 fixture parse failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        document.frames[0].image_data, document.frames[0].image_size,
        document.width, document.height, &header);
    if (rc == QW_STATUS_OK) {
        rc = qwimage_webp_vp8_decode_macroblock_modes(
            document.frames[0].image_data, document.frames[0].image_size,
            &header, &macroblocks, &macroblock_count);
    }
    if (rc != QW_STATUS_OK || document.width != 48u ||
        document.height != 32u || macroblock_count != 6u || !macroblocks) {
        fprintf(stderr, "multi-macroblock VP8 mode parse failed (%d, %zu)\n",
                rc, macroblock_count);
        goto fail;
    }
    for (size_t mb = 0u; mb < macroblock_count; ++mb) {
        if (macroblocks[mb].y_mode != 4u ||
            macroblocks[mb].uv_mode != expected_uv_modes[mb]) {
            fprintf(stderr,
                    "multi-macroblock VP8 mode mismatch at MB %zu (y=%u uv=%u expected y=4 uv=%u)\n",
                    mb, macroblocks[mb].y_mode, macroblocks[mb].uv_mode,
                    expected_uv_modes[mb]);
            goto fail;
        }
    }
    {
        unsigned b_mode_mask = 0u;
        for (size_t mb = 0u; mb < macroblock_count; ++mb) {
            if (memcmp(macroblocks[mb].b_mode, expected_b_modes[mb],
                       sizeof(expected_b_modes[mb])) != 0) {
                fprintf(stderr,
                        "multi-macroblock VP8 B_PRED subblock-mode golden failed at MB %zu\n",
                        mb);
                goto fail;
            }
            for (size_t block = 0u; block < 16u; ++block)
                b_mode_mask |= 1u << macroblocks[mb].b_mode[block];
        }
        if (b_mode_mask != ((1u << 10u) - 1u)) {
            fprintf(stderr,
                    "multi-macroblock VP8 B_PRED subblock modes do not cover IDs 0..9 (%03x)\n",
                    b_mode_mask);
            goto fail;
        }
    }
    fprintf(stderr,
            "multi-macroblock VP8 B_PRED subblock-mode golden: 96 entries cover IDs 0..9\n");
    fprintf(stderr,
            "multi-macroblock VP8 header: base_q=%u token_partitions=%u segmentation=%u feature_mode=%u qdelta={%d,%d,%d,%d,%d} uv_prob={%u,%u,%u}\n",
            header.base_quantizer, header.token_partition_count,
            header.segmentation_enabled, header.segmentation_feature_mode,
            header.quantizer_delta[0], header.quantizer_delta[1],
            header.quantizer_delta[2], header.quantizer_delta[3],
            header.quantizer_delta[4],
            header.coefficient_probabilities[2][0][0][0],
            header.coefficient_probabilities[2][0][1][0],
            header.coefficient_probabilities[2][0][2][0]);
    {
        size_t changed_probabilities = 0u;
        for (size_t type = 0u; type < 4u; ++type) {
            for (size_t band = 0u; band < 8u; ++band) {
                for (size_t context = 0u; context < 3u; ++context) {
                    for (size_t token = 0u; token < 11u; ++token) {
                        if (header.coefficient_probabilities[type][band][context][token] !=
                            qwimage_webp_vp8_coeff_default_probability[type][band][context][token]) {
                            ++changed_probabilities;
                            fprintf(stderr,
                                    "  coeff_prob[%zu][%zu][%zu][%zu]=%u (default %u)\n",
                                    type, band, context, token,
                                    header.coefficient_probabilities[type][band][context][token],
                                    qwimage_webp_vp8_coeff_default_probability[type][band][context][token]);
                        }
                    }
                }
            }
        }
        fprintf(stderr, "multi-macroblock VP8 coefficient probability updates: %zu\n",
                changed_probabilities);
    }
    coefficient_counts.coefficient_checksum = UINT64_C(1469598103934665603);
    for (size_t mb = 0u; mb < macroblock_count; ++mb) {
        fprintf(stderr, "  MB %zu mode={y:%u uv:%u skip:%u seg:%u}\n", mb,
                macroblocks[mb].y_mode, macroblocks[mb].uv_mode,
                macroblocks[mb].skip_coeff, macroblocks[mb].segment_id);
    }
    rc = qwimage_webp_vp8_decode_coefficients(
        document.frames[0].image_data, document.frames[0].image_size,
        &header, macroblocks, macroblock_count,
        test_vp8_count_coefficients, &coefficient_counts);
    if (rc != QW_STATUS_OK) goto fail;
    /* FNV-1a over decoded coefficients in MB/block order as little-endian int16. */
    if (coefficient_counts.coefficient_checksum !=
        UINT64_C(12265257313731425460)) {
        fprintf(stderr, "multi-macroblock VP8 decoded coefficient golden failed\n");
        goto fail;
    }
    fprintf(stderr, "  decoded coefficient checksum: %llu\n",
            (unsigned long long)coefficient_counts.coefficient_checksum);
    for (size_t mb = 0u; mb < macroblock_count; ++mb) {
        fprintf(stderr, "  MB %zu nonzero tokens={Y:%zu U:%zu V:%zu Y2:%zu}\n",
                mb, coefficient_counts.nonzero_coefficients[mb][0],
                coefficient_counts.nonzero_coefficients[mb][1],
                coefficient_counts.nonzero_coefficients[mb][2],
                coefficient_counts.nonzero_coefficients[mb][3]);
    }
    fprintf(stderr, "  MB 0 coefficient counts by block:");
    for (size_t block = 0u; block < 25u; ++block) {
        fprintf(stderr, " %zu:%zu", block,
                coefficient_counts.nonzero_per_block[0][block]);
    }
    fputc('\n', stderr);
    fprintf(stderr, "  MB 0 Y2 coefficients:");
    for (size_t coefficient = 0u; coefficient < 16u; ++coefficient) {
        int16_t value = coefficient_counts.first_macroblock_coefficients
            [24u][coefficient];
        if (value != 0)
            fprintf(stderr, " %zu:%d", coefficient, (int)value);
    }
    fputc('\n', stderr);
    rc = qwimage_webp_vp8_decode_rgba(document.frames[0].image_data,
                                 document.frames[0].image_size,
                                 document.width, document.height,
                                 &reconstructed);
    if (rc != QW_STATUS_OK || !reconstructed) goto fail;
    /* Matches libwebp 1.6.0 dwebp's default fancy chroma upsampling. */
    if (checksum(reconstructed, 48u * 32u * 4u) !=
        UINT64_C(17026864780688414871)) {
        fprintf(stderr, "multi-macroblock VP8 RGBA golden failed\n");
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &reference);
    if (rc != QWIMAGE_OK || reference.width != 48u ||
        reference.height != 32u || reference.size !=
            (size_t)document.width * document.height * 3u ||
        !reference.pixels ||
        checksum(reference.pixels, reference.size) !=
            UINT64_C(16066714284342509845)) {
        fprintf(stderr, "multi-macroblock WebP reference golden failed (%d)\n",
                rc);
        goto fail;
    }
    for (size_t y = 0u; y < document.height; ++y) {
        for (size_t x = 0u; x < document.width; ++x) {
            size_t pixel = y * (size_t)document.width + x;
            size_t macroblock = (y / 16u) * 3u + x / 16u;
            if (reference.pixels[pixel * 3u] != reference.pixels[pixel * 3u + 1u] ||
                reference.pixels[pixel * 3u + 1u] != reference.pixels[pixel * 3u + 2u]) {
                ++non_gray_reference_pixels;
            }
            for (size_t channel = 0u; channel < 3u; ++channel) {
                size_t reference_offset = pixel * 3u + channel;
                size_t internal_offset = pixel * 4u + channel;
                int difference = (int)reconstructed[internal_offset] -
                                 (int)reference.pixels[reference_offset];
                size_t error = (size_t)(difference < 0 ? -difference : difference);
                total_error += error;
                channel_error[channel] += error;
                internal_channel_sum[channel] += reconstructed[internal_offset];
                reference_channel_sum[channel] += reference.pixels[reference_offset];
                signed_channel_error[channel] += difference;
                macroblock_error[macroblock] += error;
                if (error > maximum_error) {
                    maximum_error = error;
                    maximum_error_pixel = pixel;
                    maximum_error_macroblock = macroblock;
                }
                if (x >= 20u && x < 24u && y >= 28u && y < 32u) {
                    target_block_error += error;
                    if (error > target_block_maximum_error)
                        target_block_maximum_error = error;
                }
            }
        }
    }
    fprintf(stderr,
            "multi-macroblock VP8 reconstruction diagnostic: max=%zu at pixel %zu (MB %zu), mean=%.3f, abs RGB means={%.3f,%.3f,%.3f}, internal RGB means={%.3f,%.3f,%.3f}, reference RGB means={%.3f,%.3f,%.3f}, signed means={%.3f,%.3f,%.3f}, non-gray reference pixels=%zu; B_LD block max=%zu mean=%.3f\n",
            maximum_error, maximum_error_pixel, maximum_error_macroblock,
            (double)total_error / (48.0 * 32.0 * 3.0),
            (double)channel_error[0] / (48.0 * 32.0),
            (double)channel_error[1] / (48.0 * 32.0),
            (double)channel_error[2] / (48.0 * 32.0),
            (double)internal_channel_sum[0] / (48.0 * 32.0),
            (double)internal_channel_sum[1] / (48.0 * 32.0),
            (double)internal_channel_sum[2] / (48.0 * 32.0),
            (double)reference_channel_sum[0] / (48.0 * 32.0),
            (double)reference_channel_sum[1] / (48.0 * 32.0),
            (double)reference_channel_sum[2] / (48.0 * 32.0),
            (double)signed_channel_error[0] / (48.0 * 32.0),
            (double)signed_channel_error[1] / (48.0 * 32.0),
            (double)signed_channel_error[2] / (48.0 * 32.0),
            non_gray_reference_pixels,
            target_block_maximum_error,
            (double)target_block_error / (4.0 * 4.0 * 3.0));
    for (size_t macroblock = 0u; macroblock < 6u; ++macroblock) {
        fprintf(stderr, "  MB %zu mean RGB abs error=%.3f\n", macroblock,
                (double)macroblock_error[macroblock] / (16.0 * 16.0 * 3.0));
    }
    for (size_t i = 0u; i <
         (size_t)document.width * document.height; ++i) {
        if (reconstructed[i * 4u + 3u] != 255u) {
            fprintf(stderr, "multi-macroblock VP8 alpha mismatch at %zu\n", i);
            goto fail;
        }
    }
    qwimage_free(&reference);
    free(reconstructed);
    free(macroblocks);
    qwimage_webp_document_clear(&document);
    free(bytes);
    return 1;

fail:
    qwimage_free(&reference);
    free(reconstructed);
    free(macroblocks);
    qwimage_webp_document_clear(&document);
    free(bytes);
    return 0;
}
int test_vp8_odd_dimensions(void)
{
    uint8_t *bytes = NULL;
    uint8_t *reconstructed = NULL;
    size_t size = 0u;
    size_t pixels;
    size_t maximum_error = 0u;
    uint64_t total_error = 0u;
    QwWebPDocument document = {0};
    QwWebPVP8Header header = {0};
    QwImage reference = {0};
    int rc;

    if (!read_fixture("odd_vp8_31x17.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8 ||
        document.width != 31u || document.height != 17u ||
        document.frames[0].has_alpha || (document.width & 1u) == 0u ||
        (document.height & 1u) == 0u) {
        fprintf(stderr, "odd-dimension VP8 metadata check failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        document.frames[0].image_data, document.frames[0].image_size,
        document.width, document.height, &header);
    if (rc != QW_STATUS_OK || header.loop_filter_level != 0u) {
        fprintf(stderr, "odd-dimension VP8 header check failed (%d, filter=%u)\n",
                rc, header.loop_filter_level);
        goto fail;
    }
    rc = qwimage_webp_vp8_decode_rgba(document.frames[0].image_data,
                                 document.frames[0].image_size,
                                 document.width, document.height,
                                 &reconstructed);
    if (rc != QW_STATUS_OK || !reconstructed) {
        fprintf(stderr, "odd-dimension internal VP8 reconstruction failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &reference);
    pixels = (size_t)document.width * document.height;
    if (rc != QWIMAGE_OK || reference.width != 31u ||
        reference.height != 17u || reference.format != QWIMAGE_PIXEL_RGB24 ||
        reference.size != pixels * 3u || !reference.pixels) {
        fprintf(stderr, "odd-dimension VP8 reference decode failed (%d)\n", rc);
        goto fail;
    }
    for (size_t i = 0u; i < pixels; ++i) {
        if (reconstructed[i * 4u + 3u] != 255u) {
            fprintf(stderr, "odd-dimension VP8 alpha mismatch at pixel %zu\n", i);
            goto fail;
        }
        for (size_t channel = 0u; channel < 3u; ++channel) {
            int difference = (int)reconstructed[i * 4u + channel] -
                             (int)reference.pixels[i * 3u + channel];
            size_t error = (size_t)(difference < 0 ? -difference : difference);
            if (error > maximum_error) maximum_error = error;
            total_error += error;
        }
    }
    printf("odd-dimension VP8: %ux%u, max RGB error=%zu, mean RGB error=%.3f, RGBA checksum=%llu, public RGB checksum=%llu\n",
           document.width, document.height, maximum_error,
           (double)total_error / (double)(pixels * 3u),
           (unsigned long long)checksum(reconstructed, pixels * 4u),
           (unsigned long long)checksum(reference.pixels, reference.size));
    if (maximum_error != 0u ||
        checksum(reconstructed, pixels * 4u) !=
            UINT64_C(18407873696181568052) ||
        checksum(reference.pixels, reference.size) !=
            UINT64_C(11495621268615560771)) {
        fprintf(stderr, "odd-dimension VP8 output golden failed\n");
        goto fail;
    }
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(bytes);
    return 1;

fail:
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(bytes);
    return 0;
}

int test_vp8_nonzero_loop_filter(void)
{
    uint8_t *bytes = NULL;
    uint8_t *reconstructed = NULL;
    size_t size = 0u;
    size_t macroblock_count = 0u;
    size_t maximum_error = 0u;
    uint64_t total_error = 0u;
    QwWebPDocument document = {0};
    QwWebPVP8Header header = {0};
    QwWebPVP8Macroblock *macroblocks = NULL;
    QwImage reference = {0};
    int rc;

    if (!read_fixture("vp8_filter_level27_31x17.webp", &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8 ||
        document.width != 31u || document.height != 17u ||
        document.frames[0].has_alpha) {
        fprintf(stderr, "nonzero-filter VP8 metadata check failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        document.frames[0].image_data, document.frames[0].image_size,
        document.width, document.height, &header);
    if (rc != QW_STATUS_OK || header.loop_filter_type != 0u ||
        header.loop_filter_level != 27u) {
        fprintf(stderr,
                "nonzero-filter VP8 header check failed (%d, type=%u, level=%u)\n",
                rc, header.loop_filter_type, header.loop_filter_level);
        goto fail;
    }
    rc = qwimage_webp_vp8_decode_macroblock_modes(
        document.frames[0].image_data, document.frames[0].image_size,
        &header, &macroblocks, &macroblock_count);
    if (rc != QW_STATUS_OK || macroblock_count != 4u || !macroblocks) {
        fprintf(stderr, "nonzero-filter VP8 mode decode failed (%d, %zu)\n",
                rc, macroblock_count);
        goto fail;
    }
    for (size_t i = 0u; i < macroblock_count; ++i) {
        if (macroblocks[i].y_mode != 4u) {
            fprintf(stderr, "nonzero-filter VP8 expected B_PRED at MB %zu\n", i);
            goto fail;
        }
    }
    rc = qwimage_webp_vp8_decode_rgba(document.frames[0].image_data,
                                 document.frames[0].image_size,
                                 document.width, document.height,
                                 &reconstructed);
    if (rc != QW_STATUS_OK || !reconstructed) {
        fprintf(stderr, "nonzero-filter internal VP8 reconstruction failed (%d)\n",
                rc);
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &reference);
    if (rc != QWIMAGE_OK || reference.width != 31u ||
        reference.height != 17u || reference.format != QWIMAGE_PIXEL_RGB24 ||
        reference.size != 31u * 17u * 3u || !reference.pixels) {
        fprintf(stderr, "nonzero-filter VP8 reference decode failed (%d)\n", rc);
        goto fail;
    }
    for (size_t i = 0u; i < 31u * 17u; ++i) {
        if (reconstructed[i * 4u + 3u] != 255u) {
            fprintf(stderr, "nonzero-filter VP8 alpha mismatch at pixel %zu\n", i);
            goto fail;
        }
        for (size_t channel = 0u; channel < 3u; ++channel) {
            int difference = (int)reconstructed[i * 4u + channel] -
                             (int)reference.pixels[i * 3u + channel];
            size_t error = (size_t)(difference < 0 ? -difference : difference);
            if (error > maximum_error) maximum_error = error;
            total_error += error;
        }
    }
    printf("nonzero-filter VP8: %ux%u, type=%u level=%u, max RGB error=%zu, mean RGB error=%.3f, RGBA checksum=%llu, public RGB checksum=%llu\n",
           document.width, document.height, header.loop_filter_type,
           header.loop_filter_level, maximum_error,
           (double)total_error / (31.0 * 17.0 * 3.0),
           (unsigned long long)checksum(reconstructed, 31u * 17u * 4u),
           (unsigned long long)checksum(reference.pixels, reference.size));
    if (maximum_error != 0u ||
        checksum(reconstructed, 31u * 17u * 4u) !=
            UINT64_C(9053251504440866157) ||
        checksum(reference.pixels, reference.size) !=
            UINT64_C(12435336577776293184)) {
        fprintf(stderr, "nonzero-filter VP8 output golden failed\n");
        goto fail;
    }
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 1;

fail:
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 0;
}

typedef struct TestVP8CoverageGolden {
    const char *fixture_name;
    uint8_t segmentation_enabled;
    uint8_t segmentation_map_updated;
    uint8_t segmentation_data_updated;
    uint8_t segmentation_feature_mode;
    uint8_t base_quantizer;
    int8_t quantizer_delta[5];
    int8_t segment_quantizer_delta[4];
    int8_t segment_filter_delta[4];
    uint8_t macroblock_segments[4];
    uint8_t macroblock_y_modes[4];
    uint8_t loop_filter_type;
    uint8_t loop_filter_level;
    uint8_t loop_filter_sharpness;
    uint8_t loop_filter_delta_enabled;
    int8_t reference_filter_delta[4];
    int8_t mode_filter_delta[4];
    uint8_t token_partition_count;
    uint64_t rgba_checksum;
    uint64_t public_rgb_checksum;
} TestVP8CoverageGolden;

static int test_vp8_coverage_vector(const TestVP8CoverageGolden *golden)
{
    uint8_t *bytes = NULL;
    uint8_t *reconstructed = NULL;
    size_t size = 0u;
    size_t macroblock_count = 0u;
    size_t maximum_error = 0u;
    uint64_t total_error = 0u;
    QwWebPDocument document = {0};
    QwWebPVP8Header header = {0};
    QwWebPVP8Macroblock *macroblocks = NULL;
    QwImage reference = {0};
    const size_t pixels = 31u * 17u;
    int rc;

    if (!golden || !golden->fixture_name ||
        !read_fixture(golden->fixture_name, &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8 ||
        document.width != 31u || document.height != 17u ||
        document.frames[0].has_alpha) {
        fprintf(stderr, "VP8 coverage metadata check failed for %s (%d)\n",
                golden->fixture_name, rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        document.frames[0].image_data, document.frames[0].image_size,
        document.width, document.height, &header);
    if (rc != QW_STATUS_OK) {
        fprintf(stderr, "VP8 coverage header check failed for %s (%d)\n",
                golden->fixture_name, rc);
        goto fail;
    }
    if (header.segmentation_enabled != golden->segmentation_enabled ||
        header.segmentation_map_updated != golden->segmentation_map_updated ||
        header.segmentation_data_updated != golden->segmentation_data_updated ||
        header.segmentation_feature_mode != golden->segmentation_feature_mode ||
        header.base_quantizer != golden->base_quantizer ||
        memcmp(header.quantizer_delta, golden->quantizer_delta,
               sizeof(golden->quantizer_delta)) != 0 ||
        memcmp(header.segment_quantizer_delta, golden->segment_quantizer_delta,
               sizeof(golden->segment_quantizer_delta)) != 0 ||
        memcmp(header.segment_filter_delta, golden->segment_filter_delta,
               sizeof(golden->segment_filter_delta)) != 0 ||
        header.loop_filter_type != golden->loop_filter_type ||
        header.loop_filter_level != golden->loop_filter_level ||
        header.loop_filter_sharpness != golden->loop_filter_sharpness ||
        header.loop_filter_delta_enabled != golden->loop_filter_delta_enabled ||
        memcmp(header.reference_filter_delta, golden->reference_filter_delta,
               sizeof(golden->reference_filter_delta)) != 0 ||
        memcmp(header.mode_filter_delta, golden->mode_filter_delta,
               sizeof(golden->mode_filter_delta)) != 0 ||
        header.token_partition_count != golden->token_partition_count) {
        fprintf(stderr,
                "VP8 coverage header golden failed for %s: segmentation=%u map=%u data=%u mode=%u base_q=%u qdelta={%d,%d,%d,%d,%d} segment_q={%d,%d,%d,%d} segment_filter={%d,%d,%d,%d} filter={%u,%u,%u,%u} ref_delta={%d,%d,%d,%d} mode_delta={%d,%d,%d,%d} partitions=%u\n",
                golden->fixture_name, header.segmentation_enabled,
                header.segmentation_map_updated,
                header.segmentation_data_updated,
                header.segmentation_feature_mode, header.base_quantizer,
                header.quantizer_delta[0], header.quantizer_delta[1],
                header.quantizer_delta[2], header.quantizer_delta[3],
                header.quantizer_delta[4], header.segment_quantizer_delta[0],
                header.segment_quantizer_delta[1],
                header.segment_quantizer_delta[2],
                header.segment_quantizer_delta[3], header.segment_filter_delta[0],
                header.segment_filter_delta[1], header.segment_filter_delta[2],
                header.segment_filter_delta[3], header.loop_filter_type,
                header.loop_filter_level, header.loop_filter_sharpness,
                header.loop_filter_delta_enabled,
                header.reference_filter_delta[0],
                header.reference_filter_delta[1],
                header.reference_filter_delta[2],
                header.reference_filter_delta[3],
                header.mode_filter_delta[0], header.mode_filter_delta[1],
                header.mode_filter_delta[2], header.mode_filter_delta[3],
                header.token_partition_count);
        goto fail;
    }
    rc = qwimage_webp_vp8_decode_macroblock_modes(
        document.frames[0].image_data, document.frames[0].image_size,
        &header, &macroblocks, &macroblock_count);
    if (rc != QW_STATUS_OK || macroblock_count != 4u || !macroblocks) {
        fprintf(stderr, "VP8 coverage mode decode failed for %s (%d, %zu)\n",
                golden->fixture_name, rc, macroblock_count);
        goto fail;
    }
    for (size_t i = 0u; i < macroblock_count; ++i) {
        if (macroblocks[i].y_mode != golden->macroblock_y_modes[i]) {
            fprintf(stderr,
                    "VP8 coverage y-mode golden failed for %s: expected={%u,%u,%u,%u} actual={%u,%u,%u,%u}\n",
                    golden->fixture_name,
                    (unsigned)golden->macroblock_y_modes[0],
                    (unsigned)golden->macroblock_y_modes[1],
                    (unsigned)golden->macroblock_y_modes[2],
                    (unsigned)golden->macroblock_y_modes[3],
                    (unsigned)macroblocks[0].y_mode,
                    (unsigned)macroblocks[1].y_mode,
                    (unsigned)macroblocks[2].y_mode,
                    (unsigned)macroblocks[3].y_mode);
            goto fail;
        }
        if (macroblocks[i].segment_id != golden->macroblock_segments[i]) {
            fprintf(stderr, "VP8 coverage segment golden failed for %s MB %zu\n",
                    golden->fixture_name, i);
            goto fail;
        }
    }
    rc = qwimage_webp_vp8_decode_rgba(document.frames[0].image_data,
                                 document.frames[0].image_size,
                                 document.width, document.height,
                                 &reconstructed);
    if (rc != QW_STATUS_OK || !reconstructed) {
        fprintf(stderr, "VP8 coverage internal decode failed for %s (%d)\n",
                golden->fixture_name, rc);
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &reference);
    if (rc != QWIMAGE_OK || reference.width != document.width ||
        reference.height != document.height ||
        reference.format != QWIMAGE_PIXEL_RGB24 ||
        reference.size != pixels * 3u || !reference.pixels) {
        fprintf(stderr, "VP8 coverage reference decode failed for %s (%d)\n",
                golden->fixture_name, rc);
        goto fail;
    }
    for (size_t i = 0u; i < pixels; ++i) {
        if (reconstructed[i * 4u + 3u] != 255u) {
            fprintf(stderr, "VP8 coverage alpha mismatch in %s at %zu\n",
                    golden->fixture_name, i);
            goto fail;
        }
        for (size_t channel = 0u; channel < 3u; ++channel) {
            int difference = (int)reconstructed[i * 4u + channel] -
                             (int)reference.pixels[i * 3u + channel];
            size_t error = (size_t)(difference < 0 ? -difference : difference);
            if (error > maximum_error) maximum_error = error;
            total_error += error;
        }
    }
    printf("VP8 coverage %s: segmentation=%u map=%u data=%u mode=%u "
           "base_q=%u qdelta={%d,%d,%d,%d,%d} segment_q={%d,%d,%d,%d} "
           "segment_filter={%d,%d,%d,%d} mb_segments={%u,%u,%u,%u} "
           "y_modes={%u,%u,%u,%u} "
           "filter_type=%u level=%u sharpness=%u lf_delta=%u "
           "ref_delta={%d,%d,%d,%d} mode_delta={%d,%d,%d,%d} "
           "partitions=%u max RGB error=%zu "
           "mean RGB error=%.3f RGBA checksum=%llu public RGB checksum=%llu\n",
           golden->fixture_name, header.segmentation_enabled,
           header.segmentation_map_updated, header.segmentation_data_updated,
           header.segmentation_feature_mode, header.base_quantizer,
           header.quantizer_delta[0], header.quantizer_delta[1],
           header.quantizer_delta[2], header.quantizer_delta[3],
           header.quantizer_delta[4], header.segment_quantizer_delta[0],
           header.segment_quantizer_delta[1], header.segment_quantizer_delta[2],
           header.segment_quantizer_delta[3], header.segment_filter_delta[0],
           header.segment_filter_delta[1], header.segment_filter_delta[2],
           header.segment_filter_delta[3], macroblocks[0].segment_id,
           macroblocks[1].segment_id, macroblocks[2].segment_id,
           macroblocks[3].segment_id, (unsigned)macroblocks[0].y_mode,
           (unsigned)macroblocks[1].y_mode, (unsigned)macroblocks[2].y_mode,
           (unsigned)macroblocks[3].y_mode, header.loop_filter_type,
           header.loop_filter_level, header.loop_filter_sharpness,
           header.loop_filter_delta_enabled,
           header.reference_filter_delta[0], header.reference_filter_delta[1],
           header.reference_filter_delta[2], header.reference_filter_delta[3],
           header.mode_filter_delta[0], header.mode_filter_delta[1],
           header.mode_filter_delta[2], header.mode_filter_delta[3],
           header.token_partition_count,
           maximum_error, (double)total_error / (double)(pixels * 3u),
           (unsigned long long)checksum(reconstructed, pixels * 4u),
           (unsigned long long)checksum(reference.pixels, reference.size));
    if (maximum_error != 0u ||
        checksum(reconstructed, pixels * 4u) != golden->rgba_checksum ||
        checksum(reference.pixels, reference.size) !=
            golden->public_rgb_checksum) {
        fprintf(stderr, "VP8 coverage output golden failed for %s\n",
                golden->fixture_name);
        goto fail;
    }
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 1;

fail:
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 0;
}

int test_vp8_coverage_vectors(void)
{
    static const TestVP8CoverageGolden vectors[] = {
        {
            "vp8_quantizer_q5_31x17.webp", 0u, 0u, 0u, 0u, 86u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {4u, 4u, 4u, 4u}, 0u, 0u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(2737824953850109429),
            UINT64_C(5990651332064846346)
        },
        {
            "vp8_segmentation_q70_31x17.webp", 1u, 1u, 1u, 1u, 48u,
            {0, 0, 0, -4, 6}, {48, 34, 23, 3}, {20, 10, 5, 0},
            {0u, 0u, 3u, 3u}, {4u, 4u, 4u, 4u}, 0u, 20u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(9565816437008354788),
            UINT64_C(14406943485765067399)
        },
        {
            "vp8_segmentation_delta_q70_31x17.webp", 1u, 1u, 1u, 0u, 48u,
            {0, 0, 0, -4, 6}, {0, -14, -25, -45}, {0, -10, -15, -20},
            {0u, 0u, 3u, 3u}, {4u, 4u, 4u, 4u}, 0u, 20u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(9565816437008354788),
            UINT64_C(14406943485765067399)
        },
        {
            "vp8_simple_filter_q55_31x17.webp", 1u, 1u, 1u, 1u, 55u,
            {0, 0, 0, -3, 6}, {55, 41, 30, 11}, {21, 11, 7, 2},
            {0u, 0u, 3u, 3u}, {4u, 4u, 4u, 4u}, 1u, 21u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(3419381511653061459),
            UINT64_C(247891350788762726)
        },
        {
            "vp8_filter_sharpness7_q70_31x17.webp", 1u, 1u, 1u, 1u, 48u,
            {0, 0, 0, -4, 6}, {48, 34, 23, 3}, {20, 10, 5, 0},
            {0u, 0u, 3u, 3u}, {4u, 4u, 4u, 4u}, 0u, 20u, 7u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(2793395324913313161),
            UINT64_C(14911510901652674150)
        },
        {
            "vp8_loop_filter_delta_q70_31x17.webp", 1u, 1u, 1u, 1u, 48u,
            {0, 0, 0, -4, 6}, {48, 34, 23, 3}, {20, 10, 5, 0},
            {0u, 0u, 3u, 3u}, {4u, 4u, 4u, 4u}, 0u, 20u, 0u, 1u,
            {-4, 0, 0, 0}, {12, 0, 0, 0}, 1u,
            UINT64_C(3176877635953420243),
            UINT64_C(15655573039128738070)
        },
        {
            "vp8_filter_level15_q70_31x17.webp", 0u, 0u, 0u, 0u, 28u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {4u, 4u, 4u, 4u}, 0u, 15u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(2570188311262057201),
            UINT64_C(17703928071573273120)
        },
        {
            "vp8_filter_strength100_q127_31x17.webp", 0u, 0u, 0u, 0u, 127u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {0u, 1u, 0u, 4u}, 0u, 63u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(1863813111785769350),
            UINT64_C(17986317700632372173)
        },
        {
            "vp8_prediction_yramp_q70_31x17.webp", 0u, 0u, 0u, 0u, 28u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {4u, 3u, 0u, 3u}, 0u, 0u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(6607089990693730189),
            UINT64_C(11374254562819007934)
        },
        {
            "vp8_prediction_xramp_q70_31x17.webp", 0u, 0u, 0u, 0u, 28u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {4u, 4u, 1u, 4u}, 0u, 0u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(8558977961149033210),
            UINT64_C(17354824860435175973)
        },
        {
            "vp8_prediction_diagonal_q70_31x17.webp", 0u, 0u, 0u, 0u, 28u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {4u, 4u, 1u, 3u}, 0u, 0u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(17551270454603076868),
            UINT64_C(18256653708610392587)
        },
        {
            "vp8_quantizer_q0_31x17.webp", 0u, 0u, 0u, 0u, 0u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {4u, 4u, 4u, 4u}, 0u, 0u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(9077694782508346185),
            UINT64_C(15444632536717323742)
        },
        {
            "vp8_quantizer_q127_31x17.webp", 0u, 0u, 0u, 0u, 127u,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
            {0u, 0u, 0u, 0u}, {0u, 1u, 0u, 4u}, 0u, 0u, 0u, 0u,
            {0, 0, 0, 0}, {0, 0, 0, 0}, 1u,
            UINT64_C(17456644456919064160),
            UINT64_C(5088848010108501383)
        }
    };

    for (size_t i = 0u; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        if (!test_vp8_coverage_vector(&vectors[i])) return 0;
    }
    return 1;
}

int test_vp8_multipartition_fixture(void)
{
    uint8_t *bytes = NULL;
    uint8_t *reconstructed = NULL;
    size_t size = 0u;
    size_t macroblock_count = 0u;
    size_t partition_count = 0u;
    size_t maximum_error = 0u;
    uint64_t total_error = 0u;
    QwWebPDocument document = {0};
    QwWebPVP8Header header = {0};
    QwWebPVP8Macroblock *macroblocks = NULL;
    QwWebPVP8TokenPartition partitions[8] = {{0}};
    QwImage reference = {0};
    const size_t pixels = 128u * 128u;
    static const size_t expected_partition_sizes[4] = {
        1963u, 1859u, 1898u, 1923u
    };
    int rc;

    if (!read_fixture("vp8_multipartition_p2_128x128.webp", &bytes, &size))
        return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8 ||
        document.width != 128u || document.height != 128u ||
        document.frames[0].has_alpha) {
        fprintf(stderr, "multi-partition VP8 metadata check failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        document.frames[0].image_data, document.frames[0].image_size,
        document.width, document.height, &header);
    if (rc != QW_STATUS_OK || header.token_partition_count != 4u) {
        fprintf(stderr,
                "multi-partition VP8 header check failed (%d, count=%u)\n",
                rc, header.token_partition_count);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_token_partitions(
        document.frames[0].image_data, document.frames[0].image_size,
        &header, partitions, &partition_count);
    if (rc != QW_STATUS_OK || partition_count != 4u) {
        fprintf(stderr,
                "multi-partition VP8 partition table failed (%d, %zu)\n",
                rc, partition_count);
        goto fail;
    }
    for (size_t i = 0u; i < partition_count; ++i) {
        if (!partitions[i].data ||
            partitions[i].size != expected_partition_sizes[i]) {
            fprintf(stderr,
                    "multi-partition VP8 partition %zu size mismatch (%zu)\n",
                    i, partitions[i].size);
            goto fail;
        }
    }
    rc = qwimage_webp_vp8_decode_macroblock_modes(
        document.frames[0].image_data, document.frames[0].image_size,
        &header, &macroblocks, &macroblock_count);
    if (rc != QW_STATUS_OK || macroblock_count != 64u || !macroblocks) {
        fprintf(stderr, "multi-partition VP8 modes failed (%d, %zu)\n",
                rc, macroblock_count);
        goto fail;
    }
    rc = qwimage_webp_vp8_decode_rgba(document.frames[0].image_data,
                                 document.frames[0].image_size,
                                 document.width, document.height,
                                 &reconstructed);
    if (rc != QW_STATUS_OK || !reconstructed) {
        fprintf(stderr, "multi-partition internal decode failed (%d)\n", rc);
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &reference);
    if (rc != QWIMAGE_OK || reference.width != document.width ||
        reference.height != document.height ||
        reference.format != QWIMAGE_PIXEL_RGB24 ||
        reference.size != pixels * 3u || !reference.pixels) {
        fprintf(stderr, "multi-partition reference decode failed (%d)\n", rc);
        goto fail;
    }
    for (size_t i = 0u; i < pixels; ++i) {
        if (reconstructed[i * 4u + 3u] != 255u) {
            fprintf(stderr, "multi-partition alpha mismatch at %zu\n", i);
            goto fail;
        }
        for (size_t channel = 0u; channel < 3u; ++channel) {
            int difference = (int)reconstructed[i * 4u + channel] -
                             (int)reference.pixels[i * 3u + channel];
            size_t error = (size_t)(difference < 0 ? -difference : difference);
            if (error > maximum_error) maximum_error = error;
            total_error += error;
        }
    }
    printf("multi-partition VP8: %ux%u token partitions=%zu sizes=",
           document.width, document.height, partition_count);
    for (size_t i = 0u; i < partition_count; ++i) {
        printf("%s%zu", i ? "," : "", partitions[i].size);
    }
    printf(" max RGB error=%zu mean RGB error=%.3f RGBA checksum=%llu "
           "public RGB checksum=%llu\n", maximum_error,
           (double)total_error / (double)(pixels * 3u),
           (unsigned long long)checksum(reconstructed, pixels * 4u),
           (unsigned long long)checksum(reference.pixels, reference.size));
    if (maximum_error != 0u ||
        checksum(reconstructed, pixels * 4u) !=
            UINT64_C(12875626219371720984) ||
        checksum(reference.pixels, reference.size) !=
            UINT64_C(13854725974748926434)) {
        fprintf(stderr, "multi-partition VP8 output golden failed\n");
        goto fail;
    }
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 1;

fail:
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(macroblocks);
    free(bytes);
    return 0;
}

static int test_vp8_partition_count_vector(const char *fixture_name,
                                           size_t expected_partition_count,
                                           const size_t *expected_sizes,
                                           uint64_t expected_rgba_checksum,
                                           uint64_t expected_public_checksum)
{
    uint8_t *bytes = NULL;
    uint8_t *reconstructed = NULL;
    size_t size = 0u;
    size_t partition_count = 0u;
    size_t maximum_error = 0u;
    uint64_t total_error = 0u;
    QwWebPDocument document = {0};
    QwWebPVP8Header header = {0};
    QwWebPVP8TokenPartition partitions[8] = {{0}};
    QwImage reference = {0};
    const size_t pixels = 128u * 128u;
    int rc;

    if (!read_fixture(fixture_name, &bytes, &size)) return 0;
    rc = qwimage_webp_document_parse(bytes, size, &document);
    if (rc != QW_STATUS_OK || document.frame_count != 1u ||
        document.frames[0].codec != QW_WEBP_CODEC_VP8 ||
        document.width != 128u || document.height != 128u ||
        document.frames[0].has_alpha) {
        fprintf(stderr, "VP8 partition-count metadata failed for %s (%d)\n",
                fixture_name, rc);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_keyframe_header(
        document.frames[0].image_data, document.frames[0].image_size,
        document.width, document.height, &header);
    if (rc != QW_STATUS_OK ||
        header.token_partition_count != expected_partition_count) {
        fprintf(stderr,
                "VP8 partition-count header failed for %s (%d, %u)\n",
                fixture_name, rc, header.token_partition_count);
        goto fail;
    }
    rc = qwimage_webp_vp8_parse_token_partitions(
        document.frames[0].image_data, document.frames[0].image_size,
        &header, partitions, &partition_count);
    if (rc != QW_STATUS_OK || partition_count != expected_partition_count) {
        fprintf(stderr,
                "VP8 partition table failed for %s (%d, %zu)\n",
                fixture_name, rc, partition_count);
        goto fail;
    }
    for (size_t i = 0u; i < partition_count; ++i) {
        if (!partitions[i].data || partitions[i].size < 2u ||
            (expected_sizes && expected_sizes[i] != 0u &&
             partitions[i].size != expected_sizes[i])) {
            fprintf(stderr,
                    "VP8 partition size check failed for %s partition %zu (%zu)\n",
                    fixture_name, i, partitions[i].size);
            goto fail;
        }
    }
    rc = qwimage_webp_vp8_decode_rgba(document.frames[0].image_data,
                                 document.frames[0].image_size,
                                 document.width, document.height,
                                 &reconstructed);
    if (rc != QW_STATUS_OK || !reconstructed) {
        fprintf(stderr, "VP8 partition-count internal decode failed for %s (%d)\n",
                fixture_name, rc);
        goto fail;
    }
    rc = qwimage_decode(bytes, size, &reference);
    if (rc != QWIMAGE_OK || reference.width != document.width ||
        reference.height != document.height ||
        reference.format != QWIMAGE_PIXEL_RGB24 ||
        reference.size != pixels * 3u || !reference.pixels) {
        fprintf(stderr, "VP8 partition-count reference decode failed for %s (%d)\n",
                fixture_name, rc);
        goto fail;
    }
    for (size_t i = 0u; i < pixels; ++i) {
        if (reconstructed[i * 4u + 3u] != 255u) {
            fprintf(stderr, "VP8 partition-count alpha mismatch in %s\n",
                    fixture_name);
            goto fail;
        }
        for (size_t channel = 0u; channel < 3u; ++channel) {
            int difference = (int)reconstructed[i * 4u + channel] -
                             (int)reference.pixels[i * 3u + channel];
            size_t error = (size_t)(difference < 0 ? -difference : difference);
            if (error > maximum_error) maximum_error = error;
            total_error += error;
        }
    }
    printf("VP8 partition-count %s: count=%zu sizes=", fixture_name,
           partition_count);
    for (size_t i = 0u; i < partition_count; ++i) {
        printf("%s%zu", i ? "," : "", partitions[i].size);
    }
    printf(" max RGB error=%zu mean RGB error=%.3f RGBA checksum=%llu "
           "public RGB checksum=%llu\n", maximum_error,
           (double)total_error / (double)(pixels * 3u),
           (unsigned long long)checksum(reconstructed, pixels * 4u),
           (unsigned long long)checksum(reference.pixels, reference.size));
    if (maximum_error != 0u ||
        (expected_rgba_checksum != 0u &&
         checksum(reconstructed, pixels * 4u) != expected_rgba_checksum) ||
        (expected_public_checksum != 0u &&
         checksum(reference.pixels, reference.size) != expected_public_checksum)) {
        fprintf(stderr, "VP8 partition-count output golden failed for %s\n",
                fixture_name);
        goto fail;
    }
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(bytes);
    return 1;

fail:
    qwimage_free(&reference);
    qwimage_webp_document_clear(&document);
    free(reconstructed);
    free(bytes);
    return 0;
}

int test_vp8_additional_partition_counts(void)
{
    static const size_t two_partition_sizes[2] = {3859u, 3780u};
    static const size_t eight_partition_sizes[8] = {
        1010u, 899u, 928u, 938u, 955u, 963u, 972u, 988u
    };
    return test_vp8_partition_count_vector(
               "vp8_multipartition_p1_128x128.webp", 2u,
               two_partition_sizes,
               UINT64_C(12875626219371720984),
               UINT64_C(13854725974748926434)) &&
           test_vp8_partition_count_vector(
               "vp8_multipartition_p3_128x128.webp", 8u,
               eight_partition_sizes,
               UINT64_C(12875626219371720984),
               UINT64_C(13854725974748926434));
}