/* JPEG XL multi-context histogram (ANSCode) decoding. */
#ifndef QWIMAGE_FORMATS_IMAGE_JXL_HISTOGRAMS_H
#define QWIMAGE_FORMATS_IMAGE_JXL_HISTOGRAMS_H

#include <stdint.h>

#include "jxl_ans.h"
#include "jxl_decoder.h"
#include "jxl_histogram.h"
#include "jxl_huffman.h"
#include "jxl_modular.h"

#define QWJXL_MAX_HISTOGRAMS 256
#define QWJXL_MAX_CONTEXTS 1024

typedef struct QwJxlHybridUint {
    unsigned split_exponent;
    unsigned msb_in_token;
    unsigned lsb_in_token;
} QwJxlHybridUint;

typedef struct QwJxlHistEntry {
    QwJxlHistogram hist;
    QwJxlAnsTable table;
    QwJxlHybridUint uint_cfg;
    int degenerate_symbol;
} QwJxlHistEntry;

typedef struct QwJxlCode {
    QwJxlHistEntry *histograms;
    QwJxlHuffman *huffman;
    int num_histograms;
    uint8_t *context_map;
    int num_contexts;
    int use_prefix_code;
    int log_alpha_size;
    int lz77_enabled;
    uint32_t lz77_min_symbol;
    uint32_t lz77_min_length;
    QwJxlHybridUint lz77_uint_cfg;
} QwJxlCode;

/* Decodes the histogram bundle used by JPEG XL streams. */
int qwjxl_decode_histograms(QwJxlBitReader *br, int num_contexts,
                            QwJxlCode *code, int disallow_lz77);
void qwjxl_code_free(QwJxlCode *code);

/* Reads one symbol through the given context, decoding the hybrid uint. */
uint32_t qwjxl_symbol_value(QwJxlBitReader *br, QwJxlAnsDecoder *dec,
                            const QwJxlCode *code, int context);

#endif
