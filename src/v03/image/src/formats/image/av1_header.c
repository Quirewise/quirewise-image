#include "av1_decoder.h"
#include "codec_bits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QWAV1_MI_SIZE 4
#define QWAV1_MI_SIZE_LOG2 2
#define QWAV1_MAX_TILE_WIDTH 4096
#define QWAV1_MAX_TILE_AREA (4096 * 2304)
#define QWAV1_PRIMARY_REF_NONE 7

#define QWAV1_OBU_SEQUENCE_HEADER 1
#define QWAV1_OBU_TEMPORAL_DELIMITER 2
#define QWAV1_OBU_FRAME_HEADER 3
#define QWAV1_OBU_TILE_GROUP 4
#define QWAV1_OBU_METADATA 5
#define QWAV1_OBU_FRAME 6
#define QWAV1_OBU_REDUNDANT_FRAME_HEADER 7
#define QWAV1_OBU_PADDING 15

static uint32_t av1_read_u(QwBitReader *reader, unsigned bits)
{
    return qwimage_bits_read(reader, bits);
}

static int av1_read_bool(QwBitReader *reader)
{
    return (int)qwimage_bits_read(reader, 1u);
}

static int av1_read_inv_signed(QwBitReader *reader, unsigned bits)
{
    return qwimage_bits_read_signed(reader, bits + 1u);
}

static int av1_get_unsigned_bits(unsigned value)
{
    unsigned bits = 0u;
    while (value) {
        value >>= 1;
        ++bits;
    }
    return (int)bits;
}

static int av1_read_uniform(QwBitReader *reader, int n)
{
    int l;
    int m;
    int v;
    if (n <= 1) return 0;
    l = av1_get_unsigned_bits((unsigned)n);
    m = (1 << l) - n;
    v = (int)qwimage_bits_read(reader, (unsigned)(l - 1));
    if (v < m) return v;
    return (v << 1) - m + av1_read_bool(reader);
}

static int av1_tile_log2(int block_size, int target)
{
    int k = 0;
    while (k < 31 && (block_size << k) < target) ++k;
    return k;
}

static int av1_ceil_pow2(int value, int log2)
{
    return (value + (1 << log2) - 1) >> log2;
}

static void av1_read_timing_info(QwBitReader *reader)
{
    (void)qwimage_bits_read64(reader, 32u);
    (void)qwimage_bits_read64(reader, 32u);
    if (av1_read_bool(reader)) (void)qwimage_bits_read_uvlc(reader);
}

static void av1_read_decoder_model_info(QwBitReader *reader)
{
    (void)av1_read_u(reader, 5u);
    (void)qwimage_bits_read64(reader, 32u);
    (void)av1_read_u(reader, 5u);
    (void)av1_read_u(reader, 5u);
}

