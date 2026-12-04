/* JPEG XL modular group header reading. */
#include "jxl_modular.h"
#include "jxl_histograms.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int qwjxl_read_bool(QwJxlBitReader *br)
{
    return (int)qwjxl_read_bits(br, 1);
}

uint32_t qwjxl_read_bits_field(QwJxlBitReader *br, unsigned bits)
{
    return qwjxl_read_bits(br, bits);
}

uint32_t qwjxl_read_u32(QwJxlBitReader *br, const QwJxlU32Dist enc[4])
{
    uint32_t selector = qwjxl_read_bits(br, 2);
    const QwJxlU32Dist *d = &enc[selector & 3u];
    if (d->kind == 0) return d->value;
    return qwjxl_read_bits(br, d->bits) + d->offset;
}

static int read_transform(QwJxlBitReader *br, QwJxlTransform *t)
{
    static const QwJxlU32Dist id_dist[4] = {
        QWJXL_U32_DIRECT(0), QWJXL_U32_DIRECT(1), QWJXL_U32_DIRECT(2),
        QWJXL_U32_DIRECT(3)
    };
    static const QwJxlU32Dist begin_c_dist[4] = {
        QWJXL_U32_BITS(3), QWJXL_U32_BITSOFF(6, 8), QWJXL_U32_BITSOFF(10, 72),
        QWJXL_U32_BITSOFF(13, 1096)
    };
    static const QwJxlU32Dist rct_dist[4] = {
        QWJXL_U32_DIRECT(6), QWJXL_U32_BITS(2), QWJXL_U32_BITSOFF(4, 2),
        QWJXL_U32_BITSOFF(6, 10)
    };
    static const QwJxlU32Dist num_c_dist[4] = {
        QWJXL_U32_DIRECT(1), QWJXL_U32_DIRECT(3), QWJXL_U32_DIRECT(4),
        QWJXL_U32_BITSOFF(13, 1)
    };
    static const QwJxlU32Dist nb_colors_dist[4] = {
        QWJXL_U32_BITSOFF(8, 0), QWJXL_U32_BITSOFF(10, 256),
        QWJXL_U32_BITSOFF(12, 1280), QWJXL_U32_BITSOFF(16, 5376)
    };
    static const QwJxlU32Dist nb_deltas_dist[4] = {
        QWJXL_U32_DIRECT(0), QWJXL_U32_BITSOFF(8, 1), QWJXL_U32_BITSOFF(10, 257),
        QWJXL_U32_BITSOFF(16, 1281)
    };
    static const QwJxlU32Dist squeeze_count_dist[4] = {
        QWJXL_U32_DIRECT(0), QWJXL_U32_BITSOFF(4, 1), QWJXL_U32_BITSOFF(6, 9),
        QWJXL_U32_BITSOFF(8, 41)
    };
    static const QwJxlU32Dist squeeze_begin_dist[4] = {
        QWJXL_U32_BITS(3), QWJXL_U32_BITSOFF(6, 8), QWJXL_U32_BITSOFF(10, 72),
        QWJXL_U32_BITSOFF(13, 1096)
    };
    static const QwJxlU32Dist squeeze_num_dist[4] = {
        QWJXL_U32_DIRECT(1), QWJXL_U32_DIRECT(2), QWJXL_U32_DIRECT(3),
        QWJXL_U32_BITSOFF(4, 4)
    };
    uint32_t i;

    memset(t, 0, sizeof(*t));
    t->id = qwjxl_read_u32(br, id_dist);
    if (t->id == QWJXL_TRANSFORM_INVALID) return 0;
    if (t->id == QWJXL_TRANSFORM_RCT || t->id == QWJXL_TRANSFORM_PALETTE)
        t->begin_c = qwjxl_read_u32(br, begin_c_dist);
    if (t->id == QWJXL_TRANSFORM_RCT) {
        t->rct_type = qwjxl_read_u32(br, rct_dist);
        if (t->rct_type >= 42) return 0;
    }
    if (t->id == QWJXL_TRANSFORM_PALETTE) {
        t->num_c = qwjxl_read_u32(br, num_c_dist);
        t->nb_colors = qwjxl_read_u32(br, nb_colors_dist);
        t->nb_deltas = qwjxl_read_u32(br, nb_deltas_dist);
        t->predictor = qwjxl_read_bits(br, 4);
        if (t->predictor >= 14) return 0;
    }
    if (t->id == QWJXL_TRANSFORM_SQUEEZE) {
        uint32_t count = qwjxl_read_u32(br, squeeze_count_dist);
        if (count > 64) return 0;
        t->squeezes = (QwJxlSqueeze *)calloc(count ? count : 1,
                                             sizeof(QwJxlSqueeze));
        if (!t->squeezes) return 0;
        t->num_squeezes = count;
        for (i = 0; i < count; ++i) {
            t->squeezes[i].horizontal = qwjxl_read_bool(br);
            t->squeezes[i].in_place = qwjxl_read_bool(br);
            t->squeezes[i].begin_c = qwjxl_read_u32(br, squeeze_begin_dist);
            t->squeezes[i].num_c = qwjxl_read_u32(br, squeeze_num_dist);
        }
    }
    return 1;
}

