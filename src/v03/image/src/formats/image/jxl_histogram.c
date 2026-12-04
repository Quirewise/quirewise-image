/* JPEG XL histogram decoding (ANS distributions).
 *
 * The histogram bitstream format is defined by the JPEG XL specification;
 * the prefix-code table below is the format's logcount code table.
 */
#include "jxl_histogram.h"

#include <string.h>

int qwjxl_varlen_uint8(QwJxlBitReader *br)
{
    if (qwjxl_read_bits(br, 1)) {
        int nbits = (int)qwjxl_read_bits(br, 3);
        if (nbits == 0) return 1;
        return (int)qwjxl_read_bits(br, (unsigned)nbits) + (1 << nbits);
    }
    return 0;
}

int qwjxl_varlen_uint16(QwJxlBitReader *br)
{
    if (qwjxl_read_bits(br, 1)) {
        int nbits = (int)qwjxl_read_bits(br, 4);
        if (nbits == 0) return 1;
        return (int)qwjxl_read_bits(br, (unsigned)nbits) + (1 << nbits);
    }
    return 0;
}

uint32_t qwjxl_popcount_precision(uint32_t logcount, uint32_t shift)
{
    int32_t r = (int32_t)shift - (int32_t)((12 - (int32_t)logcount) >> 1);
    if (r > (int32_t)logcount) r = (int32_t)logcount;
    if (r < 0) return 0;
    return (uint32_t)r;
}

void qwjxl_flat_histogram(int length, int total_count, QwJxlHistogram *out)
{
    int count, rem, i;
    memset(out, 0, sizeof(*out));
    if (length <= 0 || length > QWJXL_HIST_MAX_ALPHABET) return;
    count = total_count / length;
    rem = total_count % length;
    for (i = 0; i < length; ++i) out->counts[i] = count + (i < rem ? 1 : 0);
    out->length = length;
}

/* Logcount prefix code table: maps the 7-bit peek value to (bit length,
 * logcount + 1). This is the table given by the JPEG XL format. */
static const uint8_t qwjxl_logcount_huff[128][2] = {
    {3, 10}, {7, 12}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {6, 11}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {7, 13}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {6, 11}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
    {3, 10}, {5, 0}, {3, 7}, {4, 3}, {3, 6}, {3, 8}, {3, 9}, {4, 5},
    {3, 10}, {4, 4}, {3, 7}, {4, 1}, {3, 6}, {3, 8}, {3, 9}, {4, 2},
};

int qwjxl_read_histogram(QwJxlBitReader *br, int precision_bits,
                         QwJxlHistogram *out)
{
    int range = 1 << precision_bits;
    int simple;
    memset(out, 0, sizeof(*out));
    simple = (int)qwjxl_read_bits(br, 1);
    if (simple) {
        int symbols[2] = { 0, 0 };
        int max_symbol = 0;
        int num_symbols = (int)qwjxl_read_bits(br, 1) + 1;
        int i;
        for (i = 0; i < num_symbols; ++i) {
            symbols[i] = qwjxl_varlen_uint8(br);
            if (symbols[i] > max_symbol) max_symbol = symbols[i];
        }
        if (max_symbol >= QWJXL_HIST_MAX_ALPHABET) return 0;
        out->length = max_symbol + 1;
        if (num_symbols == 1) {
            out->counts[symbols[0]] = range;
        } else {
            int first;
            if (symbols[0] == symbols[1]) return 0;
            first = (int)qwjxl_read_bits(br, (unsigned)precision_bits);
            out->counts[symbols[0]] = first;
            out->counts[symbols[1]] = range - first;
        }
        return 1;
    }
    {
        int is_flat = (int)qwjxl_read_bits(br, 1);
        if (is_flat) {
            int alphabet_size = qwjxl_varlen_uint8(br) + 1;
            if (alphabet_size > range) return 0;
            qwjxl_flat_histogram(alphabet_size, range, out);
            return 1;
        }
    }
    {
        uint32_t shift;
        int log = 0;
        int upper = 13; /* FloorLog2Nonzero(ANS_LOG_TAB_SIZE + 1) */
        int length;
        int logcounts[QWJXL_HIST_MAX_ALPHABET];
        int same[QWJXL_HIST_MAX_ALPHABET];
        int omit_log = -1, omit_pos = -1;
        int total = 0, prev = 0, numsame = 0;
        int i;
        while (log < upper) {
            if (qwjxl_read_bits(br, 1) == 0) break;
            ++log;
        }
        shift = (qwjxl_read_bits(br, (unsigned)log) | (1u << log)) - 1;
        if (shift > 13u) return 0;
        length = qwjxl_varlen_uint8(br) + 3;
        if (length > QWJXL_HIST_MAX_ALPHABET) return 0;
        out->length = length;
        memset(logcounts, 0, sizeof(logcounts));
        memset(same, 0, sizeof(same));
        for (i = 0; i < length; ++i) {
            int idx = (int)qwjxl_peek_bits(br, 7);
            int bits = qwjxl_logcount_huff[idx][0];
            int lc;
            (void)qwjxl_read_bits(br, (unsigned)bits);
            lc = (int)qwjxl_logcount_huff[idx][1] - 1;
            logcounts[i] = lc;
            if (lc == 12) {
                int rle = qwjxl_varlen_uint8(br);
                same[i] = rle + 5;
                i += rle + 3;
                continue;
            }
            if (lc > omit_log) {
                omit_log = lc;
                omit_pos = i;
            }
        }
        if (omit_pos < 0) return 0;
        if ((size_t)omit_pos + 1 < (size_t)length &&
            logcounts[omit_pos + 1] == 12)
            return 0;
        for (i = 0; i < length; ++i) {
            if (same[i]) {
                numsame = same[i] - 1;
                prev = i > 0 ? out->counts[i - 1] : 0;
            }
            if (numsame > 0) {
                out->counts[i] = prev;
                --numsame;
            } else {
                int code = logcounts[i];
                if (i == omit_pos || code < 0) {
                    continue;
                } else if (shift == 0 || code == 0) {
                    out->counts[i] = 1 << code;
                } else {
                    int bitcount = (int)qwjxl_popcount_precision(
                        (uint32_t)code, shift);
                    out->counts[i] = (1 << code) +
                                     ((int)qwjxl_read_bits(br,
                                                           (unsigned)bitcount)
                                      << (code - bitcount));
                }
            }
            total += out->counts[i];
        }
        out->counts[omit_pos] = range - total;
        if (out->counts[omit_pos] <= 0) return 0;
    }
    return !br->error;
}