static int av1_read_sequence_header(const uint8_t *data, size_t size,
                                    QwAv1SequenceHeader *sequence)
{
    QwBitReader reader;
    QwAv1SequenceHeader seq;
    memset(&seq, 0, sizeof(seq));
    qwimage_bits_init(&reader, data, size);

    seq.profile = (int)av1_read_u(&reader, 3u);
    if (seq.profile > 2) return 0;
    seq.still_picture = av1_read_bool(&reader);
    seq.reduced_still_picture_header = av1_read_bool(&reader);
    if (!seq.still_picture && seq.reduced_still_picture_header) return 0;

    if (seq.reduced_still_picture_header) {
        seq.operating_points = 1;
        seq.seq_level_idx[0] = (int)av1_read_u(&reader, 5u);
        seq.seq_tier[0] = 0;
    } else {
        seq.timing_info_present = av1_read_bool(&reader);
        if (seq.timing_info_present) {
            av1_read_timing_info(&reader);
            seq.decoder_model_info_present = av1_read_bool(&reader);
            if (seq.decoder_model_info_present)
                av1_read_decoder_model_info(&reader);
        }
        seq.display_model_info_present = av1_read_bool(&reader);
        seq.operating_points = (int)av1_read_u(&reader, 5u) + 1;
        if (seq.operating_points > 32) return 0;
        for (int index = 0; index < seq.operating_points; ++index) {
            seq.operating_point_idc[index] = (int)av1_read_u(&reader, 12u);
            seq.seq_level_idx[index] = (int)av1_read_u(&reader, 5u);
            if (seq.seq_level_idx[index] > 7)
                seq.seq_tier[index] = av1_read_bool(&reader);
            if (seq.decoder_model_info_present) {
                if (av1_read_bool(&reader)) {
                    int bits = (int)av1_read_u(&reader, 5u) + 1;
                    (void)qwimage_bits_read64(&reader, (unsigned)bits);
                    (void)qwimage_bits_read64(&reader, (unsigned)bits);
                    (void)av1_read_bool(&reader);
                }
            }
            if (seq.display_model_info_present) {
                if (av1_read_bool(&reader)) (void)av1_read_u(&reader, 4u);
            }
        }
    }

    seq.num_bits_width = (int)av1_read_u(&reader, 4u) + 1;
    seq.num_bits_height = (int)av1_read_u(&reader, 4u) + 1;
    seq.max_frame_width = (int)av1_read_u(&reader, (unsigned)seq.num_bits_width) + 1;
    seq.max_frame_height =
        (int)av1_read_u(&reader, (unsigned)seq.num_bits_height) + 1;
    if (!seq.reduced_still_picture_header) {
        seq.frame_id_numbers_present = av1_read_bool(&reader);
    }
    if (seq.frame_id_numbers_present) {
        seq.delta_frame_id_length = (int)av1_read_u(&reader, 4u) + 2;
        seq.frame_id_length =
            (int)av1_read_u(&reader, 3u) + seq.delta_frame_id_length + 1;
        if (seq.frame_id_length > 16) return 0;
    }

    seq.use_128x128_superblock = av1_read_bool(&reader);
    seq.sb_size = seq.use_128x128_superblock ? 128 : 64;
    seq.mib_size = seq.sb_size / QWAV1_MI_SIZE;
    seq.mib_size_log2 = seq.use_128x128_superblock ? 5 : 4;

    seq.enable_filter_intra = av1_read_bool(&reader);
    seq.enable_intra_edge_filter = av1_read_bool(&reader);

    if (seq.reduced_still_picture_header) {
        seq.seq_force_screen_content_tools = 2;
        seq.seq_force_integer_mv = 2;
        seq.order_hint_bits = 0;
    } else {
        seq.enable_interintra_compound = av1_read_bool(&reader);
        seq.enable_masked_compound = av1_read_bool(&reader);
        seq.enable_warped_motion = av1_read_bool(&reader);
        seq.enable_dual_filter = av1_read_bool(&reader);
        seq.enable_order_hint = av1_read_bool(&reader);
        if (seq.enable_order_hint) {
            seq.enable_jnt_comp = av1_read_bool(&reader);
            seq.enable_ref_frame_mvs = av1_read_bool(&reader);
        }
        if (av1_read_bool(&reader)) {
            seq.seq_force_screen_content_tools = 2;
        } else {
            seq.seq_force_screen_content_tools = av1_read_bool(&reader);
        }
        if (seq.seq_force_screen_content_tools > 0) {
            if (av1_read_bool(&reader)) {
                seq.seq_force_integer_mv = 2;
            } else {
                seq.seq_force_integer_mv = av1_read_bool(&reader);
            }
        } else {
            seq.seq_force_integer_mv = 2;
        }
        seq.order_hint_bits = seq.enable_order_hint
            ? (int)av1_read_u(&reader, 3u) + 1
            : 0;
    }

    seq.enable_superres = av1_read_bool(&reader);
    seq.enable_cdef = av1_read_bool(&reader);
    seq.enable_restoration = av1_read_bool(&reader);
    if (getenv("AV1SEQ"))
        fprintf(stderr,
                "AV1SEQ still=%d red=%d timing=%d disp=%d ops=%d idc0=%d "
                "lvl0=%d tier0=%d nbw=%d nbh=%d max=%dx%d fid=%d "
                "sb128=%d fi=%d ief=%d ic=%d mc=%d wm=%d df=%d oh=%d "
                "jnt=%d rfmvs=%d fsct=%d fimv=%d ohbits=%d sr=%d cdef=%d "
                "rest=%d\n",
                seq.still_picture, seq.reduced_still_picture_header,
                seq.timing_info_present, seq.display_model_info_present,
                seq.operating_points, seq.operating_point_idc[0],
                seq.seq_level_idx[0], seq.seq_tier[0], seq.num_bits_width,
                seq.num_bits_height, seq.max_frame_width, seq.max_frame_height,
                seq.frame_id_numbers_present, seq.use_128x128_superblock,
                seq.enable_filter_intra, seq.enable_intra_edge_filter,
                seq.enable_interintra_compound, seq.enable_masked_compound,
                seq.enable_warped_motion, seq.enable_dual_filter,
                seq.enable_order_hint, seq.enable_jnt_comp,
                seq.enable_ref_frame_mvs, seq.seq_force_screen_content_tools,
                seq.seq_force_integer_mv, seq.order_hint_bits,
                seq.enable_superres, seq.enable_cdef, seq.enable_restoration);
    if (getenv("AV1SEQ"))
        fprintf(stderr, "AV1SEQ2 sep_uv=%d mono=%d\n", seq.separate_uv_delta_q,
                seq.monochrome);

    seq.high_bitdepth = av1_read_bool(&reader);
    if (seq.profile == 2 && seq.high_bitdepth)
        seq.twelve_bit = av1_read_bool(&reader);
    seq.bit_depth = seq.twelve_bit ? 12 : (seq.high_bitdepth ? 10 : 8);
    if (seq.profile == 1) {
        seq.monochrome = 0;
    } else {
        seq.monochrome = av1_read_bool(&reader);
    }

    if (av1_read_bool(&reader)) {
        seq.color_primaries = (int)av1_read_u(&reader, 8u);
        seq.transfer_characteristics = (int)av1_read_u(&reader, 8u);
        seq.matrix_coefficients = (int)av1_read_u(&reader, 8u);
    } else {
        seq.color_primaries = 2;
        seq.transfer_characteristics = 2;
        seq.matrix_coefficients = 2;
    }

    if (seq.monochrome) {
        seq.color_range = av1_read_bool(&reader);
        seq.subsampling_x = 1;
        seq.subsampling_y = 1;
        seq.chroma_sample_position = 0;
        seq.separate_uv_delta_q = 0;
    } else if (seq.color_primaries == 1 && seq.transfer_characteristics == 13 &&
               seq.matrix_coefficients == 0) {
        seq.subsampling_x = 0;
        seq.subsampling_y = 0;
        seq.color_range = 1;
        if (!(seq.profile == 1 ||
              (seq.profile == 2 && seq.bit_depth == 12))) {
            return 0;
        }
    } else {
        seq.color_range = av1_read_bool(&reader);
        if (seq.profile == 0) {
            seq.subsampling_x = 1;
            seq.subsampling_y = 1;
        } else if (seq.profile == 1) {
            seq.subsampling_x = 0;
            seq.subsampling_y = 0;
        } else {
            if (seq.bit_depth == 12) {
                seq.subsampling_x = av1_read_bool(&reader);
                seq.subsampling_y = seq.subsampling_x
                    ? av1_read_bool(&reader) : 0;
            } else {
                seq.subsampling_x = 1;
                seq.subsampling_y = 0;
            }
        }
        if (seq.matrix_coefficients == 0 &&
            (seq.subsampling_x || seq.subsampling_y)) {
            return 0;
        }
        if (seq.subsampling_x && seq.subsampling_y)
            seq.chroma_sample_position = (int)av1_read_u(&reader, 2u);
        seq.separate_uv_delta_q = av1_read_bool(&reader);
    }

    seq.film_grain_params_present = av1_read_bool(&reader);
    if (reader.error) return 0;
    *sequence = seq;
    return 1;
}