int qwjxl_read_group_header(QwJxlBitReader *br, QwJxlGroupHeader *header)
{
    static const QwJxlU32Dist num_transforms_dist[4] = {
        QWJXL_U32_DIRECT(0), QWJXL_U32_DIRECT(1), QWJXL_U32_BITSOFF(4, 2),
        QWJXL_U32_BITSOFF(8, 18)
    };
    uint32_t i;
    if (!br || !header) return 0;
    memset(header, 0, sizeof(*header));
    header->use_global_tree = qwjxl_read_bool(br);
    header->wp_all_default = qwjxl_read_bool(br);
    if (!header->wp_all_default) {
        header->p1C = qwjxl_read_bits(br, 5);
        header->p2C = qwjxl_read_bits(br, 5);
        header->p3Ca = qwjxl_read_bits(br, 5);
        header->p3Cb = qwjxl_read_bits(br, 5);
        header->p3Cc = qwjxl_read_bits(br, 5);
        header->p3Cd = qwjxl_read_bits(br, 5);
        header->p3Ce = qwjxl_read_bits(br, 5);
        for (i = 0; i < 4; ++i) header->w[i] = qwjxl_read_bits(br, 4);
    }
    header->num_transforms = qwjxl_read_u32(br, num_transforms_dist);
    if (getenv("GDBG"))
        fprintf(stderr,
                "GH use_global=%d wp=%d p1C=%u p2C=%u p3Ca=%u p3Cb=%u p3Cc=%u "
                "p3Cd=%u p3Ce=%u w=%u,%u,%u,%u ntr=%u pos=%zu\n",
                header->use_global_tree, header->wp_all_default, header->p1C,
                header->p2C, header->p3Ca, header->p3Cb, header->p3Cc,
                header->p3Cd, header->p3Ce, header->w[0], header->w[1],
                header->w[2], header->w[3], header->num_transforms,
                qwjxl_bits_read(br));
    if (header->num_transforms > 64) return 0;
    header->transforms = (QwJxlTransform *)calloc(
        header->num_transforms ? header->num_transforms : 1,
        sizeof(QwJxlTransform));
    if (!header->transforms) return 0;
    for (i = 0; i < header->num_transforms; ++i) {
        if (!read_transform(br, &header->transforms[i])) {
            qwjxl_group_header_free(header);
            return 0;
        }
    }
    return !br->error;
}

void qwjxl_group_header_free(QwJxlGroupHeader *header)
{
    uint32_t i;
    if (!header) return;
    if (header->transforms) {
        for (i = 0; i < header->num_transforms; ++i)
            free(header->transforms[i].squeezes);
        free(header->transforms);
    }
    memset(header, 0, sizeof(*header));
}

static int64_t unpack_signed(uint32_t value)
{
    return (value & 1u) ? -(int64_t)(value >> 1) - 1 : (int64_t)(value >> 1);
}

static int tree_push(QwJxlTree *tree, const QwJxlTreeNode *node)
{
    if (tree->count >= tree->capacity) {
        int cap = tree->capacity ? tree->capacity * 2 : 64;
        QwJxlTreeNode *n = (QwJxlTreeNode *)realloc(
            tree->nodes, (size_t)cap * sizeof(QwJxlTreeNode));
        if (!n) return 0;
        tree->nodes = n;
        tree->capacity = cap;
    }
    tree->nodes[tree->count++] = *node;
    return 1;
}

