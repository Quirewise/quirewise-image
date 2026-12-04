#include "image_internal.h"

#include "jxl_ans.h"
#include "jxl_decoder.h"
#include "jxl_histograms.h"
#include "jxl_modular.h"

#include "quirewise/base/status.h"

#include "../../core/byte_utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct QwJxlBox {
    const uint8_t *data;
    size_t payload_size;
    size_t next;
    uint32_t type;
} QwJxlBox;

static uint32_t jxl_fourcc(const char value[4])
{
    return ((uint32_t)(uint8_t)value[0] << 24) |
           ((uint32_t)(uint8_t)value[1] << 16) |
           ((uint32_t)(uint8_t)value[2] << 8) |
           (uint32_t)(uint8_t)value[3];
}

static int jxl_read_box(const uint8_t *bytes,
                        size_t size,
                        size_t position,
                        QwJxlBox *box)
{
    uint64_t box_size;
    size_t header_size = 8u;
    if (!bytes || !box || position > size || size - position < 8u)
        return 0;
    box_size = qwimage_read_u32_be(bytes + position);
    box->type = qwimage_read_u32_be(bytes + position + 4u);
    if (box_size == 1u) {
        if (size - position < 16u) return 0;
        box_size = qwimage_read_u64_be(bytes + position + 8u);
        header_size = 16u;
    } else if (box_size == 0u) {
        box_size = (uint64_t)(size - position);
    }
    if (box->type == jxl_fourcc("uuid")) {
        if (header_size > SIZE_MAX - 16u) return 0;
        header_size += 16u;
    }
    if (box_size < header_size || box_size > (uint64_t)(size - position) ||
        box_size > SIZE_MAX) {
        return 0;
    }
    box->data = bytes + position + header_size;
    box->payload_size = (size_t)box_size - header_size;
    box->next = position + (size_t)box_size;
    return 1;
}

static int jxl_parse_container(const uint8_t *bytes, size_t size)
{
    static const uint8_t signature[12] = {
        0x00u, 0x00u, 0x00u, 0x0cu, 'J', 'X', 'L', ' ',
        0x0du, 0x0au, 0x87u, 0x0au
    };
    uint32_t next_partial_index = 0u;
    size_t position = 32u;
    int has_codestream = 0;
    int has_jxlc = 0;
    int has_jxlp = 0;
    int last_partial_seen = 0;

    if (size < 32u || memcmp(bytes, signature, sizeof(signature)) != 0)
        return 0;
    if (qwimage_read_u32_be(bytes + 12u) != 20u ||
        qwimage_read_u32_be(bytes + 16u) != jxl_fourcc("ftyp") ||
        memcmp(bytes + 20u, "jxl ", 4u) != 0 ||
        memcmp(bytes + 28u, "jxl ", 4u) != 0) {
        return 0;
    }

    while (position < size) {
        QwJxlBox box;
        if (!jxl_read_box(bytes, size, position, &box)) return 0;
        if (box.type == jxl_fourcc("JXL ") ||
            box.type == jxl_fourcc("ftyp")) {
            return 0;
        } else if (box.type == jxl_fourcc("jxlc")) {
            if (has_codestream || box.payload_size < 2u ||
                box.data[0] != 0xffu || box.data[1] != 0x0au) {
                return 0;
            }
            has_codestream = 1;
            has_jxlc = 1;
        } else if (box.type == jxl_fourcc("jxlp")) {
            uint32_t sequence;
            uint32_t index;
            int is_last;
            if (has_jxlc || box.payload_size < 5u || last_partial_seen)
                return 0;
            sequence = qwimage_read_u32_be(box.data);
            index = sequence & 0x7fffffffu;
            is_last = (sequence & 0x80000000u) != 0u;
            if (index != next_partial_index) return 0;
            if (index == 0u &&
                (box.payload_size < 6u || box.data[4] != 0xffu ||
                 box.data[5] != 0x0au)) {
                return 0;
            }
            if (next_partial_index == 0x7fffffffu && !is_last) return 0;
            ++next_partial_index;
            has_codestream = 1;
            has_jxlp = 1;
            last_partial_seen = is_last;
        }
        position = box.next;
    }
    if (position != size || !has_codestream || (has_jxlc && has_jxlp) ||
        (has_jxlp && !last_partial_seen)) {
        return 0;
    }
    return 1;
}

int qwimage_jxl_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    if (!bytes || size < 2u) return 0;
    if (bytes[0] == 0xffu && bytes[1] == 0x0au) return 1;
    return jxl_parse_container(bytes, size);
}