static void av1_read_tile_info(QwBitReader *reader,
                               const QwAv1SequenceHeader *seq,
                               QwAv1TileLayout *tiles)
{
    int sb_cols = av1_ceil_pow2((seq->max_frame_width + QWAV1_MI_SIZE - 1) /
                                    QWAV1_MI_SIZE,
                                seq->mib_size_log2);
    int sb_rows = av1_ceil_pow2((seq->max_frame_height + QWAV1_MI_SIZE - 1) /
                                    QWAV1_MI_SIZE,
                                seq->mib_size_log2);
    int sb_size_log2 = seq->mib_size_log2 + QWAV1_MI_SIZE_LOG2;
    int max_width_sb = QWAV1_MAX_TILE_WIDTH >> sb_size_log2;
    int max_tile_area_sb = QWAV1_MAX_TILE_AREA >> (2 * sb_size_log2);
    int min_log2_cols;
    int max_log2_cols;
    int max_log2_rows;
    int min_log2;
    int width_sb = sb_cols;
    int height_sb = sb_rows;

    memset(tiles, 0, sizeof(*tiles));
    tiles->sb_cols = sb_cols;
    tiles->sb_rows = sb_rows;
    tiles->min_log2 = 0;
    min_log2_cols = av1_tile_log2(max_width_sb, sb_cols);
    max_log2_cols = av1_tile_log2(1, sb_cols < QWAV1_MAX_TILE_COLS
                                        ? sb_cols : QWAV1_MAX_TILE_COLS);
    max_log2_rows = av1_tile_log2(1, sb_rows < QWAV1_MAX_TILE_ROWS
                                        ? sb_rows : QWAV1_MAX_TILE_ROWS);
    min_log2 = av1_tile_log2(max_tile_area_sb, sb_cols * sb_rows);
    if (min_log2 < min_log2_cols) min_log2 = min_log2_cols;
    tiles->min_log2 = min_log2;

    tiles->uniform_spacing = av1_read_bool(reader);
    if (tiles->uniform_spacing) {
        int size_sb;
        tiles->log2_cols = min_log2_cols;
        while (tiles->log2_cols < max_log2_cols) {
            if (!av1_read_bool(reader)) break;
            ++tiles->log2_cols;
        }
        size_sb = av1_ceil_pow2(sb_cols, tiles->log2_cols);
        tiles->cols = 0;
        for (int start = 0; start < sb_cols; start += size_sb) {
            if (tiles->cols < QWAV1_MAX_TILE_COLS)
                tiles->col_start_sb[tiles->cols] = start;
            ++tiles->cols;
        }
        if (tiles->cols <= QWAV1_MAX_TILE_COLS)
            tiles->col_start_sb[tiles->cols] = sb_cols;

        tiles->min_log2_rows = min_log2 - tiles->log2_cols;
        if (tiles->min_log2_rows < 0) tiles->min_log2_rows = 0;
        tiles->max_height_sb = sb_rows >> tiles->min_log2_rows;
        tiles->log2_rows = tiles->min_log2_rows;
        while (tiles->log2_rows < max_log2_rows) {
            if (!av1_read_bool(reader)) break;
            ++tiles->log2_rows;
        }
        size_sb = av1_ceil_pow2(sb_rows, tiles->log2_rows);
        tiles->rows = 0;
        for (int start = 0; start < sb_rows; start += size_sb) {
            if (tiles->rows < QWAV1_MAX_TILE_ROWS)
                tiles->row_start_sb[tiles->rows] = start;
            ++tiles->rows;
        }
        if (tiles->rows <= QWAV1_MAX_TILE_ROWS)
            tiles->row_start_sb[tiles->rows] = sb_rows;
    } else {
        int widest_tile_sb = 1;
        int max_tile_area = sb_cols * sb_rows;
        tiles->cols = 0;
        while (width_sb > 0 && tiles->cols < QWAV1_MAX_TILE_COLS) {
            int max_width = width_sb < max_width_sb ? width_sb : max_width_sb;
            int size_sb = 1 + av1_read_uniform(reader, max_width);
            if (tiles->cols < QWAV1_MAX_TILE_COLS)
                tiles->col_start_sb[tiles->cols] = sb_cols - width_sb;
            width_sb -= size_sb;
            if (size_sb > widest_tile_sb) widest_tile_sb = size_sb;
            ++tiles->cols;
        }
        if (tiles->cols <= QWAV1_MAX_TILE_COLS)
            tiles->col_start_sb[tiles->cols] = sb_cols;
        tiles->log2_cols = av1_tile_log2(1, tiles->cols);
        tiles->min_log2_rows = 0;
        if (tiles->min_log2) max_tile_area >>= (tiles->min_log2 + 1);
        tiles->max_height_sb = max_tile_area / widest_tile_sb;
        if (tiles->max_height_sb < 1) tiles->max_height_sb = 1;

        tiles->rows = 0;
        while (height_sb > 0 && tiles->rows < QWAV1_MAX_TILE_ROWS) {
            int max_height = height_sb < tiles->max_height_sb
                ? height_sb : tiles->max_height_sb;
            int size_sb = 1 + av1_read_uniform(reader, max_height);
            if (tiles->rows < QWAV1_MAX_TILE_ROWS)
                tiles->row_start_sb[tiles->rows] = sb_rows - height_sb;
            height_sb -= size_sb;
            ++tiles->rows;
        }
        if (tiles->rows <= QWAV1_MAX_TILE_ROWS)
            tiles->row_start_sb[tiles->rows] = sb_rows;
        tiles->log2_rows = av1_tile_log2(1, tiles->rows);
    }

    if (tiles->cols * tiles->rows > 1) {
        tiles->context_update_tile_id =
            (int)av1_read_u(reader, (unsigned)(tiles->log2_cols + tiles->log2_rows));
        tiles->tile_size_bytes = (int)av1_read_u(reader, 2u) + 1;
    }
}

static int av1_seg_feature_bits(int feature)
{
    static const int table[QWAV1_MAX_SEG_FEATURES] = {8, 6, 6, 6, 6, 3, 0, 0};
    return table[feature];
}

static int av1_seg_feature_signed(int feature)
{
    return feature < 5;
}

static int av1_seg_feature_max(int feature)
{
    static const int table[QWAV1_MAX_SEG_FEATURES] = {255, 63, 63, 63, 63, 7, 0, 0};
    return table[feature];
}

