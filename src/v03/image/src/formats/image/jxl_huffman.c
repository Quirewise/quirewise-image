/* JPEG XL prefix (Huffman) code decoding. */
#include "jxl_huffman.h"

#include <string.h>

#include "jxl_histogram.h"

static const uint8_t qwjxl_clc_order[18] = {
    1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15
};

/* Fixed prefix code used for code-length-code lengths: maps a 4-bit peek to
 * (bit count, value). */
static const uint8_t qwjxl_clc_huff[16][2] = {
    {2, 0}, {2, 4}, {2, 3}, {3, 2}, {2, 0}, {2, 4}, {2, 3}, {4, 1},
    {2, 0}, {2, 4}, {2, 3}, {3, 2}, {2, 0}, {2, 4}, {2, 3}, {4, 5}
};

static int floor_log2_u(unsigned v)
{
    int r = 0;
    while (v >>= 1) ++r;
    return r;
}

static uint16_t reverse_bits(uint16_t v, int n)
{
    uint16_t r = 0;
    int i;
    for (i = 0; i < n; ++i) {
        r = (uint16_t)((r << 1) | (v & 1u));
        v = (uint16_t)(v >> 1);
    }
    return r;
}

static int build_table(const uint8_t *lens, int alphabet, QwJxlHuffman *h)
{
    int count[QWJXL_HUFF_MAX_BITS + 1];
    int next_code[QWJXL_HUFF_MAX_BITS + 2];
    int max_len = 0, i, len, code;
    memset(count, 0, sizeof(count));
    memset(h->table, 0, sizeof(h->table));
    h->alphabet = alphabet;
    for (i = 0; i < alphabet; ++i) {
        if (lens[i] > QWJXL_HUFF_MAX_BITS) return 0;
        if (lens[i]) {
            ++count[lens[i]];
            if (lens[i] > max_len) max_len = lens[i];
        }
    }
    if (max_len == 0) {
        /* Degenerate code: all symbols have length 0. */
        h->table[0].bits = 0;
        h->table[0].symbol = 0;
        h->max_bits = 0;
        return 1;
    }
    code = 0;
    next_code[0] = 0;
    for (len = 1; len <= QWJXL_HUFF_MAX_BITS; ++len) {
        code = (code + count[len - 1]) << 1;
        next_code[len] = code;
    }
    for (i = 0; i < alphabet; ++i) {
        int l = lens[i];
        uint16_t rev;
        int k, fill;
        if (!l) continue;
        rev = reverse_bits((uint16_t)next_code[l], l);
        ++next_code[l];
        fill = 1 << (max_len - l);
        for (k = 0; k < fill; ++k) {
            int idx = rev | (k << l);
            h->table[idx].bits = (uint8_t)l;
            h->table[idx].symbol = (uint8_t)i;
        }
    }
    h->max_bits = max_len;
    return 1;
}

/* Canonical code length decoding (see the JPEG XL specification). */
static int read_code_lengths(const uint8_t *clc_lens, int num_symbols,
                             uint8_t *lens, QwJxlBitReader *br)
{
    QwJxlHuffman clc;
    int symbol = 0;
    uint8_t prev_len = 8;
    int repeat = 0;
    uint8_t repeat_len = 0;
    int space = 32768;
    if (!build_table(clc_lens, 18, &clc)) return 0;
    while (symbol < num_symbols && space > 0) {
        uint32_t sym = qwjxl_huff_symbol(br, &clc);
        uint8_t code_len = (uint8_t)sym;
        if (code_len < 16) {
            repeat = 0;
            lens[symbol++] = code_len;
            if (code_len != 0) {
                prev_len = code_len;
                space -= 32768u >> code_len;
            }
        } else {
            int extra = (int)code_len - 14;
            int old_repeat, repeat_delta;
            uint8_t new_len = 0;
            if (code_len == 16) new_len = prev_len;
            if (repeat_len != new_len) {
                repeat = 0;
                repeat_len = new_len;
            }
            old_repeat = repeat;
            if (repeat > 0) {
                repeat -= 2;
                repeat = repeat << extra;
            }
            repeat += (int)qwjxl_read_bits(br, (unsigned)extra) + 3;
            repeat_delta = repeat - old_repeat;
            if (symbol + repeat_delta > num_symbols) return 0;
            memset(&lens[symbol], repeat_len, (size_t)repeat_delta);
            symbol += repeat_delta;
            if (repeat_len != 0)
                space -= repeat_delta << (15 - repeat_len);
        }
        if (br->error) return 0;
    }
    if (space != 0) return 0;
    memset(&lens[symbol], 0, (size_t)(num_symbols - symbol));
    return 1;
}

