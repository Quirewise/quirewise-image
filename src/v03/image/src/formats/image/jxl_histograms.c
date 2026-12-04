/* JPEG XL multi-context histogram (ANSCode) decoding. */
#include "jxl_histograms.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ceil_log2_nonzero(uint32_t v)
{
    int bits = 0;
    uint32_t x = v - 1;
    while (x) {
        x >>= 1;
        ++bits;
    }
    return bits;
}

static int decode_uint_config(QwJxlBitReader *br, int log_alpha_size,
                              QwJxlHybridUint *cfg)
{
    unsigned split_exponent = qwjxl_read_bits(
        br, (unsigned)ceil_log2_nonzero((uint32_t)log_alpha_size + 1));
    unsigned msb = 0, lsb = 0;
    if ((int)split_exponent != log_alpha_size) {
        unsigned nbits = (unsigned)ceil_log2_nonzero(split_exponent + 1);
        msb = qwjxl_read_bits(br, nbits);
        if (msb > split_exponent) return 0;
        nbits = (unsigned)ceil_log2_nonzero(split_exponent - msb + 1);
        lsb = qwjxl_read_bits(br, nbits);
    }
    if (msb + lsb > split_exponent) return 0;
    cfg->split_exponent = split_exponent;
    cfg->msb_in_token = msb;
    cfg->lsb_in_token = lsb;
    return 1;
}

static void inverse_mtf(uint8_t *data, size_t size)
{
    uint8_t mtf[256];
    size_t i;
    int j;
    for (j = 0; j < 256; ++j) mtf[j] = (uint8_t)j;
    for (i = 0; i < size; ++i) {
        int idx = (int)data[i];
        uint8_t v = mtf[idx];
        int k;
        for (k = idx; k > 0; --k) mtf[k] = mtf[k - 1];
        mtf[0] = v;
        data[i] = v;
    }
}

static int decode_context_map(QwJxlBitReader *br, uint8_t *context_map,
                              int num_contexts, int *out_histograms,
                              int disallow_lz77)
{
    int is_simple = (int)qwjxl_read_bits(br, 1);
    *out_histograms = 1;
    if (is_simple) {
        int bits_per_entry = (int)qwjxl_read_bits(br, 2);
        int i;
        if (bits_per_entry != 0) {
            for (i = 0; i < num_contexts; ++i)
                context_map[i] = (uint8_t)qwjxl_read_bits(
                    br, (unsigned)bits_per_entry);
        } else {
            memset(context_map, 0, (size_t)num_contexts);
        }
        *out_histograms = 1;
        for (i = 0; i < num_contexts; ++i)
            if ((int)context_map[i] + 1 > *out_histograms)
                *out_histograms = (int)context_map[i] + 1;
    } else {
        int use_mtf = (int)qwjxl_read_bits(br, 1);
        QwJxlCode code;
        QwJxlAnsDecoder dec;
        int i;
        int maxsym = 0;
        memset(&code, 0, sizeof(code));
        if (!qwjxl_decode_histograms(br, 1, &code, disallow_lz77)) {
            qwjxl_code_free(&code);
            return 0;
        }
        memset(&dec, 0, sizeof(dec));
        if (!code.use_prefix_code) qwjxl_ans_init(&dec, br);
        for (i = 0; i < num_contexts; ++i) {
            uint32_t sym = qwjxl_symbol_value(br, &dec, &code, 0);
            if (getenv("HISTDBG") && i < 4)
                fprintf(stderr, "HDBG cmapsym[%d]=%u pos=%zu\\n", i, sym,
                        qwjxl_bits_read(br));
            if ((int)sym > maxsym) maxsym = (int)sym;
            if (sym > 255u) {
                qwjxl_code_free(&code);
                return 0;
            }
            context_map[i] = (uint8_t)sym;
        }
        qwjxl_code_free(&code);
        if (maxsym >= 256) return 0;
        if (use_mtf) inverse_mtf(context_map, (size_t)num_contexts);
        *out_histograms = 1;
        for (i = 0; i < num_contexts; ++i)
            if ((int)context_map[i] + 1 > *out_histograms)
                *out_histograms = (int)context_map[i] + 1;
    }
    if (*out_histograms < 1) *out_histograms = 1;
    return 1;
}

