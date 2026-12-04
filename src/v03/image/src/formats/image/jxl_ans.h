/* JPEG XL rANS entropy decoder (alias table + 16-bit renormalisation). */
#ifndef QWIMAGE_FORMATS_IMAGE_JXL_ANS_H
#define QWIMAGE_FORMATS_IMAGE_JXL_ANS_H

#include <stddef.h>
#include <stdint.h>

#include "jxl_decoder.h"

#define QWJXL_ANS_LOG_TAB 12
#define QWJXL_ANS_TAB_SIZE (1u << QWJXL_ANS_LOG_TAB)
#define QWJXL_ANS_SIGNATURE 0x13u

/* One alias table entry. */
typedef struct QwJxlAliasEntry {
    uint8_t cutoff;
    uint8_t right_value;
    uint16_t freq0;
    uint16_t offsets1;
    uint16_t freq1;
} QwJxlAliasEntry;

typedef struct QwJxlAnsTable {
    QwJxlAliasEntry *entries; /* 1 << log_alpha_size */
    int log_alpha_size;
    int log_entry_size;
    int entry_size;
    int entry_mask;
    int alphabet;
    int built;
} QwJxlAnsTable;

/* distribution must sum to 4096. Returns 1 on success. */
int qwjxl_ans_build(QwJxlAnsTable *t, const int32_t *distribution,
                    int alphabet, int log_alpha_size);

typedef struct QwJxlAnsDecoder {
    uint32_t state;
    int ready;
} QwJxlAnsDecoder;

void qwjxl_ans_init(QwJxlAnsDecoder *d, QwJxlBitReader *br);
/* Returns the decoded symbol value (token). */
uint32_t qwjxl_ans_read(QwJxlAnsDecoder *d, const QwJxlAnsTable *t,
                        QwJxlBitReader *br);

/* Hybrid uint: converts token to value, consuming extra bits. */
uint32_t qwjxl_hybrid_uint(QwJxlBitReader *br, uint32_t token,
                           unsigned split_exponent, unsigned msb_in_token,
                           unsigned lsb_in_token);

#endif
