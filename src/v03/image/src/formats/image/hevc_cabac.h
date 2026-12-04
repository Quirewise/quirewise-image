/* HEVC CABAC arithmetic decoding engine (ITU-T H.265 clause 9.3).
 * State transition and LPS range tables are the constants of Tables 9-44/
 * 9-45/9-46. Context model initialization follows clause 9.3.2.2. */
#ifndef QWIMAGE_FORMATS_IMAGE_HEVC_CABAC_H
#define QWIMAGE_FORMATS_IMAGE_HEVC_CABAC_H

#include <stddef.h>
#include <stdint.h>

typedef struct QwHevcCabac {
    const uint8_t *data;
    size_t size;
    size_t pos;
    uint32_t range;
    uint32_t value;
    int bits_needed;
    int error;
} QwHevcCabac;

/* Context model byte: (pStateIdx << 1) | valMPS. */
void qwhevc_cabac_init(QwHevcCabac *c, const uint8_t *data, size_t size);
void qwhevc_cabac_init_ctx(uint8_t *ctx, int init_value, int slice_qp);
int qwhevc_cabac_bin(QwHevcCabac *c, uint8_t *ctx);
int qwhevc_cabac_bypass(QwHevcCabac *c);
int qwhevc_cabac_term(QwHevcCabac *c);
int qwhevc_cabac_fl_bypass(QwHevcCabac *c, int n);
int qwhevc_cabac_tu(QwHevcCabac *c, uint8_t *ctx, int c_max);
void qwhevc_cabac_set_tag(const char *tag);
long qwhevc_cabac_bin_count(void);

#endif