static int read_simple_code(int alphabet_size, QwJxlBitReader *br,
                            uint8_t *lens)
{
    int max_bits = alphabet_size > 1 ? floor_log2_u((unsigned)(alphabet_size - 1)) + 1 : 0;
    int num_symbols = (int)qwjxl_read_bits(br, 2) + 1;
    int symbols[4] = { 0, 0, 0, 0 };
    int i, j;
    memset(lens, 0, (size_t)alphabet_size);
    for (i = 0; i < num_symbols; ++i) {
        symbols[i] = (int)qwjxl_read_bits(br, (unsigned)max_bits);
        if (symbols[i] >= alphabet_size) return 0;
    }
    for (i = 0; i < num_symbols - 1; ++i)
        for (j = i + 1; j < num_symbols; ++j)
            if (symbols[i] == symbols[j]) return 0;
    if (num_symbols == 4) num_symbols += (int)qwjxl_read_bits(br, 1);
    switch (num_symbols) {
    case 1:
        lens[symbols[0]] = 0;
        break;
    case 2: {
        int a = symbols[0], b = symbols[1], t;
        if (a > b) { t = a; a = b; b = t; }
        lens[a] = 1;
        lens[b] = 1;
        break;
    }
    case 3: {
        int t;
        if (symbols[1] > symbols[2]) { t = symbols[1]; symbols[1] = symbols[2]; symbols[2] = t; }
        lens[symbols[0]] = 1;
        lens[symbols[1]] = 2;
        lens[symbols[2]] = 2;
        break;
    }
    case 4: {
        int t;
        for (i = 0; i < 4; ++i)
            for (j = i + 1; j < 4; ++j)
                if (symbols[i] > symbols[j]) {
                    t = symbols[i]; symbols[i] = symbols[j]; symbols[j] = t;
                }
        for (i = 0; i < 4; ++i) lens[symbols[i]] = 2;
        break;
    }
    case 5: {
        int t;
        if (symbols[2] > symbols[3]) {
            t = symbols[2]; symbols[2] = symbols[3]; symbols[3] = t;
        }
        lens[symbols[0]] = 1;
        lens[symbols[1]] = 2;
        lens[symbols[2]] = 3;
        lens[symbols[3]] = 3;
        break;
    }
    default:
        return 0;
    }
    return 1;
}

int qwjxl_huff_read(QwJxlBitReader *br, int alphabet_size, QwJxlHuffman *h)
{
    uint8_t lens[QWJXL_HUFF_MAX_ALPHABET];
    uint32_t simple_code_or_skip;
    if (!br || !h || alphabet_size <= 0 ||
        alphabet_size > QWJXL_HUFF_MAX_ALPHABET)
        return 0;
    simple_code_or_skip = qwjxl_read_bits(br, 2);
    if (simple_code_or_skip == 1) {
        if (!read_simple_code(alphabet_size, br, lens)) return 0;
        return build_table(lens, alphabet_size, h);
    }
    {
        uint8_t clc_lens[18];
        int space = 32, num_codes = 0;
        size_t i;
        memset(clc_lens, 0, sizeof(clc_lens));
        for (i = simple_code_or_skip; i < 18 && space > 0; ++i) {
            int idx = qwjxl_clc_order[i];
            int peek = (int)qwjxl_peek_bits(br, 4);
            int bits = qwjxl_clc_huff[peek][0];
            int val = qwjxl_clc_huff[peek][1];
            (void)qwjxl_read_bits(br, (unsigned)bits);
            clc_lens[idx] = (uint8_t)val;
            if (val != 0) {
                space -= 32 >> val;
                ++num_codes;
            }
        }
        if (!((num_codes == 1 || space == 0) &&
              read_code_lengths(clc_lens, alphabet_size, lens, br)))
            return 0;
        return build_table(lens, alphabet_size, h);
    }
}

uint32_t qwjxl_huff_symbol(QwJxlBitReader *br, const QwJxlHuffman *h)
{
    uint32_t idx;
    QwJxlHuffEntry e;
    if (h->max_bits == 0) return 0;
    idx = qwjxl_peek_bits(br, (unsigned)h->max_bits);
    e = h->table[idx];
    if (e.bits != 0) (void)qwjxl_read_bits(br, (unsigned)e.bits);
    return e.symbol;
}
