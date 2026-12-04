#include "hevc_decoder.h"

#include <string.h>

size_t qwhevc_nal_to_rbsp(const uint8_t *nal, size_t nal_size,
                          uint8_t *rbsp, size_t rbsp_capacity)
{
    size_t i;
    size_t out = 0;
    if (!nal || !rbsp) return 0;
    for (i = 0; i < nal_size && out < rbsp_capacity; ++i) {
        if (i + 2 < nal_size && nal[i] == 0 && nal[i + 1] == 0 &&
            nal[i + 2] == 3) {
            rbsp[out++] = 0;
            rbsp[out++] = 0;
            i += 2;
        } else {
            rbsp[out++] = nal[i];
        }
    }
    return out;
}

void qwhevc_reader_init(QwHevcBitReader *br, const uint8_t *data, size_t size)
{
    memset(br, 0, sizeof(*br));
    br->data = data;
    br->size = data ? size : 0;
}

uint32_t qwhevc_read_bits(QwHevcBitReader *br, unsigned n)
{
    uint32_t value = 0;
    unsigned left = n;
    if (!br) return 0;
    if (n == 0) return 0;
    if (n > 32) {
        br->error = 1;
        return 0;
    }
    while (left-- > 0) {
        size_t byte;
        unsigned bit;
        if (br->bit_pos >= br->size * 8) {
            br->error = 1;
            return value << (left + 1);
        }
        byte = br->bit_pos >> 3;
        bit = 7u - (unsigned)(br->bit_pos & 7u);
        value = (value << 1) | ((br->data[byte] >> bit) & 1u);
        br->bit_pos++;
    }
    return value;
}

uint32_t qwhevc_read_ue(QwHevcBitReader *br)
{
    unsigned zeros = 0;
    uint32_t value;
    if (!br) return 0;
    while (!br->error && qwhevc_read_bits(br, 1) == 0) {
        zeros++;
        if (zeros > 31) {
            br->error = 1;
            return 0;
        }
    }
    value = qwhevc_read_bits(br, zeros);
    return ((uint32_t)1 << zeros) - 1 + value;
}

int32_t qwhevc_read_se(QwHevcBitReader *br)
{
    uint32_t v = qwhevc_read_ue(br);
    return (v & 1u) ? (int32_t)((v + 1) >> 1) : -(int32_t)(v >> 1);
}

size_t qwhevc_bits_read(const QwHevcBitReader *br)
{
    return br ? br->bit_pos : 0;
}

static void hevc_profile_tier_level(QwHevcBitReader *br,
                                    unsigned max_sub_layers_minus1,
                                    QwHevcSps *sps)
{
    unsigned i;
    sps->profile_space = qwhevc_read_bits(br, 2);
    sps->general_tier_flag = (int)qwhevc_read_bits(br, 1);
    sps->profile_idc = qwhevc_read_bits(br, 5);
    (void)qwhevc_read_bits(br, 32);
    (void)qwhevc_read_bits(br, 4);
    (void)qwhevc_read_bits(br, 32);
    (void)qwhevc_read_bits(br, 11);
    (void)qwhevc_read_bits(br, 1);
    sps->level_idc = qwhevc_read_bits(br, 8);
    if (max_sub_layers_minus1 > 0) {
        unsigned present[8] = { 0 };
        for (i = 0; i < max_sub_layers_minus1; ++i) {
            present[i] = qwhevc_read_bits(br, 1);
            present[i] |= qwhevc_read_bits(br, 1) << 1;
        }
        for (i = max_sub_layers_minus1; i < 8; ++i)
            (void)qwhevc_read_bits(br, 2);
        for (i = 0; i < max_sub_layers_minus1; ++i) {
            if (present[i] & 1u) {
                (void)qwhevc_read_bits(br, 2 + 1 + 5);
                (void)qwhevc_read_bits(br, 32);
                (void)qwhevc_read_bits(br, 4);
                (void)qwhevc_read_bits(br, 32);
                (void)qwhevc_read_bits(br, 11);
                (void)qwhevc_read_bits(br, 1);
            }
            if (present[i] & 2u) (void)qwhevc_read_bits(br, 8);
        }
    }
}

static int hevc_skip_scaling_list(QwHevcBitReader *br)
{
    /* Not needed for header sizing; unsupported streams fail cleanly. */
    (void)br;
    return 0;
}

