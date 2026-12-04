/* JPEG XL prefix (Huffman) code decoding for entropy histograms. */
#ifndef QWIMAGE_FORMATS_IMAGE_JXL_HUFFMAN_H
#define QWIMAGE_FORMATS_IMAGE_JXL_HUFFMAN_H

#include <stdint.h>

#include "jxl_decoder.h"

#define QWJXL_HUFF_MAX_ALPHABET 256
#define QWJXL_HUFF_MAX_BITS 8

typedef struct QwJxlHuffEntry {
    uint8_t bits;
    uint8_t symbol;
} QwJxlHuffEntry;

typedef struct QwJxlHuffman {
    QwJxlHuffEntry table[1 << QWJXL_HUFF_MAX_BITS];
    int alphabet;
    int max_bits;
} QwJxlHuffman;

/* Reads a prefix code (Huffman) description from the bitstream. */
int qwjxl_huff_read(QwJxlBitReader *br, int alphabet_size, QwJxlHuffman *h);

/* Decodes one symbol. */
uint32_t qwjxl_huff_symbol(QwJxlBitReader *br, const QwJxlHuffman *h);

#endif