static int av1_seg_qindex(const QwAv1FrameHeader *frame, int segment,
                          int base_qindex)
{
    int qindex = base_qindex;
    if (frame->segmentation.enabled &&
        frame->segmentation.feature_enabled[segment][0]) {
        qindex += frame->segmentation.feature_data[segment][0];
        if (qindex < 0) qindex = 0;
        if (qindex > 255) qindex = 255;
    }
    return qindex;
}

static int av1_is_coded_lossless(const QwAv1FrameHeader *frame)
{
    int segments = frame->segmentation.enabled ? QWAV1_MAX_SEGMENTS : 1;
    for (int segment = 0; segment < segments; ++segment) {
        int qindex = av1_seg_qindex(frame, segment, frame->quant.base_q_idx);
        if (qindex != 0 || frame->quant.delta_q_y_dc != 0 ||
            frame->quant.delta_q_u_dc != 0 || frame->quant.delta_q_u_ac != 0 ||
            frame->quant.delta_q_v_dc != 0 || frame->quant.delta_q_v_ac != 0) {
            return 0;
        }
    }
    return 1;
}

static int av1_superres_scaled_width(int width, int denominator)
{
    int64_t scaled = ((int64_t)width * 8) / denominator;
    if (scaled < 1) scaled = 1;
    if (scaled > width) scaled = width;
    return (int)scaled;
}

static int av1_parse_frame_header_tail(QwBitReader *reader,
                                       const QwAv1SequenceHeader *seq,
                                       QwAv1FrameHeader *frame,
                                       int num_planes)
{
    /* Quantization parameters. */
    frame->quant.base_q_idx = (int)av1_read_u(reader, 8u);
    frame->quant.delta_q_y_dc =
        av1_read_bool(reader) ? av1_read_inv_signed(reader, 6u) : 0;
    if (num_planes > 1) {
        int diff_uv = 0;
        frame->quant.separate_uv_delta_q = seq->separate_uv_delta_q;
        if (seq->separate_uv_delta_q) diff_uv = av1_read_bool(reader);
        frame->quant.delta_q_u_dc =
            av1_read_bool(reader) ? av1_read_inv_signed(reader, 6u) : 0;
        frame->quant.delta_q_u_ac =
            av1_read_bool(reader) ? av1_read_inv_signed(reader, 6u) : 0;
        if (diff_uv) {
            frame->quant.delta_q_v_dc =
                av1_read_bool(reader) ? av1_read_inv_signed(reader, 6u) : 0;
            frame->quant.delta_q_v_ac =
                av1_read_bool(reader) ? av1_read_inv_signed(reader, 6u) : 0;
        } else {
            frame->quant.delta_q_v_dc = frame->quant.delta_q_u_dc;
            frame->quant.delta_q_v_ac = frame->quant.delta_q_u_ac;
        }
    }
    frame->quant.using_qmatrix = av1_read_bool(reader);
    if (frame->quant.using_qmatrix) {
        frame->quant.qmatrix_y = (int)av1_read_u(reader, 4u);
        frame->quant.qmatrix_u = (int)av1_read_u(reader, 4u);
        frame->quant.qmatrix_v = seq->separate_uv_delta_q
            ? (int)av1_read_u(reader, 4u)
            : frame->quant.qmatrix_u;
    }

    /* Segmentation parameters (primary reference is none for a still key
     * frame). */
    if (getenv("AV1STEP"))
        fprintf(stderr, "AV1STEP Q bits=%zu\n",
                qwimage_bits_position(reader));
    frame->segmentation.enabled = av1_read_bool(reader);
    if (frame->segmentation.enabled) {
        frame->segmentation.update_map = 1;
        frame->segmentation.temporal_update = 0;
        frame->segmentation.update_data = 1;
        for (int segment = 0; segment < QWAV1_MAX_SEGMENTS; ++segment) {
            for (int feature = 0; feature < QWAV1_MAX_SEG_FEATURES; ++feature) {
                int enabled = av1_read_bool(reader);
                int data = 0;
                frame->segmentation.feature_enabled[segment][feature] = enabled;
                if (!enabled) continue;
                if (av1_seg_feature_bits(feature) != 0) {
                    int bits = av1_get_unsigned_bits(
                        (unsigned)av1_seg_feature_max(feature));
                    data = av1_seg_feature_signed(feature)
                        ? av1_read_inv_signed(reader, (unsigned)bits)
                        : (int)av1_read_u(reader, (unsigned)bits);
                    if (data < -av1_seg_feature_max(feature))
                        data = -av1_seg_feature_max(feature);
                    if (data > av1_seg_feature_max(feature))
                        data = av1_seg_feature_max(feature);
                }
                frame->segmentation.feature_data[segment][feature] = data;
            }
        }
    }
    {
        int preskip = 0, last = 0;
        for (int seg = 0; seg < QWAV1_MAX_SEGMENTS; ++seg) {
            for (int feat = 0; feat < QWAV1_MAX_SEG_FEATURES; ++feat) {
                if (frame->segmentation.feature_enabled[seg][feat]) {
                    if (feat >= 5) preskip = 1;
                    last = seg;
                }
            }
        }
        frame->segmentation.segid_preskip = preskip;
        frame->segmentation.last_active_segid = last;
    }

    if (getenv("AV1STEP"))
        fprintf(stderr, "AV1STEP S bits=%zu\n",
                qwimage_bits_position(reader));
    frame->delta_q_present =
        frame->quant.base_q_idx > 0 ? av1_read_bool(reader) : 0;
    if (frame->delta_q_present) {
        frame->delta_q_res = 1 << av1_read_u(reader, 2u);
        if (!frame->allow_intrabc)
            frame->delta_lf_present = av1_read_bool(reader);
        if (frame->delta_lf_present) {
            frame->delta_lf_res = 1 << av1_read_u(reader, 2u);
            frame->delta_lf_multi = av1_read_bool(reader);
        }
    }

    frame->coded_lossless = av1_is_coded_lossless(frame);
    frame->all_lossless = frame->coded_lossless && !frame->use_superres;
    if (getenv("AV1TRACE"))
        fprintf(stderr,
                "AV1TRACE base_q=%d lossless=%d seg=%d w=%u h=%u tiles=%d "
                "cdef_bits=%d damp=%d rest=%d,%d,%d tx_mode=%d red=%d "
                "deltaq=%d dqres=%d dqm=%d lf=%d,%d,%d,%d "
                "sharp=%d dqy=%d dqu=%d dquac=%d dqvd=%d dqvac=%d\n",
                frame->quant.base_q_idx, frame->coded_lossless,
                frame->segmentation.enabled, (unsigned)frame->upscaled_width,
                (unsigned)frame->frame_height, frame->tile_count,
                frame->cdef_bits, frame->cdef_damping, frame->restoration_type[0],
                frame->restoration_type[1], frame->restoration_type[2],
                frame->tx_mode, frame->reduced_tx_set_used,
                frame->delta_q_present, frame->delta_q_res, frame->delta_lf_multi,
                frame->loop_filter_level[0], frame->loop_filter_level[1],
                frame->loop_filter_level[2], frame->loop_filter_level[3],
                frame->loop_filter_sharpness, frame->quant.delta_q_y_dc,
                frame->quant.delta_q_u_dc, frame->quant.delta_q_u_ac,
                frame->quant.delta_q_v_dc, frame->quant.delta_q_v_ac);
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1h: base_q=%d lossless=%d\n",
            frame->quant.base_q_idx, frame->coded_lossless);