int qwhevc_parse_sps(const uint8_t *rbsp, size_t rbsp_size, QwHevcSps *sps)
{
    QwHevcBitReader br;
    uint32_t max_sub_layers_minus1;
    uint32_t chroma;
    uint32_t width;
    uint32_t height;
    if (!rbsp || !sps) return 0;
    memset(sps, 0, sizeof(*sps));
    qwhevc_reader_init(&br, rbsp, rbsp_size);
    (void)qwhevc_read_bits(&br, 4);
    max_sub_layers_minus1 = qwhevc_read_bits(&br, 3);
    (void)qwhevc_read_bits(&br, 1);
    sps->max_sub_layers = max_sub_layers_minus1 + 1;
    hevc_profile_tier_level(&br, max_sub_layers_minus1, sps);
    sps->sps_id = qwhevc_read_ue(&br);
    chroma = qwhevc_read_ue(&br);
    if (chroma > 3) return 0;
    if (chroma == 3) (void)qwhevc_read_bits(&br, 1);
    sps->chroma_format_idc = chroma;
    width = qwhevc_read_ue(&br);
    height = qwhevc_read_ue(&br);
    if (qwhevc_read_bits(&br, 1)) {
        sps->has_conformance_window = 1;
        sps->conformance_window[0] = qwhevc_read_ue(&br);
        sps->conformance_window[1] = qwhevc_read_ue(&br);
        sps->conformance_window[2] = qwhevc_read_ue(&br);
        sps->conformance_window[3] = qwhevc_read_ue(&br);
    }
    sps->bit_depth_luma = qwhevc_read_ue(&br) + 8;
    sps->bit_depth_chroma = qwhevc_read_ue(&br) + 8;
    sps->log2_max_poc_lsb = qwhevc_read_ue(&br) + 4;
    {
        uint32_t order_info_present = qwhevc_read_bits(&br, 1);
        uint32_t i;
        for (i = order_info_present ? 0 : max_sub_layers_minus1;
             i <= max_sub_layers_minus1 && i < 8; ++i) {
            (void)qwhevc_read_ue(&br);
            (void)qwhevc_read_ue(&br);
            (void)qwhevc_read_ue(&br);
        }
    }
    sps->log2_min_cb_size = qwhevc_read_ue(&br) + 3;
    sps->log2_ctb_size = sps->log2_min_cb_size +
                         qwhevc_read_ue(&br);
    sps->log2_min_tb_size = qwhevc_read_ue(&br) + 2;
    sps->log2_max_tb_size = sps->log2_min_tb_size +
                            qwhevc_read_ue(&br);
    sps->max_transform_hierarchy_depth_inter = qwhevc_read_ue(&br);
    sps->max_transform_hierarchy_depth_intra = qwhevc_read_ue(&br);
    if (qwhevc_read_bits(&br, 1)) { /* scaling_list_enabled */
        if (qwhevc_read_bits(&br, 1)) return 0; /* scaling list data */
    }
    sps->amp_enabled = (int)qwhevc_read_bits(&br, 1);
    sps->sao_enabled = (int)qwhevc_read_bits(&br, 1);
    sps->pcm_enabled = (int)qwhevc_read_bits(&br, 1);
    if (sps->pcm_enabled) {
        (void)qwhevc_read_bits(&br, 4);
        (void)qwhevc_read_bits(&br, 4);
        sps->log2_min_ipcm_cb_size = qwhevc_read_ue(&br) + 3;
        sps->log2_max_ipcm_cb_size = qwhevc_read_ue(&br) + 3;
        (void)qwhevc_read_bits(&br, 1);
    }
    {
        uint32_t num_sets = qwhevc_read_ue(&br);
        uint32_t i;
        if (num_sets > 64) return 0;
        for (i = 0; i < num_sets; ++i) {
            int inter = 0;
            if (i != 0) inter = (int)qwhevc_read_bits(&br, 1);
            if (inter) return 0; /* inter RPS prediction unsupported */
            {
                uint32_t neg = qwhevc_read_ue(&br);
                uint32_t pos = qwhevc_read_ue(&br);
                uint32_t k;
                if (neg > 16 || pos > 16) return 0;
                for (k = 0; k < neg; ++k) {
                    (void)qwhevc_read_ue(&br);
                    (void)qwhevc_read_bits(&br, 1);
                }
                for (k = 0; k < pos; ++k) {
                    (void)qwhevc_read_ue(&br);
                    (void)qwhevc_read_bits(&br, 1);
                }
            }
        }
    }
    if (qwhevc_read_bits(&br, 1)) { /* long_term_ref_pics_present */
        uint32_t num = qwhevc_read_ue(&br);
        uint32_t i;
        if (num > 32) return 0;
        for (i = 0; i < num; ++i) {
            (void)qwhevc_read_bits(&br, sps->log2_max_poc_lsb);
            (void)qwhevc_read_bits(&br, 1);
        }
    }
    sps->temporal_mvp_enabled = (int)qwhevc_read_bits(&br, 1);
    sps->strong_intra_smoothing_enabled = (int)qwhevc_read_bits(&br, 1);
    if (br.error) return 0;
    {
        uint32_t sub_width = (chroma == 1 || chroma == 2) ? 2u : 1u;
        uint32_t sub_height = (chroma == 1) ? 2u : 1u;
        uint32_t crop_x = sps->has_conformance_window
                              ? (sps->conformance_window[0] +
                                 sps->conformance_window[1]) * sub_width
                              : 0;
        uint32_t crop_y = sps->has_conformance_window
                              ? (sps->conformance_window[2] +
                                 sps->conformance_window[3]) * sub_height
                              : 0;
        sps->pic_width = width;
        sps->pic_height = height;
        sps->width = width > crop_x ? width - crop_x : width;
        sps->height = height > crop_y ? height - crop_y : height;
    }
    return !br.error;
}

