/* JPEG XL histogram (ANS distribution) decoding. */
#ifndef QWIMAGE_FORMATS_IMAGE_JXL_HISTOGRAM_H
#define QWIMAGE_FORMATS_IMAGE_JXL_HISTOGRAM_H

#include <stdint.h>

#include "jxl_decoder.h"

#define QWJXL_HIST_MAX_ALPHABET 256

typedef struct QwJxlHistogram {
    int32_t counts[QWJXL_HIST_MAX_ALPHABET];
    int length;
} QwJxlHistogram;

int qwjxl_varlen_uint8(QwJxlBitReader *br);
int qwjxl_varlen_uint16(QwJxlBitReader *br);
uint32_t qwjxl_popcount_precision(uint32_t logcount, uint32_t shift);
void qwjxl_flat_histogram(int length, int total_count, QwJxlHistogram *out);

/* Reads one ANS distribution of the given precision (12 for JXL).
 * Returns 1 on success and fills counts/length. */
int qwjxl_read_histogram(QwJxlBitReader *br, int precision_bits,
                         QwJxlHistogram *out);

#endif