int qwjxl_decode_histograms(QwJxlBitReader *br, int num_contexts,
                            QwJxlCode *code, int disallow_lz77)
{
    int num_histograms = 1;
    int c;
    if (!br || !code) return 0;
    memset(code, 0, sizeof(*code));
    code->num_contexts = num_contexts;
    code->context_map = (uint8_t *)calloc(
        (size_t)(num_contexts > 0 ? num_contexts : 1), 1);
    if (!code->context_map) return 0;

    code->lz77_enabled = (int)qwjxl_read_bits(br, 1);
    if (code->lz77_enabled) {
        static const QwJxlU32Dist min_symbol_dist[4] = {
            QWJXL_U32_DIRECT(224), QWJXL_U32_DIRECT(512),
            QWJXL_U32_DIRECT(4096), QWJXL_U32_BITSOFF(15, 8)
        };
        static const QwJxlU32Dist min_length_dist[4] = {
            QWJXL_U32_DIRECT(3), QWJXL_U32_DIRECT(4),
            QWJXL_U32_BITSOFF(2, 5), QWJXL_U32_BITSOFF(8, 9)
        };
        code->lz77_min_symbol = qwjxl_read_u32(br, min_symbol_dist);
        code->lz77_min_length = qwjxl_read_u32(br, min_length_dist);
        num_contexts += 1;
        if (!decode_uint_config(br, 8, &code->lz77_uint_cfg)) return 0;
    }
    if (code->lz77_enabled && disallow_lz77) return 0;
    if (getenv("HISTDBG"))
        fprintf(stderr, "HDBG nc=%d lz77=%d pos=%zu\\n", num_contexts,
                code->lz77_enabled, qwjxl_bits_read(br));

    if (num_contexts > 1) {
        if (!decode_context_map(br, code->context_map, num_contexts,
                                &num_histograms, disallow_lz77))
            return 0;
    } else {
        code->context_map[0] = 0;
    }
    code->num_contexts = num_contexts;
    code->num_histograms = num_histograms;
    if (getenv("HISTDBG"))
        fprintf(stderr, "HDBG cmap done nh=%d pos=%zu\\n", num_histograms,
                qwjxl_bits_read(br));
    code->use_prefix_code = (int)qwjxl_read_bits(br, 1);
    if (code->use_prefix_code) {
        code->log_alpha_size = 8;
    } else {
        code->log_alpha_size = (int)qwjxl_read_bits(br, 2) + 5;
    }
    code->histograms = (QwJxlHistEntry *)calloc(
        (size_t)num_histograms, sizeof(QwJxlHistEntry));
    if (!code->histograms) return 0;
    if (getenv("HISTDBG"))
        fprintf(stderr, "HDBG prefix=%d la=%d pos=%zu\\n",
                code->use_prefix_code, code->log_alpha_size,
                qwjxl_bits_read(br));
    for (c = 0; c < num_histograms; ++c)
        if (!decode_uint_config(br, code->log_alpha_size,
                                &code->histograms[c].uint_cfg))
            return 0;

    if (code->use_prefix_code) {
        int alphabet_sizes[QWJXL_MAX_HISTOGRAMS];
        if (num_histograms > QWJXL_MAX_HISTOGRAMS) return 0;
        code->huffman = (QwJxlHuffman *)calloc((size_t)num_histograms,
                                               sizeof(QwJxlHuffman));
        if (!code->huffman) return 0;
        for (c = 0; c < num_histograms; ++c) {
            alphabet_sizes[c] = qwjxl_varlen_uint16(br) + 1;
            if (alphabet_sizes[c] > 256) return 0;
        }
        for (c = 0; c < num_histograms; ++c) {
            if (alphabet_sizes[c] > 1) {
                if (!qwjxl_huff_read(br, alphabet_sizes[c],
                                     &code->huffman[c]))
                    return 0;
            } else {
                memset(&code->huffman[c], 0, sizeof(code->huffman[c]));
                code->huffman[c].alphabet = 1;
                code->huffman[c].max_bits = 0;
            }
        }
        return !br->error;
    }

    {
        int max_alphabet = 1 << code->log_alpha_size;
        for (c = 0; c < num_histograms; ++c) {
            QwJxlHistEntry *h = &code->histograms[c];
            int s;
            if (!qwjxl_read_histogram(br, QWJXL_ANS_LOG_TAB, &h->hist))
                return 0;
            if (h->hist.length > max_alphabet) return 0;
            while (h->hist.length > 0 &&
                   h->hist.counts[h->hist.length - 1] == 0)
                h->hist.length--;
            h->degenerate_symbol = h->hist.length > 0 ? h->hist.length - 1 : 0;
            for (s = 0; s < h->degenerate_symbol; ++s) {
                if (h->hist.counts[s] != 0) {
                    h->degenerate_symbol = -1;
                    break;
                }
            }
            if (!qwjxl_ans_build(&h->table, h->hist.counts,
                                 h->hist.length > 0 ? h->hist.length : 1,
                                 code->log_alpha_size))
                return 0;
        }
    }
    return !br->error;
}

void qwjxl_code_free(QwJxlCode *code)
{
    int i;
    if (!code) return;
    if (code->histograms) {
        for (i = 0; i < code->num_histograms; ++i)
            free(code->histograms[i].table.entries);
        free(code->histograms);
    }
    free(code->huffman);
    free(code->context_map);
    memset(code, 0, sizeof(*code));
}

uint32_t qwjxl_symbol_value(QwJxlBitReader *br, QwJxlAnsDecoder *dec,
                            const QwJxlCode *code, int context)
{
    int hist_idx;
    const QwJxlHistEntry *h;
    uint32_t token;
    if (context < 0 || context >= code->num_contexts) return 0;
    hist_idx = code->context_map[context];
    if (hist_idx < 0 || hist_idx >= code->num_histograms) return 0;
    h = &code->histograms[hist_idx];
    if (code->use_prefix_code)
        token = qwjxl_huff_symbol(br, &code->huffman[hist_idx]);
    else
        token = qwjxl_ans_read(dec, &h->table, br);
    return qwjxl_hybrid_uint(br, token, h->uint_cfg.split_exponent,
                             h->uint_cfg.msb_in_token,
                             h->uint_cfg.lsb_in_token);
}