#endif

    /* Loop filter parameters. */
    if (frame->allow_intrabc || frame->coded_lossless) {
        static const int default_ref[QWAV1_REF_FRAMES] =
            {1, 0, 0, 0, 0, -1, -1, -1};
        memcpy(frame->loop_filter_ref_deltas, default_ref,
               sizeof(default_ref));
        frame->loop_filter_mode_deltas[0] = 0;
        frame->loop_filter_mode_deltas[1] = 0;
    } else {
        static const int default_ref[QWAV1_REF_FRAMES] =
            {1, 0, 0, 0, 0, -1, -1, -1};
        memcpy(frame->loop_filter_ref_deltas, default_ref,
               sizeof(default_ref));
        frame->loop_filter_level[0] = (int)av1_read_u(reader, 6u);
        frame->loop_filter_level[1] = (int)av1_read_u(reader, 6u);
        if (num_planes > 1 &&
            (frame->loop_filter_level[0] || frame->loop_filter_level[1])) {
            frame->loop_filter_level[2] = (int)av1_read_u(reader, 6u);
            frame->loop_filter_level[3] = (int)av1_read_u(reader, 6u);
        }
        frame->loop_filter_sharpness = (int)av1_read_u(reader, 3u);
        frame->loop_filter_delta_enabled = av1_read_bool(reader);
        if (frame->loop_filter_delta_enabled) {
            frame->loop_filter_delta_update = av1_read_bool(reader);
            if (frame->loop_filter_delta_update) {
                for (int index = 0; index < QWAV1_REF_FRAMES; ++index) {
                    if (av1_read_bool(reader))
                        frame->loop_filter_ref_deltas[index] =
                            av1_read_inv_signed(reader, 6u);
                }
                for (int index = 0; index < QWAV1_MAX_MODE_LF_DELTAS; ++index) {
                    if (av1_read_bool(reader))
                        frame->loop_filter_mode_deltas[index] =
                            av1_read_inv_signed(reader, 6u);
                }
            }
        }
    }

    if (!frame->coded_lossless && seq->enable_cdef &&
        !frame->allow_intrabc) {
        frame->cdef_damping = (int)av1_read_u(reader, 2u) + 3;
        frame->cdef_bits = (int)av1_read_u(reader, 2u);
        for (int index = 0; index < (1 << frame->cdef_bits); ++index) {
            int y = (int)av1_read_u(reader, 6u);
            int uv = num_planes > 1 ? (int)av1_read_u(reader, 6u) : 0;
            int yp = y >> 2, ys = y & 3;
            int up = uv >> 2, us = uv & 3;
            if (ys == 3) ys = 4;
            if (us == 3) us = 4;
            frame->cdef_y_strength[index] = (yp & 15) | (ys << 4);
            frame->cdef_uv_strength[index] = (up & 15) | (us << 4);
        }
    }

    if (!frame->all_lossless && seq->enable_restoration &&
        !frame->allow_intrabc) {
        int all_none = 1;
        int chroma_none = 1;
        for (int plane = 0; plane < num_planes; ++plane) {
            if (av1_read_bool(reader)) {
                /* RESTORE_WIENER (1) or RESTORE_SGRPROJ (2) */
                frame->restoration_type[plane] =
                    av1_read_bool(reader) ? 2 : 1;
            } else {
                /* RESTORE_SWITCHABLE (3) or RESTORE_NONE (0) */
                frame->restoration_type[plane] =
                    av1_read_bool(reader) ? 3 : 0;
            }
            if (frame->restoration_type[plane] != 0) {
                all_none = 0;
                if (plane != 0) chroma_none = 0;
            }
        }
        if (!all_none) {
            int unit_size = seq->sb_size;
            frame->restoration_unit_size[0] = unit_size;
            frame->restoration_unit_size[1] = unit_size;
            frame->restoration_unit_size[2] = unit_size;
            if (unit_size == 64)
                frame->restoration_unit_size[0] <<= av1_read_bool(reader);
            if (frame->restoration_unit_size[0] > 64)
                frame->restoration_unit_size[0] <<= av1_read_bool(reader);
            if (num_planes > 1) {
                int shift = seq->subsampling_x < seq->subsampling_y
                    ? seq->subsampling_x : seq->subsampling_y;
                if (shift && !chroma_none) {
                    frame->restoration_unit_size[1] =
                        frame->restoration_unit_size[0] >>
                        (av1_read_bool(reader) * shift);
                } else {
                    frame->restoration_unit_size[1] =
                        frame->restoration_unit_size[0];
                }
                frame->restoration_unit_size[2] =
                    frame->restoration_unit_size[1];
            }
        } else {
            frame->restoration_unit_size[0] = 256;
            frame->restoration_unit_size[1] = 256;
            frame->restoration_unit_size[2] = 256;
        }
    } else {
        frame->restoration_type[0] = 0;
        frame->restoration_type[1] = 0;
        frame->restoration_type[2] = 0;
        frame->restoration_unit_size[0] = 256;
        frame->restoration_unit_size[1] = 256;
        frame->restoration_unit_size[2] = 256;
    }

    if (frame->coded_lossless) {
        frame->tx_mode = 0; /* TX_MODE_ONLY_4X4 */
    } else {
        frame->tx_mode = av1_read_bool(reader) ? 2 : 1;
    }
    frame->reference_mode = 0;
    frame->skip_mode_flag = 0;
    frame->allow_warped_motion = 0;
    frame->reduced_tx_set_used = av1_read_bool(reader);
    if (getenv("AV1STEP"))
        fprintf(stderr, "AV1STEP R bits=%zu\n",
                qwimage_bits_position(reader));

    if (getenv("AV1TRACE"))
        fprintf(stderr,
                "AV1FIN lf=%d,%d,%d,%d sharp=%d cdef_bits=%d damp=%d "
                "rest=%d,%d,%d tx_mode=%d red=%d deltaq=%d dqres=%d "
                "dlf=%d dlfres=%d dlfmulti=%d lossless=%d intrabc=%d\n",
                frame->loop_filter_level[0], frame->loop_filter_level[1],
                frame->loop_filter_level[2], frame->loop_filter_level[3],
                frame->loop_filter_sharpness, frame->cdef_bits,
                frame->cdef_damping, frame->restoration_type[0],
                frame->restoration_type[1], frame->restoration_type[2],
                frame->tx_mode, frame->reduced_tx_set_used,
                frame->delta_q_present, frame->delta_q_res,
                frame->delta_lf_present, frame->delta_lf_res,
                frame->delta_lf_multi, frame->coded_lossless,
                frame->allow_intrabc);
    if (getenv("AV1TRACE"))
        fprintf(stderr, "AV1LRU unit=%d,%d,%d w=%u h=%u\n",
                frame->restoration_unit_size[0],
                frame->restoration_unit_size[1],
                frame->restoration_unit_size[2], frame->upscaled_width,
                frame->frame_height);
    if (seq->film_grain_params_present) {
        frame->apply_grain = av1_read_bool(reader);
        if (frame->apply_grain) return 0;
    }
    return reader->error ? 0 : 1;
}

