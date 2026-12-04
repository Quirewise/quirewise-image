/* HEVC (H.265) intra decoder, work in progress.
 *
 * Currently implemented: RBSP extraction (emulation prevention removal),
 * a big-endian bit reader, and SPS parsing (profile/tier/level, picture
 * size, conformance window, bit depths, chroma format). Slice decoding is
 * not implemented yet.
 */
#ifndef QWIMAGE_FORMATS_IMAGE_HEVC_DECODER_H
#define QWIMAGE_FORMATS_IMAGE_HEVC_DECODER_H

#include <stddef.h>
#include <stdint.h>

#define QWHEVC_MAX_SPS_SIZE 256

typedef struct QwHevcBitReader {
    const uint8_t *data;
    size_t size;     /* in bytes */
    size_t bit_pos;  /* absolute bit position */
    int error;
} QwHevcBitReader;

typedef struct QwHevcSps {
    uint32_t sps_id;
    uint32_t pic_width;
    uint32_t pic_height;
    uint32_t width;
    uint32_t height;
    uint32_t chroma_format_idc; /* 0 mono, 1 4:2:0, 2 4:2:2, 3 4:4:4 */
    uint32_t bit_depth_luma;
    uint32_t bit_depth_chroma;
    uint32_t log2_max_poc_lsb;
    uint32_t max_sub_layers;
    uint32_t profile_space;
    uint32_t profile_idc;
    uint32_t level_idc;
    int general_tier_flag;
    uint32_t conformance_window[4];
    int has_conformance_window;
    uint32_t log2_min_cb_size;
    uint32_t log2_ctb_size;
    uint32_t log2_min_tb_size;
    uint32_t log2_max_tb_size;
    uint32_t max_transform_hierarchy_depth_inter;
    uint32_t max_transform_hierarchy_depth_intra;
    int amp_enabled;
    int sao_enabled;
    int pcm_enabled;
    uint32_t log2_min_ipcm_cb_size;
    uint32_t log2_max_ipcm_cb_size;
    int temporal_mvp_enabled;
    int strong_intra_smoothing_enabled;
} QwHevcSps;

typedef struct QwHevcPps {
    uint32_t pps_id;
    uint32_t sps_id;
    int dependent_slice_segments_enabled;
    int output_flag_present;
    uint32_t num_extra_slice_header_bits;
    int sign_data_hiding_enabled;
    int cabac_init_present;
    int init_qp;
    int constrained_intra_pred;
    int transform_skip_enabled;
    uint32_t log2_max_transform_skip_size;
    int cu_qp_delta_enabled;
    uint32_t diff_cu_qp_delta_depth;
    uint32_t log2_min_cu_qp_delta_size;
    int cb_qp_offset;
    int cr_qp_offset;
    int slice_chroma_qp_offsets_present;
    int weighted_pred;
    int weighted_bipred;
    int transquant_bypass_enabled;
    int tiles_enabled;
    int entropy_coding_sync_enabled;
    uint32_t num_tile_columns;
    uint32_t num_tile_rows;
    int loop_filter_across_tiles_enabled;
    int loop_filter_across_slices_enabled;
    int deblocking_filter_control_present;
    int deblocking_filter_override_enabled;
    int deblocking_filter_disabled;
    int beta_offset_div2;
    int tc_offset_div2;
    int slice_cb_qp_offset;
    int slice_cr_qp_offset;
    int lists_modification_present;
    uint32_t log2_parallel_merge_level;
    int slice_segment_header_extension_present;
} QwHevcPps;

typedef struct QwHevcSliceHeader {
    int first_slice_segment_in_pic;
    int dependent_slice_segment;
    uint32_t pps_id;
    uint32_t slice_type; /* 0 B, 1 P, 2 I */
    int sao_luma;
    int sao_chroma;
    int slice_qp_delta;
    int deblocking_filter_override;
    int deblocking_filter_disabled;
    int beta_offset_div2;
    int tc_offset_div2;
    int slice_cb_qp_offset;
    int slice_cr_qp_offset;
    uint32_t num_entry_point_offsets;
    uint32_t offset_len;
    uint32_t entry_offset[256];
    size_t header_bits;
} QwHevcSliceHeader;

/* Copies an Annex-B / length-prefixed NAL payload into RBSP form by removing
 * emulation-prevention bytes (00 00 03 -> 00 00). Returns the RBSP size. */
size_t qwhevc_nal_to_rbsp(const uint8_t *nal, size_t nal_size,
                          uint8_t *rbsp, size_t rbsp_capacity);

void qwhevc_reader_init(QwHevcBitReader *br, const uint8_t *data, size_t size);
uint32_t qwhevc_read_bits(QwHevcBitReader *br, unsigned n);
uint32_t qwhevc_read_ue(QwHevcBitReader *br);
int32_t qwhevc_read_se(QwHevcBitReader *br);
size_t qwhevc_bits_read(const QwHevcBitReader *br);

/* Parses an SPS RBSP (after the 2-byte NAL header has been removed). */
int qwhevc_parse_sps(const uint8_t *rbsp, size_t rbsp_size, QwHevcSps *sps);

/* Parses a PPS RBSP (after the 2-byte NAL header has been removed). */
int qwhevc_parse_pps(const uint8_t *rbsp, size_t rbsp_size, QwHevcPps *pps);

/* Parses the first slice segment header (IDR/intra first slice). */
int qwhevc_parse_slice_header(const uint8_t *rbsp, size_t rbsp_size,
                              unsigned nal_type, const QwHevcSps *sps,
                              const QwHevcPps *pps, QwHevcSliceHeader *sh);

#endif