static const QwJxlU32Dist jxl_toc_dist[4] = {
    QWJXL_U32_BITS(10), QWJXL_U32_BITSOFF(14, 1024),
    QWJXL_U32_BITSOFF(22, 17408), QWJXL_U32_BITSOFF(30, 4211712)
};

static int jxl_unsupported_page(QwBasePageImage *out_page)
{
    if (out_page) memset(out_page, 0, sizeof(*out_page));
    return QW_STATUS_ERR_UNSUPPORTED;
}

/* Decodes a single-group lossless modular frame into RGB24 (or gray). */
int qwimage_jxl_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    QwJxlBitReader br;
    QwJxlSize image_size;
    QwJxlImageMetadata md;
    QwJxlFrameHeader fh;
    QwJxlTree tree;
    QwJxlCode code;
    QwJxlGroupHeader gh;
    QwJxlAnsDecoder ans;
    int32_t *channels[4];
    int num_channels = 3;
    int bit_depth = 8;
    int w, h, c, i;
    uint32_t toc_size;
    unsigned dc_default, has_tree;
    uint8_t *rgb = NULL;
    int ok = 0;

    if (!data || !size || !out_page) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_page, 0, sizeof(*out_page));
    memset(&tree, 0, sizeof(tree));
    memset(&code, 0, sizeof(code));
    memset(&gh, 0, sizeof(gh));
    for (i = 0; i < 4; ++i) channels[i] = NULL;
    qwjxl_reader_init(&br, (const uint8_t *)data, size);
    if (!qwjxl_read_signature(&br)) {
        if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG signature failed\n");
        return jxl_unsupported_page(out_page);
    }
    if (!qwjxl_read_size(&br, &image_size)) {
        if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG size failed pos=%zu\n",
                                     qwjxl_bits_read(&br));
        return jxl_unsupported_page(out_page);
    }
    if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG size w=%u h=%u pos=%zu\n",
                                 image_size.xsize, image_size.ysize,
                                 qwjxl_bits_read(&br));
    if (!qwjxl_read_image_metadata(&br, &md)) {
        if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG metadata failed pos=%zu\n",
                                     qwjxl_bits_read(&br));
        return jxl_unsupported_page(out_page);
    }
    if (getenv("JXLDBG"))
        fprintf(stderr, "JXLDBG meta depth=%d fp=%d ec=%d cs=%d xyb=%d\n",
                md.bit_depth, md.floating_point, md.extra_channels,
                md.color_space, md.xyb_encoded);
    if (md.floating_point || md.bit_depth < 8 || md.bit_depth > 16)
        return jxl_unsupported_page(out_page);
    if (md.xyb_encoded || md.color_space == 2)
        return jxl_unsupported_page(out_page);
    if (!qwjxl_read_frame_header(&br, &md, &fh)) {
        if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG frame header failed\n");
        return jxl_unsupported_page(out_page);
    }
    if (getenv("JXLDBG"))
        fprintf(stderr, "JXLDBG depth=%d fp=%d ec=%d modular=%d ft=%d up=%u ct=%d\n",
                md.bit_depth, md.floating_point, md.extra_channels, fh.modular,
                fh.frame_type, (unsigned)fh.upsampling, fh.color_transform);
    if (getenv("JXLDBG"))
        fprintf(stderr, "JXLDBG fh end pos=%zu\n", qwjxl_bits_read(&br));
    if (!fh.modular || fh.frame_type != 0 || fh.upsampling != 1)
        return jxl_unsupported_page(out_page);
    if (fh.color_transform == 2 || fh.color_transform == 1)
        return jxl_unsupported_page(out_page);
    num_channels = (md.color_space == 1) ? 1 : 3;
    bit_depth = md.bit_depth;
    w = (int)image_size.xsize;
    h = (int)image_size.ysize;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096)
        return jxl_unsupported_page(out_page);

    (void)qwjxl_read_bits(&br, 1); /* TOC permutation flag */
    qwjxl_align_byte(&br);
    toc_size = qwjxl_read_u32(&br, jxl_toc_dist);
    qwjxl_align_byte(&br);
    if ((size_t)toc_size > size) return jxl_unsupported_page(out_page);

    dc_default = qwjxl_read_bits(&br, 1);
    if (dc_default != 1) return jxl_unsupported_page(out_page);
    has_tree = qwjxl_read_bits(&br, 1);
    if (getenv("JXLDBG"))
        fprintf(stderr, "JXLDBG dc=%u has_tree=%u pos=%zu\n", dc_default,
                has_tree, qwjxl_bits_read(&br));
    if (has_tree != 1) return jxl_unsupported_page(out_page);
    if (!qwjxl_decode_histograms(&br, 6, &code, 0)) {
        qwjxl_code_free(&code);
        return jxl_unsupported_page(out_page);
    }
    if (!qwjxl_decode_tree(&br, &code, &tree)) {
        if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG tree failed pos=%zu\n",
                                     qwjxl_bits_read(&br));
        qwjxl_code_free(&code);
        return jxl_unsupported_page(out_page);
    }
    if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG tree ok nodes=%d pos=%zu\n",
                                  tree.count, qwjxl_bits_read(&br));
    qwjxl_code_free(&code);
    {
        QwJxlCode gcode;
        int nctx = (tree.count + 1) / 2;
        memset(&gcode, 0, sizeof(gcode));
        if (!qwjxl_decode_histograms(&br, nctx, &gcode, 0)) {
            qwjxl_code_free(&gcode);
            qwjxl_tree_free(&tree);
            return jxl_unsupported_page(out_page);
        }
        if (getenv("JXLDBG"))
            fprintf(stderr, "JXLDBG hist ok n=%d pos=%zu\n",
                    gcode.num_histograms, qwjxl_bits_read(&br));
        if (!qwjxl_read_group_header(&br, &gh)) {
            if (getenv("JXLDBG")) fprintf(stderr, "JXLDBG group header failed\n");
            qwjxl_code_free(&gcode);
            qwjxl_tree_free(&tree);
            return jxl_unsupported_page(out_page);
        }
        if (getenv("JXLDBG"))
            fprintf(stderr, "JXLDBG group use_global=%d ntr=%u pos=%zu\n",
                    gh.use_global_tree, (unsigned)gh.num_transforms,
                    qwjxl_bits_read(&br));
        if (gh.use_global_tree != 1) {
            qwjxl_group_header_free(&gh);
            qwjxl_code_free(&gcode);
            qwjxl_tree_free(&tree);
            return jxl_unsupported_page(out_page);
        }
        for (i = 0; i < (int)gh.num_transforms; ++i) {
            if (gh.transforms[i].id != 0 || gh.transforms[i].begin_c != 0) {
                qwjxl_group_header_free(&gh);
                qwjxl_code_free(&gcode);
                qwjxl_tree_free(&tree);
                return jxl_unsupported_page(out_page);
            }
        }
        for (c = 0; c < num_channels; ++c) {
            channels[c] = (int32_t *)calloc((size_t)w * (size_t)h, 4);
            if (!channels[c]) break;
        }
        if (c == num_channels) {
            qwjxl_ans_init(&ans, &br);
            ok = 1;
            for (c = 0; c < num_channels; ++c) {
                if (!qwjxl_decode_channel(&br, &ans, &gcode, &tree, c, w, h,
                                          channels[c])) {
                    ok = 0;
                    break;
                }
            }
        }
        if (ok) {
            for (i = (int)gh.num_transforms - 1; i >= 0; --i) {
                if (!qwjxl_inverse_rct(channels, num_channels, w, h,
                                       gh.transforms[i].rct_type)) {
                    ok = 0;
                    break;
                }
            }
        }
        if (ok) {
            rgb = (uint8_t *)malloc((size_t)w * (size_t)h * 3u);
            if (rgb) {
                int x, y;
                for (y = 0; y < h; ++y) {
                    for (x = 0; x < w; ++x) {
                        int k;
                        for (k = 0; k < 3; ++k) {
                            int32_t v;
                            if (num_channels == 1)
                                v = channels[0][y * w + x];
                            else
                                v = channels[k][y * w + x];
                            if (bit_depth > 8)
                                v = (int32_t)(((int64_t)v * 255 +
                                               (1 << (bit_depth - 1)) - 1) /
                                              ((1 << bit_depth) - 1));
                            if (v < 0) v = 0;
                            if (v > 255) v = 255;
                            rgb[((size_t)y * (size_t)w + (size_t)x) * 3u +
                                (size_t)k] = (uint8_t)v;
                        }
                    }
                }
            } else {
                ok = 0;
            }
        }
        qwjxl_group_header_free(&gh);
        qwjxl_code_free(&gcode);
    }
    qwjxl_tree_free(&tree);
    for (c = 0; c < 4; ++c) free(channels[c]);
    if (!ok || !rgb) {
        free(rgb);
        return jxl_unsupported_page(out_page);
    }
    if ((size_t)w * (size_t)h * 3u > QW_JXL_MAX_OUTPUT_BYTES) {
        free(rgb);
        return jxl_unsupported_page(out_page);
    }
    out_page->data = rgb;
    out_page->size = (size_t)w * (size_t)h * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = (uint32_t)w;
    out_page->height = (uint32_t)h;
    return QW_STATUS_OK;
}