int qwhevc_parse_pps(const uint8_t *rbsp, size_t rbsp_size, QwHevcPps *pps)
{
    QwHevcBitReader br;
    if (!rbsp || !pps) return 0;
    memset(pps, 0, sizeof(*pps));
    qwhevc_reader_init(&br, rbsp, rbsp_size);
    pps->pps_id = qwhevc_read_ue(&br);
    pps->sps_id = qwhevc_read_ue(&br);
    pps->dependent_slice_segments_enabled = (int)qwhevc_read_bits(&br, 1);
    pps->output_flag_present = (int)qwhevc_read_bits(&br, 1);
    pps->num_extra_slice_header_bits = qwhevc_read_bits(&br, 3);
    pps->sign_data_hiding_enabled = (int)qwhevc_read_bits(&br, 1);
    pps->cabac_init_present = (int)qwhevc_read_bits(&br, 1);
    (void)qwhevc_read_ue(&br);
    (void)qwhevc_read_ue(&br);
    pps->init_qp = 26 + qwhevc_read_se(&br);
    pps->constrained_intra_pred = (int)qwhevc_read_bits(&br, 1);
    pps->transform_skip_enabled = (int)qwhevc_read_bits(&br, 1);
    if (pps->transform_skip_enabled)
        pps->log2_max_transform_skip_size = qwhevc_read_ue(&br) + 2;
    pps->cu_qp_delta_enabled = (int)qwhevc_read_bits(&br, 1);
    if (pps->cu_qp_delta_enabled)
        pps->diff_cu_qp_delta_depth = qwhevc_read_ue(&br);
    pps->cb_qp_offset = qwhevc_read_se(&br);
    pps->cr_qp_offset = qwhevc_read_se(&br);
    pps->slice_chroma_qp_offsets_present = (int)qwhevc_read_bits(&br, 1);
    pps->weighted_pred = (int)qwhevc_read_bits(&br, 1);
    pps->weighted_bipred = (int)qwhevc_read_bits(&br, 1);
    pps->transquant_bypass_enabled = (int)qwhevc_read_bits(&br, 1);
    pps->tiles_enabled = (int)qwhevc_read_bits(&br, 1);
    pps->entropy_coding_sync_enabled = (int)qwhevc_read_bits(&br, 1);
    pps->num_tile_columns = 1;
    pps->num_tile_rows = 1;
    if (pps->tiles_enabled) {
        uint32_t cols = qwhevc_read_ue(&br) + 1;
        uint32_t rows = qwhevc_read_ue(&br) + 1;
        int uniform = (int)qwhevc_read_bits(&br, 1);
        pps->num_tile_columns = cols;
        pps->num_tile_rows = rows;
        if (cols > 64 || rows > 64) return 0;
        if (!uniform) {
            uint32_t k;
            for (k = 0; k + 1 < cols; ++k) (void)qwhevc_read_ue(&br);
            for (k = 0; k + 1 < rows; ++k) (void)qwhevc_read_ue(&br);
        }
        pps->loop_filter_across_tiles_enabled = (int)qwhevc_read_bits(&br, 1);
    } else {
        pps->loop_filter_across_tiles_enabled = 1;
    }
    pps->loop_filter_across_slices_enabled = (int)qwhevc_read_bits(&br, 1);
    pps->deblocking_filter_control_present = (int)qwhevc_read_bits(&br, 1);
    if (pps->deblocking_filter_control_present) {
        pps->deblocking_filter_override_enabled = (int)qwhevc_read_bits(&br, 1);
        pps->deblocking_filter_disabled = (int)qwhevc_read_bits(&br, 1);
        if (!pps->deblocking_filter_disabled) {
            pps->beta_offset_div2 = qwhevc_read_se(&br);
            pps->tc_offset_div2 = qwhevc_read_se(&br);
        }
    }
    if (qwhevc_read_bits(&br, 1)) { /* pps_scaling_list_data_present */
        if (!hevc_skip_scaling_list(&br)) return 0;
    }
    pps->lists_modification_present = (int)qwhevc_read_bits(&br, 1);
    pps->log2_parallel_merge_level = qwhevc_read_ue(&br) + 2;
    pps->slice_segment_header_extension_present = (int)qwhevc_read_bits(&br, 1);
    if (qwhevc_read_bits(&br, 1)) return 0; /* pps_extension_present */
    return !br.error;
}

