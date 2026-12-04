#ifndef QUIREWISE_IMAGE_AV1_DECODER_H
#define QUIREWISE_IMAGE_AV1_DECODER_H

/* First-party AV1 still-picture decoder (AVIF).  The implementation targets
 * the intra-only subset used by AVIF images and is built from the AV1
 * specification: OBU framing, sequence/frame headers, range-coded tile data,
 * intra prediction, inverse transforms, deblocking, CDEF and loop
 * restoration. */

#include <stddef.h>
#include <stdint.h>

#define QWAV1_MAX_TILE_COLS 64
#define QWAV1_MAX_TILE_ROWS 64
#define QWAV1_MAX_SEGMENTS 8
#define QWAV1_MAX_SEG_FEATURES 8
#define QWAV1_MAX_CDEF_STRENGTHS 8
#define QWAV1_REF_FRAMES 8
#define QWAV1_TOTAL_REFS_PER_FRAME 8
#define QWAV1_MAX_MODE_LF_DELTAS 2

typedef struct QwAv1SequenceHeader {
    int profile;
    int still_picture;
    int reduced_still_picture_header;
    int timing_info_present;
    int decoder_model_info_present;
    int display_model_info_present;
    int operating_points;
    int operating_point_idc[32];
    int seq_level_idx[32];
    int seq_tier[32];
    int num_bits_width;
    int num_bits_height;
    int max_frame_width;
    int max_frame_height;
    int frame_id_numbers_present;
    int delta_frame_id_length;
    int frame_id_length;
    int use_128x128_superblock;
    int sb_size;
    int mib_size;
    int mib_size_log2;
    int enable_filter_intra;
    int enable_intra_edge_filter;
    int enable_interintra_compound;
    int enable_masked_compound;
    int enable_warped_motion;
    int enable_dual_filter;
    int enable_order_hint;
    int enable_jnt_comp;
    int enable_ref_frame_mvs;
    int seq_force_screen_content_tools;
    int seq_force_integer_mv;
    int order_hint_bits;
    int enable_superres;
    int enable_cdef;
    int enable_restoration;
    int high_bitdepth;
    int twelve_bit;
    int bit_depth;
    int monochrome;
    int color_primaries;
    int transfer_characteristics;
    int matrix_coefficients;
    int color_range;
    int subsampling_x;
    int subsampling_y;
    int chroma_sample_position;
    int separate_uv_delta_q;
    int film_grain_params_present;
} QwAv1SequenceHeader;

typedef struct QwAv1TileLayout {
    int cols;
    int rows;
    int log2_cols;
    int log2_rows;
    int uniform_spacing;
    int min_log2;
    int min_log2_rows;
    int max_height_sb;
    int col_start_sb[QWAV1_MAX_TILE_COLS + 1];
    int row_start_sb[QWAV1_MAX_TILE_ROWS + 1];
    int context_update_tile_id;
    int tile_size_bytes;
    int sb_cols;
    int sb_rows;
} QwAv1TileLayout;

typedef struct QwAv1QuantParams {
    int base_q_idx;
    int delta_q_y_dc;
    int delta_q_u_dc;
    int delta_q_u_ac;
    int delta_q_v_dc;
    int delta_q_v_ac;
    int using_qmatrix;
    int qmatrix_y;
    int qmatrix_u;
    int qmatrix_v;
    int separate_uv_delta_q;
} QwAv1QuantParams;

typedef struct QwAv1Segmentation {
    int enabled;
    int update_map;
    int temporal_update;
    int update_data;
    int feature_enabled[QWAV1_MAX_SEGMENTS][QWAV1_MAX_SEG_FEATURES];
    int feature_data[QWAV1_MAX_SEGMENTS][QWAV1_MAX_SEG_FEATURES];
    int segid_preskip;
    int last_active_segid;
} QwAv1Segmentation;

typedef struct QwAv1FrameHeader {
    int frame_type;
    int show_frame;
    int showable_frame;
    int error_resilient_mode;
    int disable_cdf_update;
    int allow_screen_content_tools;
    int force_integer_mv;
    int allow_intrabc;
    int frame_width;      /* coded width (after superres downscale) */
    int frame_height;
    int upscaled_width;   /* width before superres downscale */
    int upscaled_height;
    int render_width;
    int render_height;
    int use_superres;
    int superres_denom;
    int refresh_frame_flags;
    QwAv1TileLayout tiles;
    QwAv1QuantParams quant;
    QwAv1Segmentation segmentation;
    int delta_q_present;
    int delta_q_res;
    int delta_lf_present;
    int delta_lf_res;
    int delta_lf_multi;
    int loop_filter_level[4];
    int loop_filter_sharpness;
    int loop_filter_delta_enabled;
    int loop_filter_delta_update;
    int loop_filter_ref_deltas[QWAV1_REF_FRAMES];
    int loop_filter_mode_deltas[QWAV1_MAX_MODE_LF_DELTAS];
    int cdef_damping;
    int cdef_bits;
    int cdef_y_strength[QWAV1_MAX_CDEF_STRENGTHS];
    int cdef_uv_strength[QWAV1_MAX_CDEF_STRENGTHS];
    int restoration_type[3];
    int restoration_unit_size[3];
    int tx_mode;
    int reference_mode;
    int reduced_tx_set_used;
    int skip_mode_flag;
    int allow_warped_motion;
    int apply_grain;
    int coded_lossless;
    int all_lossless;
    int mi_cols;
    int mi_rows;
    int tile_count;
    const uint8_t *tile_ptr[QWAV1_MAX_TILE_COLS];
    size_t tile_size[QWAV1_MAX_TILE_COLS];
    const QwAv1SequenceHeader *seq;
} QwAv1FrameHeader;

int qwimage_av1_parse_sequence_header(const uint8_t *data, size_t size,
                                      QwAv1SequenceHeader *out_seq);
int qwimage_av1_parse_frame_header(const uint8_t *data, size_t size,
                                   const QwAv1SequenceHeader *seq,
                                   QwAv1FrameHeader *out_frame);
int qwimage_av1_parse_still(const void *data, size_t size,
                            QwAv1SequenceHeader *out_seq,
                            QwAv1FrameHeader *out_frame);

#endif
