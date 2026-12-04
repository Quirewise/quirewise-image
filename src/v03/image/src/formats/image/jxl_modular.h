/* JPEG XL field encodings (U32 / bool / bits) and modular group header. */
#ifndef QWIMAGE_FORMATS_IMAGE_JXL_MODULAR_H
#define QWIMAGE_FORMATS_IMAGE_JXL_MODULAR_H

#include <stddef.h>
#include <stdint.h>

#include "jxl_ans.h"
#include "jxl_decoder.h"

/* One U32 distribution: kind 0 = direct value, 1 = bits + offset. */
typedef struct QwJxlU32Dist {
    int kind;
    uint32_t value;  /* direct value */
    uint32_t bits;
    uint32_t offset;
} QwJxlU32Dist;

/* Read a U32 field using four selectors (2-bit selector + payload). */
uint32_t qwjxl_read_u32(QwJxlBitReader *br, const QwJxlU32Dist enc[4]);

int qwjxl_read_bool(QwJxlBitReader *br);
uint32_t qwjxl_read_bits_field(QwJxlBitReader *br, unsigned bits);

#define QWJXL_U32_DIRECT(v) { 0, (uint32_t)(v), 0, 0 }
#define QWJXL_U32_BITS(n) { 1, 0, (uint32_t)(n), 0 }
#define QWJXL_U32_BITSOFF(n, o) { 1, 0, (uint32_t)(n), (uint32_t)(o) }

enum {
    QWJXL_TRANSFORM_RCT = 0,
    QWJXL_TRANSFORM_PALETTE = 1,
    QWJXL_TRANSFORM_SQUEEZE = 2,
    QWJXL_TRANSFORM_INVALID = 3
};

typedef struct QwJxlSqueeze {
    int horizontal;
    int in_place;
    uint32_t begin_c;
    uint32_t num_c;
} QwJxlSqueeze;

typedef struct QwJxlTransform {
    uint32_t id;
    uint32_t begin_c;
    uint32_t rct_type;
    uint32_t num_c;
    uint32_t nb_colors;
    uint32_t nb_deltas;
    uint32_t predictor;
    QwJxlSqueeze *squeezes;
    uint32_t num_squeezes;
} QwJxlTransform;

typedef struct QwJxlGroupHeader {
    int use_global_tree;
    int wp_all_default;
    /* weighted predictor parameters (only meaningful when !wp_all_default). */
    uint32_t p1C, p2C, p3Ca, p3Cb, p3Cc, p3Cd, p3Ce;
    uint32_t w[4];
    uint32_t num_transforms;
    QwJxlTransform *transforms;
} QwJxlGroupHeader;

/* Reads the modular group header (use_global_tree, weighted header,
 * transforms). Returns 1 on success. */
int qwjxl_read_group_header(QwJxlBitReader *br, QwJxlGroupHeader *header);
void qwjxl_group_header_free(QwJxlGroupHeader *header);

#define QWJXL_MAX_TREE_NODES 4096

typedef struct QwJxlTreeNode {
    int property; /* -1 for leaf */
    int64_t splitval;
    int lchild;
    int rchild;
    int predictor;
    int64_t offset;
    uint32_t multiplier;
} QwJxlTreeNode;

typedef struct QwJxlTree {
    QwJxlTreeNode *nodes;
    int count;
    int capacity;
} QwJxlTree;

struct QwJxlCode;
int qwjxl_decode_tree(QwJxlBitReader *br, const struct QwJxlCode *code,
                      QwJxlTree *tree);
void qwjxl_tree_free(QwJxlTree *tree);

struct QwJxlAnsDecoder;
int qwjxl_decode_channel(QwJxlBitReader *br, struct QwJxlAnsDecoder *ans,
                         const struct QwJxlCode *code, const QwJxlTree *tree,
                         int channel, int w, int h, int32_t *pixels);
int qwjxl_inverse_rct(int32_t *channels[4], int num_channels, int w, int h,
                      unsigned rct_type);

#endif