int qwjxl_decode_tree(QwJxlBitReader *br, const struct QwJxlCode *code,
                      QwJxlTree *tree)
{
    QwJxlAnsDecoder dec;
    int to_decode = 1;
    int leaf_id = 0;
    if (!br || !code || !tree) return 0;
    memset(tree, 0, sizeof(*tree));
    qwjxl_ans_init(&dec, br);
    while (to_decode > 0) {
        QwJxlTreeNode node;
        uint32_t prop1 = qwjxl_symbol_value(br, &dec, code, 1);
        if (getenv("TREEDBG"))
            fprintf(stderr, "TD node=%d prop1=%u state=%08x\n", tree->count,
                    prop1, dec.state);
        memset(&node, 0, sizeof(node));
        if (prop1 > 256) return 0;
        --to_decode;
        if ((int)prop1 - 1 == -1) {
            uint32_t predictor = qwjxl_symbol_value(br, &dec, code, 2);
            int64_t offset = unpack_signed(qwjxl_symbol_value(br, &dec, code, 3));
            uint32_t mul_log = qwjxl_symbol_value(br, &dec, code, 4);
            uint32_t mul_bits = qwjxl_symbol_value(br, &dec, code, 5);
            uint32_t multiplier;
            if (predictor >= 14) return 0;
            if (mul_log >= 31) return 0;
            if (mul_bits >= (1u << (31u - mul_log)) - 1u) return 0;
            multiplier = (mul_bits + 1u) << mul_log;
            node.property = -1;
            node.predictor = (int)predictor;
            node.offset = offset;
            node.multiplier = multiplier;
            node.lchild = leaf_id;
            ++leaf_id;
            if (!tree_push(tree, &node)) return 0;
            continue;
        }
        node.property = (int)prop1 - 1;
        node.splitval = unpack_signed(qwjxl_symbol_value(br, &dec, code, 0));
        node.lchild = tree->count + to_decode + 1;
        node.rchild = tree->count + to_decode + 2;
        node.multiplier = 1;
        if (!tree_push(tree, &node)) return 0;
        to_decode += 2;
        if (tree->count > QWJXL_MAX_TREE_NODES) return 0;
    }
    if (getenv("TREEDBG"))
        fprintf(stderr, "TD final state=%08x want=%08x\n", dec.state,
                QWJXL_ANS_SIGNATURE << 16);
    if (dec.state != (QWJXL_ANS_SIGNATURE << 16)) return 0;
    return !br->error;
}

void qwjxl_tree_free(QwJxlTree *tree)
{
    if (!tree) return;
    free(tree->nodes);
    tree->nodes = NULL;
    tree->count = 0;
    tree->capacity = 0;
}

static int32_t qwjxl_clamped_gradient(int32_t n, int32_t w, int32_t l)
{
    int32_t m = n < w ? n : w;
    int32_t M = n > w ? n : w;
    int32_t grad = (int32_t)((uint32_t)n + (uint32_t)w - (uint32_t)l);
    int32_t grad_clamp_m = (l < m) ? M : grad;
    return (l > M) ? m : grad_clamp_m;
}

static int32_t qwjxl_predict(int predictor, int32_t left, int32_t top,
                             int32_t toptop, int32_t topleft,
                             int32_t topright, int32_t leftleft)
{
    (void)toptop;
    switch (predictor) {
    case 0:
        return 0;
    case 1:
        return left;
    case 2:
        return top;
    case 3:
        return (int32_t)(((int64_t)left + top) / 2);
    case 4: {
        int64_t p = (int64_t)left + top - topleft;
        int64_t pa = p - left;
        int64_t pb = p - top;
        if (pa < 0) pa = -pa;
        if (pb < 0) pb = -pb;
        return pa < pb ? left : top;
    }
    case 5:
        return qwjxl_clamped_gradient(top, left, topleft);
    case 7:
        return topright;
    case 8:
        return topleft;
    case 9:
        return leftleft;
    case 10:
        return (int32_t)(((int64_t)left + top) / 2);
    case 11:
        return (int32_t)(((int64_t)left + topleft) / 2);
    case 12:
        return (int32_t)(((int64_t)topleft + top) / 2);
    case 13:
        return (int32_t)(((int64_t)top + topright) / 2);
    default:
        return 0;
    }
}

