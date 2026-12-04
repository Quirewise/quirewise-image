/* JPEG XL rANS entropy decoder utilities. */
#include "jxl_ans.h"

#include <stdlib.h>
#include <string.h>

int qwjxl_ans_build(QwJxlAnsTable *t, const int32_t *distribution,
                    int alphabet, int log_alpha_size)
{
    int log_alpha = log_alpha_size;
    int table_size, entry_size, log_entry;
    int i;
    int single = -1;
    int sum = 0;
    int overfull[256], underfull[256];
    int n_over = 0, n_under = 0;
    int cutoffs[256];

    if (!t || !distribution || alphabet <= 0 || alphabet > 256) return 0;
    memset(t, 0, sizeof(*t));
    if (log_alpha < 1 || log_alpha > 8) return 0;
    if ((1 << log_alpha) < alphabet) return 0;
    table_size = 1 << log_alpha;
    entry_size = QWJXL_ANS_TAB_SIZE >> log_alpha;
    log_entry = log_alpha;
    if (table_size > (int)QWJXL_ANS_TAB_SIZE) return 0;
    t->entries = (QwJxlAliasEntry *)calloc((size_t)table_size, sizeof(QwJxlAliasEntry));
    if (!t->entries) return 0;
    t->log_alpha_size = log_alpha;
    t->log_entry_size = QWJXL_ANS_LOG_TAB - log_alpha;
    t->entry_size = entry_size;
    t->entry_mask = entry_size - 1;
    t->alphabet = alphabet;
    (void)log_entry;

    for (i = 0; i < alphabet; ++i) {
        sum += distribution[i];
        if (distribution[i] == (int)QWJXL_ANS_TAB_SIZE) single = i;
    }
    if (sum != (int)QWJXL_ANS_TAB_SIZE) {
        free(t->entries);
        t->entries = NULL;
        return 0;
    }
    if (single >= 0) {
        for (i = 0; i < table_size; ++i) {
            t->entries[i].cutoff = 0;
            t->entries[i].right_value = (uint8_t)single;
            t->entries[i].offsets1 = (uint16_t)(entry_size * i);
            t->entries[i].freq0 = 0;
            t->entries[i].freq1 = (uint16_t)QWJXL_ANS_TAB_SIZE;
        }
        t->built = 1;
        return 1;
    }
    for (i = 0; i < table_size; ++i) {
        int v = i < alphabet ? distribution[i] : 0;
        cutoffs[i] = v;
        if (v > entry_size) overfull[n_over++] = i;
        else if (v < entry_size) underfull[n_under++] = i;
    }
    while (n_over > 0) {
        int oi = overfull[--n_over];
        int ui, by;
        if (n_under == 0) break;
        ui = underfull[--n_under];
        by = entry_size - cutoffs[ui];
        cutoffs[oi] -= by;
        t->entries[ui].right_value = (uint8_t)oi;
        t->entries[ui].offsets1 = (uint16_t)cutoffs[oi];
        if (cutoffs[oi] < entry_size) underfull[n_under++] = oi;
        else if (cutoffs[oi] > entry_size) overfull[n_over++] = oi;
    }
    for (i = 0; i < table_size; ++i) {
        if (cutoffs[i] == entry_size) {
            t->entries[i].right_value = (uint8_t)i;
            t->entries[i].offsets1 = 0;
            t->entries[i].cutoff = 0;
        } else {
            t->entries[i].offsets1 = (uint16_t)(t->entries[i].offsets1 - cutoffs[i]);
            t->entries[i].cutoff = (uint8_t)cutoffs[i];
        }
        {
            int f0 = i < alphabet ? distribution[i] : 0;
            int i1 = t->entries[i].right_value;
            int f1 = i1 < alphabet ? distribution[i1] : 0;
            t->entries[i].freq0 = (uint16_t)f0;
            t->entries[i].freq1 = (uint16_t)f1;
        }
    }
    t->built = 1;
    return 1;
}

void qwjxl_ans_init(QwJxlAnsDecoder *d, QwJxlBitReader *br)
{
    d->state = qwjxl_read_bits(br, 32);
    d->ready = 1;
}

uint32_t qwjxl_ans_read(QwJxlAnsDecoder *d, const QwJxlAnsTable *t, QwJxlBitReader *br)
{
    uint32_t res = d->state & (QWJXL_ANS_TAB_SIZE - 1);
    int i = (int)(res >> t->log_entry_size);
    uint32_t pos = res & (uint32_t)t->entry_mask;
    const QwJxlAliasEntry *e = &t->entries[i];
    uint32_t value, offset, freq;
    if (pos >= e->cutoff) {
        value = e->right_value;
        offset = (uint32_t)e->offsets1 + pos;
        freq = e->freq1;
    } else {
        value = (uint32_t)i;
        offset = pos;
        freq = e->freq0;
    }
    d->state = freq * (d->state >> QWJXL_ANS_LOG_TAB) + offset;
    if (d->state < (1u << 16)) {
        d->state = (d->state << 16) | qwjxl_peek_bits(br, 16);
        (void)qwjxl_read_bits(br, 16);
    }
    return value;
}

uint32_t qwjxl_hybrid_uint(QwJxlBitReader *br, uint32_t token, unsigned split_exponent,
                           unsigned msb_in_token, unsigned lsb_in_token)
{
    uint32_t split_token = 1u << split_exponent;
    unsigned nbits, low, bits;
    uint32_t value;
    if (token < split_token) return token;
    nbits = split_exponent - (msb_in_token + lsb_in_token) +
            ((token - split_token) >> (msb_in_token + lsb_in_token));
    if (nbits > 29) nbits = 29;
    low = token & ((1u << lsb_in_token) - 1u);
    token >>= lsb_in_token;
    bits = qwjxl_read_bits(br, nbits);
    value = ((1u << msb_in_token) | (token & ((1u << msb_in_token) - 1u)));
    value = ((value << nbits) | bits) << lsb_in_token;
    value |= low;
    return value;
}