static int av1_parse_frame_header_reduced(QwBitReader *reader,
                                          const QwAv1SequenceHeader *seq,
                                          QwAv1FrameHeader *frame)
{
    int num_planes = seq->monochrome ? 1 : 3;
    int width = seq->max_frame_width;
    int height = seq->max_frame_height;

    frame->frame_type = 0; /* KEY_FRAME */
    frame->show_frame = 1;
    frame->showable_frame = 0;
    frame->error_resilient_mode = 1;
    frame->disable_cdf_update = av1_read_bool(reader);
    frame->allow_screen_content_tools =
        seq->seq_force_screen_content_tools == 2
            ? av1_read_bool(reader)
            : seq->seq_force_screen_content_tools;
    if (frame->allow_screen_content_tools) {
        frame->force_integer_mv = seq->seq_force_integer_mv == 2
            ? av1_read_bool(reader)
            : seq->seq_force_integer_mv;
    } else {
        frame->force_integer_mv = 0;
    }
    frame->refresh_frame_flags = 0xff;

    frame->upscaled_width = width;
    frame->upscaled_height = height;
    if (seq->enable_superres) {
        frame->use_superres = av1_read_bool(reader);
        if (frame->use_superres) {
            frame->superres_denom = (int)av1_read_u(reader, 3u) + 9;
            frame->frame_width =
                av1_superres_scaled_width(width, frame->superres_denom);
            frame->frame_height =
                av1_superres_scaled_width(height, frame->superres_denom);
        } else {
            frame->superres_denom = 8;
            frame->frame_width = width;
            frame->frame_height = height;
        }
    } else {
        frame->use_superres = 0;
        frame->superres_denom = 8;
        frame->frame_width = width;
        frame->frame_height = height;
    }
    if (av1_read_bool(reader)) {
        frame->render_width = (int)av1_read_u(reader, 16u) + 1;
        frame->render_height = (int)av1_read_u(reader, 16u) + 1;
    } else {
        frame->render_width = frame->upscaled_width;
        frame->render_height = frame->upscaled_height;
    }
    if (frame->allow_screen_content_tools && !frame->use_superres)
        frame->allow_intrabc = av1_read_bool(reader);
    if (getenv("AV1HDRT"))
        fprintf(stderr,
                "AV1HDRT still=%d red=%d type=%d show=%d cdf=%d sct=%d superres=%d/%d render=%d,%d intrabc=%d\n",
                seq->still_picture, seq->reduced_still_picture_header,
                frame->frame_type, frame->show_frame, frame->disable_cdf_update,
                frame->allow_screen_content_tools, seq->enable_superres,
                frame->use_superres, frame->render_width, frame->render_height,
                frame->allow_intrabc);

    frame->mi_cols = (frame->frame_width + QWAV1_MI_SIZE - 1) / QWAV1_MI_SIZE;
    frame->mi_rows = (frame->frame_height + QWAV1_MI_SIZE - 1) / QWAV1_MI_SIZE;

    av1_read_tile_info(reader, seq, &frame->tiles);
    if (getenv("AV1STEP"))
        fprintf(stderr, "AV1STEP TI bits=%zu\n",
                qwimage_bits_position(reader));
    if (frame->tiles.cols * frame->tiles.rows > 1) {
        /* Tile-group layout with several tiles is parsed in the OBU layer. */
    }

    return av1_parse_frame_header_tail(reader, seq, frame,
                                       num_planes);
}