int qwjxl_decode_channel(QwJxlBitReader *br, QwJxlAnsDecoder *ans,
                         const QwJxlCode *code, const QwJxlTree *tree,
                         int channel, int w, int h, int32_t *pixels)
{
    int32_t props[16];
    int x, y;
    if (!br || !ans || !code || !tree || !pixels || w <= 0 || h <= 0) return 0;
    props[0] = channel;
    props[1] = 0;
    for (y = 0; y < h; ++y) {
        props[2] = y;
        props[9] = 0;
        for (x = 0; x < w; ++x) {
            int32_t left = x > 0 ? pixels[y * w + x - 1]
                                 : (y > 0 ? pixels[(y - 1) * w + x] : 0);
            int32_t top = y > 0 ? pixels[(y - 1) * w + x] : left;
            int32_t topleft = (x > 0 && y > 0)
                                  ? pixels[(y - 1) * w + x - 1]
                                  : left;
            int32_t topright = (x + 1 < w && y > 0)
                                   ? pixels[(y - 1) * w + x + 1]
                                   : top;
            int32_t leftleft = x > 1 ? pixels[y * w + x - 2] : left;
            int32_t toptop = y > 1 ? pixels[(y - 2) * w + x] : top;
            int node;
            props[3] = x;
            props[4] = top > 0 ? top : -top;
            props[5] = left > 0 ? left : -left;
            props[6] = top;
            props[7] = left;
            props[8] = left - props[9];
            props[9] = left + top - topleft;
            props[10] = left - topleft;
            props[11] = topleft - top;
            props[12] = top - topright;
            props[13] = top - toptop;
            props[14] = left - leftleft;
            node = 0;
            while (node >= 0 && node < tree->count) {
                const QwJxlTreeNode *n = &tree->nodes[node];
                if (n->property < 0) break;
                node = (props[n->property] > n->splitval) ? n->lchild
                                                          : n->rchild;
            }
            if (node < 0 || node >= tree->count) return 0;
            {
                const QwJxlTreeNode *leaf = &tree->nodes[node];
                int ctx;
                uint32_t v;
                int64_t val;
                int32_t guess;
                if (leaf->property >= 0) return 0;
                ctx = leaf->lchild;
                v = qwjxl_symbol_value(br, ans, code, ctx);
                val = (v & 1u) ? -(int64_t)(v >> 1) - 1 : (int64_t)(v >> 1);
                guess = qwjxl_predict(leaf->predictor, left, top, toptop,
                                      topleft, topright, leftleft);
                pixels[y * w + x] =
                    (int32_t)(val * (int64_t)leaf->multiplier + leaf->offset +
                              guess);
            }
        }
    }
    return !br->error;
}

int qwjxl_inverse_rct(int32_t *channels[4], int num_channels, int w, int h,
                      unsigned rct_type)
{
    int i, j;
    int permutation, custom, second, third;
    int32_t *out0, *out1, *out2;
    if (num_channels < 3 || !channels[0] || !channels[1] || !channels[2])
        return 0;
    if (rct_type == 0) return 1;
    permutation = (int)(rct_type / 7);
    custom = (int)(rct_type % 7);
    if (permutation >= 6) return 0;
    if (custom == 0) {
        int p0 = permutation % 3;
        int p1 = (permutation + 1 + permutation / 3) % 3;
        int p2 = (permutation + 2 - permutation / 3) % 3;
        int32_t *src[3];
        src[0] = channels[0];
        src[1] = channels[1];
        src[2] = channels[2];
        channels[p0] = src[0];
        channels[p1] = src[1];
        channels[p2] = src[2];
        return 1;
    }
    out0 = channels[permutation % 3];
    out1 = channels[(permutation + 1 + permutation / 3) % 3];
    out2 = channels[(permutation + 2 - permutation / 3) % 3];
    second = custom >> 1;
    third = custom & 1;
    {
        int32_t *in0 = channels[0];
        int32_t *in1 = channels[1];
        int32_t *in2 = channels[2];
        int32_t *tmp = (int32_t *)malloc((size_t)w * 4);
        if (!tmp) return 0;
        for (j = 0; j < h; ++j) {
            const int32_t *r0 = in0 + (size_t)j * w;
            const int32_t *r1 = in1 + (size_t)j * w;
            const int32_t *r2 = in2 + (size_t)j * w;
            int32_t *o0 = out0 + (size_t)j * w;
            int32_t *o1 = out1 + (size_t)j * w;
            int32_t *o2 = out2 + (size_t)j * w;
            for (i = 0; i < w; ++i) {
                int32_t first = r0[i];
                int32_t sec = r1[i];
                int32_t thir = r2[i];
                if (third) thir += first;
                if (second == 1)
                    sec += first;
                else if (second == 2)
                    sec += (int32_t)(((int64_t)first + thir) >> 1);
                tmp[i] = first;
                o1[i] = sec;
                o2[i] = thir;
            }
            memcpy(o0, tmp, (size_t)w * 4);
        }
        free(tmp);
    }
    return 1;
}