int qwhevc_parse_slice_header(const uint8_t *rbsp, size_t rbsp_size,
                              unsigned nal_type, const QwHevcSps *sps,
                              const QwHevcPps *pps, QwHevcSliceHeader *sh)
{
    QwHevcBitReader br;
    if (!rbsp || !sps || !pps || !sh) return 0;
    memset(sh, 0, sizeof(*sh));
    qwhevc_reader_init(&br, rbsp, rbsp_size);
    sh->first_slice_segment_in_pic = (int)qwhevc_read_bits(&br, 1);
    if (nal_type >= 16 && nal_type <= 23) /* IRAP: no_output_of_prior_pics */
        (void)qwhevc_read_bits(&br, 1);
    sh->pps_id = qwhevc_read_ue(&br);
    if (!sh->first_slice_segment_in_pic) return 0; /* only first slice here */
    if (pps->dependent_slice_segments_enabled)
        sh->dependent_slice_segment = (int)qwhevc_read_bits(&br, 1);
    if (sh->dependent_slice_segment) return 0;
    {
        uint32_t i;
        for (i = 0; i < pps->num_extra_slice_header_bits; ++i)
            (void)qwhevc_read_bits(&br, 1);
    }
    sh->slice_type = qwhevc_read_ue(&br);
    if (sh->slice_type > 2) return 0;
    if (pps->output_flag_present) (void)qwhevc_read_bits(&br, 1);
    if (sps->chroma_format_idc == 3) (void)qwhevc_read_bits(&br, 2);
    if (nal_type != 19 && nal_type != 20) {
        /* Non-IDR: POC + RPS parsing not implemented yet. */
        return 0;
    }
    if (sps->temporal_mvp_enabled) {
        /* Only present for non-IDR; nothing to read for IDR. */
    }
    if (sps->sao_enabled) {
        sh->sao_luma = (int)qwhevc_read_bits(&br, 1);
        if (sps->chroma_format_idc != 0)
            sh->sao_chroma = (int)qwhevc_read_bits(&br, 1);
    }
    if (sh->slice_type != 2) return 0; /* only I slices for now */
    sh->slice_qp_delta = qwhevc_read_se(&br);
    if (pps->slice_chroma_qp_offsets_present && sps->chroma_format_idc != 0) {
        sh->slice_cb_qp_offset = (int)qwhevc_read_se(&br);
        sh->slice_cr_qp_offset = (int)qwhevc_read_se(&br);
    }
    if (pps->deblocking_filter_control_present) {
        sh->deblocking_filter_override = (int)qwhevc_read_bits(&br, 1);
        if (sh->deblocking_filter_override) {
            sh->deblocking_filter_disabled = (int)qwhevc_read_bits(&br, 1);
            if (!sh->deblocking_filter_disabled) {
                sh->beta_offset_div2 = qwhevc_read_se(&br);
                sh->tc_offset_div2 = qwhevc_read_se(&br);
            }
        }
    }
    if (pps->loop_filter_across_slices_enabled &&
        (sh->sao_luma || sh->sao_chroma || sh->slice_type != 2))
        (void)qwhevc_read_bits(&br, 1);
    if (pps->tiles_enabled || pps->entropy_coding_sync_enabled) {
        sh->num_entry_point_offsets = qwhevc_read_ue(&br);
        if (sh->num_entry_point_offsets > 0) {
            uint32_t offset_len = qwhevc_read_ue(&br) + 1;
            uint32_t i;
            if (sh->num_entry_point_offsets > 256) return 0;
            sh->offset_len = offset_len;
            for (i = 0; i < sh->num_entry_point_offsets; ++i)
                sh->entry_offset[i] = qwhevc_read_bits(&br, offset_len) + 1;
        }
    }
    if (pps->slice_segment_header_extension_present) {
        uint32_t len = qwhevc_read_ue(&br);
        uint32_t i;
        if (len > 256) return 0;
        for (i = 0; i < len; ++i) (void)qwhevc_read_bits(&br, 1);
    }
    /* byte_alignment(): a single 1 bit then zero bits to byte boundary. */
    (void)qwhevc_read_bits(&br, 1);
    while (br.bit_pos % 8 != 0) (void)qwhevc_read_bits(&br, 1);
    sh->header_bits = qwhevc_bits_read(&br);
    return !br.error;
}