static int av1_parse_frame_header_nonreduced(QwBitReader *reader,
                                             const QwAv1SequenceHeader *seq,
                                             QwAv1FrameHeader *frame)
{
    int num_planes = seq->monochrome ? 1 : 3;
    int width = seq->max_frame_width;
    int height = seq->max_frame_height;
    int show_existing = av1_read_bool(reader);
    if (show_existing) return 0; /* show_existing_frame is not a still image */
    frame->frame_type = (int)av1_read_u(reader, 2u);
    if (frame->frame_type != 0) return 0; /* KEY_FRAME only */
    frame->show_frame = av1_read_bool(reader);
    if (!frame->show_frame) frame->showable_frame = av1_read_bool(reader);
    frame->error_resilient_mode = 1;
    frame->refresh_frame_flags = 0xff;
    frame->disable_cdf_update = av1_read_bool(reader);
    frame->allow_screen_content_tools =
        seq->seq_force_screen_content_tools == 2
            ? av1_read_bool(reader)
            : seq->seq_force_screen_content_tools;
    if (frame->allow_screen_content_tools) {
        frame->force_integer_mv = seq->seq_force_integer_mv == 2
            ? av1_read_bool(reader)
            : seq->seq_force_integer_mv;
    } else {
        frame->force_integer_mv = 0;
    }
    if (seq->frame_id_numbers_present) return 0;
    {
        int fs_override = av1_read_bool(reader);
        if (seq->enable_order_hint && seq->order_hint_bits > 0)
            (void)av1_read_u(reader, (unsigned)seq->order_hint_bits);
        if (fs_override) {
            width = (int)av1_read_u(reader, (unsigned)seq->num_bits_width) + 1;
            height =
                (int)av1_read_u(reader, (unsigned)seq->num_bits_height) + 1;
            if (width > seq->max_frame_width ||
                height > seq->max_frame_height)
                return 0;
        }
    }
    frame->upscaled_width = width;
    frame->upscaled_height = height;
    if (seq->enable_superres) {
        frame->use_superres = av1_read_bool(reader);
        if (frame->use_superres) {
            frame->superres_denom = (int)av1_read_u(reader, 3u) + 9;
            frame->frame_width =
                av1_superres_scaled_width(width, frame->superres_denom);
            frame->frame_height =
                av1_superres_scaled_width(height, frame->superres_denom);
        } else {
            frame->superres_denom = 8;
            frame->frame_width = width;
            frame->frame_height = height;
        }
    } else {
        frame->use_superres = 0;
        frame->superres_denom = 8;
        frame->frame_width = width;
        frame->frame_height = height;
    }
    if (av1_read_bool(reader)) {
        frame->render_width = (int)av1_read_u(reader, 16u) + 1;
        frame->render_height = (int)av1_read_u(reader, 16u) + 1;
    } else {
        frame->render_width = frame->upscaled_width;
        frame->render_height = frame->upscaled_height;
    }
    if (frame->allow_screen_content_tools && !frame->use_superres)
        frame->allow_intrabc = av1_read_bool(reader);
    if (getenv("AV1HDRT"))
        fprintf(stderr,
                "AV1HDRT2 still=%d red=%d type=%d show=%d cdf=%d sct=%d "
                "fimv=%d render=%d,%d intrabc=%d tell=%zu\n",
                seq->still_picture, seq->reduced_still_picture_header,
                frame->frame_type, frame->show_frame, frame->disable_cdf_update,
                frame->allow_screen_content_tools, frame->force_integer_mv,
                frame->render_width, frame->render_height, frame->allow_intrabc,
                qwimage_bits_position(reader));

    frame->mi_cols = (frame->frame_width + QWAV1_MI_SIZE - 1) / QWAV1_MI_SIZE;
    frame->mi_rows = (frame->frame_height + QWAV1_MI_SIZE - 1) / QWAV1_MI_SIZE;

    if (!frame->disable_cdf_update) (void)av1_read_bool(reader);
    av1_read_tile_info(reader, seq, &frame->tiles);
    return av1_parse_frame_header_tail(reader, seq, frame, num_planes);
}

static int av1_split_tiles(const uint8_t *data, size_t size,
                           const QwAv1FrameHeader *frame,
                           QwAv1FrameHeader *out);

int qwimage_av1_parse_sequence_header(const uint8_t *data, size_t size,
                                      QwAv1SequenceHeader *out_seq)
{
    if (!data || !size || !out_seq) return 0;
    return av1_read_sequence_header(data, size, out_seq);
}

int qwimage_av1_parse_frame_header(const uint8_t *data, size_t size,
                                   const QwAv1SequenceHeader *seq,
                                   QwAv1FrameHeader *out_frame)
{
    QwBitReader reader;
    QwAv1FrameHeader frame;
    size_t bit_position;
    size_t header_bytes;
    if (!data || !size || !seq || !out_frame) return 0;
    memset(&frame, 0, sizeof(frame));
    frame.seq = seq;
    if (!seq->reduced_still_picture_header) return 0;
    qwimage_bits_init(&reader, data, size);
    if (!av1_parse_frame_header_reduced(&reader, seq, &frame)) return 0;
    if (reader.error) return 0;
    bit_position = qwimage_bits_position(&reader);
    header_bytes = (bit_position + 7u) / 8u;
#ifdef QWAV1_TRACE
    fprintf(stderr, "av1h: frame header bits=%zu bytes=%zu of %zu\n",
            bit_position, header_bytes, size);
#endif
    if (header_bytes > size) return 0;
    if (!av1_split_tiles(data + header_bytes, size - header_bytes, &frame,
                         &frame)) {
        return 0;
    }
    *out_frame = frame;
    out_frame->seq = seq;
    return 1;
}

static int av1_read_obu_header(const uint8_t *data, size_t size,
                               size_t *position, int *out_type,
                               uint64_t *out_payload_size, int *out_has_size)
{
    uint8_t header;
    size_t cursor = *position;
    int type;
    int extension;
    int has_size;
    if (cursor >= size) return 0;
    header = data[cursor++];
    if ((header & 0x80u) != 0u) return 0;
    type = (header >> 3) & 0x0f;
    extension = (header >> 2) & 1;
    has_size = (header >> 1) & 1;
    if ((header & 1u) != 0u) return 0;
    if (extension) {
        if (cursor >= size) return 0;
        if ((data[cursor] & 0x07u) != 0u) return 0;
        cursor += 1u;
    }
    if (has_size) {
        QwBitReader leb;
        uint64_t payload_size;
        qwimage_bits_init_at(&leb, data, size, cursor * 8u);
        if (!qwimage_bits_read_leb128(&leb, &payload_size)) return 0;
        if ((leb.bit_offset & 7u) != 0u) return 0;
        cursor = leb.bit_offset / 8u;
        if (payload_size > size - cursor) return 0;
        *out_payload_size = payload_size;
    } else {
        *out_payload_size = size - cursor;
    }
    *out_type = type;
    *out_has_size = has_size;
    *position = cursor;
    return 1;
}

static int av1_split_tiles(const uint8_t *data, size_t size,
                           const QwAv1FrameHeader *frame, QwAv1FrameHeader *out)
{
    int tile_count = frame->tiles.cols * frame->tiles.rows;
    size_t position = 0u;
    QwBitReader reader;
    if (tile_count <= 0 || tile_count > QWAV1_MAX_TILE_COLS || size == 0u)
        return 0;
    if (tile_count == 1) {
        out->tile_ptr[0] = data;
        out->tile_size[0] = size;
        out->tile_count = 1;
        return 1;
    }
    qwimage_bits_init(&reader, data, size);
    if (av1_read_bool(&reader)) {
        int tile_bits = frame->tiles.log2_cols + frame->tiles.log2_rows;
        int start_tile = (int)av1_read_u(&reader, (unsigned)tile_bits);
        int end_tile = (int)av1_read_u(&reader, (unsigned)tile_bits);
        if (start_tile != 0 || end_tile != tile_count - 1) return 0;
        position = (qwimage_bits_position(&reader) + 7u) / 8u;
    } else {
        position = 1u;
    }
    for (int tile = 0; tile < tile_count; ++tile) {
        size_t tile_size;
        if (tile == tile_count - 1) {
            tile_size = size - position;
        } else {
            size_t field_bytes = (size_t)frame->tiles.tile_size_bytes;
            if (field_bytes == 0u || size - position < field_bytes) return 0;
            tile_size = 0u;
            for (size_t byte = 0u; byte < field_bytes; ++byte)
                tile_size |= (size_t)data[position + byte] << (8 * byte);
            position += field_bytes;
            tile_size += 1u;
            if (tile_size > size - position) return 0;
        }
        out->tile_ptr[tile] = data + position;
        out->tile_size[tile] = tile_size;
        position += tile_size;
    }
    out->tile_count = tile_count;
    return 1;
}

int qwimage_av1_parse_still(const void *data, size_t size,
                            QwAv1SequenceHeader *out_seq,
                            QwAv1FrameHeader *out_frame)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 0u;
    QwAv1SequenceHeader seq;
    QwAv1FrameHeader frame;
    int have_seq = 0;
    int have_frame = 0;
    int have_frame_header = 0;

    if (!bytes || !size || !out_seq || !out_frame) return 0;
    memset(&seq, 0, sizeof(seq));
    memset(&frame, 0, sizeof(frame));
    while (position < size) {
        int type;
        uint64_t payload_size;
        int has_size;
        const uint8_t *payload;
        if (!av1_read_obu_header(bytes, size, &position, &type, &payload_size,
                                 &has_size)) {
            return 0;
        }
        payload = bytes + position;
        if (getenv("AV1TRACE"))
            fprintf(stderr, "AV1TRACE obu type=%d size=%llu pos=%zu\n", type,
                    (unsigned long long)payload_size, position);
        if (payload_size > size - position) return 0;
        if (type == QWAV1_OBU_SEQUENCE_HEADER) {
            if (have_seq || !av1_read_sequence_header(payload,
                                                      (size_t)payload_size,
                                                      &seq)) {
                return 0;
            }
            have_seq = 1;
        } else if (type == QWAV1_OBU_FRAME) {
            QwBitReader reader;
            size_t header_bytes;
            if (!have_seq || have_frame || have_frame_header) return 0;
            frame.seq = &seq;
            qwimage_bits_init(&reader, payload, (size_t)payload_size);
            if (seq.reduced_still_picture_header) {
                if (!av1_parse_frame_header_reduced(&reader, &seq, &frame))
                    return 0;
            } else {
                if (!av1_parse_frame_header_nonreduced(&reader, &seq,
                                                       &frame))
                    return 0;
            }
            header_bytes = (qwimage_bits_position(&reader) + 7u) / 8u;
            if (getenv("AV1HB"))
                fprintf(stderr, "AV1HB bits=%zu bytes=%zu payload=%zu\n",
                        qwimage_bits_position(&reader), header_bytes,
                        (size_t)payload_size);
#ifdef QWAV1_TRACE
            fprintf(stderr, "av1h: obu frame header bits=%zu bytes=%zu of %zu\n",
                    qwimage_bits_position(&reader), header_bytes,
                    (size_t)payload_size);
#endif
            if (header_bytes > (size_t)payload_size) return 0;
            if (!av1_split_tiles(payload + header_bytes,
                                 (size_t)payload_size - header_bytes, &frame,
                                 &frame)) {
                return 0;
            }
            have_frame = 1;
        } else if (type == QWAV1_OBU_FRAME_HEADER) {
            QwBitReader reader;
            if (!have_seq || have_frame || have_frame_header) return 0;
            frame.seq = &seq;
            qwimage_bits_init(&reader, payload, (size_t)payload_size);
            if (!av1_parse_frame_header_reduced(&reader, &seq, &frame))
                return 0;
            have_frame_header = 1;
        } else if (type == QWAV1_OBU_TILE_GROUP) {
            if (!have_frame_header || have_frame) return 0;
            if (!av1_split_tiles(payload, (size_t)payload_size, &frame,
                                 &frame)) {
                return 0;
            }
            have_frame = 1;
        }
        position += (size_t)payload_size;
        if (has_size == 0) break;
    }
    if (!have_seq || !have_frame) return 0;
    *out_seq = seq;
    *out_frame = frame;
    out_frame->seq = out_seq;
    return 1;
}
