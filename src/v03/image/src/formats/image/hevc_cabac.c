#include "hevc_cabac.h"

#include <stdio.h>
#include <stdlib.h>

/* ITU-T H.265 Tables 9-44 / 9-45 / 9-46. */
static const uint8_t qwhevc_lps_table[64][4] = {
{ 128, 176, 208, 240},
    { 128, 167, 197, 227},
    { 128, 158, 187, 216},
    { 123, 150, 178, 205},
    { 116, 142, 169, 195},
    { 111, 135, 160, 185},
    { 105, 128, 152, 175},
    { 100, 122, 144, 166},
    {  95, 116, 137, 158},
    {  90, 110, 130, 150},
    {  85, 104, 123, 142},
    {  81,  99, 117, 135},
    {  77,  94, 111, 128},
    {  73,  89, 105, 122},
    {  69,  85, 100, 116},
    {  66,  80,  95, 110},
    {  62,  76,  90, 104},
    {  59,  72,  86,  99},
    {  56,  69,  81,  94},
    {  53,  65,  77,  89},
    {  51,  62,  73,  85},
    {  48,  59,  69,  80},
    {  46,  56,  66,  76},
    {  43,  53,  63,  72},
    {  41,  50,  59,  69},
    {  39,  48,  56,  65},
    {  37,  45,  54,  62},
    {  35,  43,  51,  59},
    {  33,  41,  48,  56},
    {  32,  39,  46,  53},
    {  30,  37,  43,  50},
    {  29,  35,  41,  48},
    {  27,  33,  39,  45},
    {  26,  31,  37,  43},
    {  24,  30,  35,  41},
    {  23,  28,  33,  39},
    {  22,  27,  32,  37},
    {  21,  26,  30,  35},
    {  20,  24,  29,  33},
    {  19,  23,  27,  31},
    {  18,  22,  26,  30},
    {  17,  21,  25,  28},
    {  16,  20,  23,  27},
    {  15,  19,  22,  25},
    {  14,  18,  21,  24},
    {  14,  17,  20,  23},
    {  13,  16,  19,  22},
    {  12,  15,  18,  21},
    {  12,  14,  17,  20},
    {  11,  14,  16,  19},
    {  11,  13,  15,  18},
    {  10,  12,  15,  17},
    {  10,  12,  14,  16},
    {   9,  11,  13,  15},
    {   9,  11,  12,  14},
    {   8,  10,  12,  14},
    {   8,   9,  11,  13},
    {   7,   9,  11,  12},
    {   7,   9,  10,  12},
    {   7,   8,  10,  11},
    {   6,   8,   9,  11},
    {   6,   7,   9,  10},
    {   6,   7,   8,   9},
    {   2,   2,   2,   2}
};
static const uint8_t qwhevc_next_mps[64] = {
1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,
    33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,
    49,50,51,52,53,54,55,56,57,58,59,60,61,62,62,63
};
static const uint8_t qwhevc_next_lps[64] = {
0,0,1,2,2,4,4,5,6,7,8,9,9,11,11,12,
    13,13,15,15,16,16,18,18,19,19,21,21,22,22,23,24,
    24,25,26,26,27,27,28,29,29,30,30,30,31,32,32,33,
    33,33,34,34,35,35,35,36,36,36,37,37,37,38,38,63
};


static long qw_cabac_bin_index = 0;
static unsigned qw_cabac_hash = 2166136261u;
static long qw_cabac_fl_index = 0;
static unsigned qw_cabac_pre_range = 0;
static unsigned qw_cabac_pre_value = 0;
static long qw_cabac_hash_count = 0;
static const char *qw_cabac_tag = "-";
void qwhevc_cabac_set_tag(const char *tag) { qw_cabac_tag = tag ? tag : "-"; }
long qwhevc_cabac_bin_count(void) { return qw_cabac_bin_index; }
static int qw_cabac_binlog(void)
{
    static int v = -1;
    if (v < 0) v = getenv("QW_BINLOG") ? 1 : 0;
    return v;
}
static void qw_cabac_log(int is_bypass, int bit, const QwHevcCabac *c)
{
    qw_cabac_hash = (qw_cabac_hash ^ (unsigned)bit) * 16777619u;
    qw_cabac_hash = (qw_cabac_hash ^ (unsigned)c->range) * 16777619u;
    qw_cabac_hash = (qw_cabac_hash ^ (unsigned)c->value) * 16777619u;
    qw_cabac_hash = (qw_cabac_hash ^ (unsigned)is_bypass) * 16777619u;
    if (getenv("QW_BINHASH") && (++qw_cabac_hash_count % 1000 == 0))
        fprintf(stderr, "QH %ld %08x\n", qw_cabac_hash_count, qw_cabac_hash);
    if (qw_cabac_binlog())
        fprintf(stderr, "QB %ld %s tag=%s bit=%d pr=%u pv=%u r=%u v=%u bn=%d pos=%zu\n",
                qw_cabac_bin_index++, is_bypass ? "B" : "C", qw_cabac_tag, bit,
                qw_cabac_pre_range, qw_cabac_pre_value,
                c->range, c->value, c->bits_needed, c->pos);
}

void qwhevc_cabac_init(QwHevcCabac *c, const uint8_t *data, size_t size)
{
    c->data = data;
    c->size = data ? size : 0;
    c->pos = 0;
    c->range = 510;
    c->value = 0;
    c->bits_needed = 8;
    c->error = 0;
    if (c->pos < c->size) {
        c->value = (uint32_t)c->data[c->pos++] << 8;
        c->bits_needed -= 8;
    }
    if (c->pos < c->size) {
        c->value |= c->data[c->pos++];
        c->bits_needed -= 8;
    }
}

static int clip3(int lo, int hi, int v)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void qwhevc_cabac_init_ctx(uint8_t *ctx, int init_value, int slice_qp)
{
    int slope_idx = init_value >> 4;
    int inter_idx = init_value & 0xF;
    int m = slope_idx * 5 - 45;
    int n = (inter_idx << 3) - 16;
    int pre = clip3(1, 126, ((m * clip3(0, 51, slice_qp)) >> 4) + n);
    int mps = pre > 63;
    int state = mps ? pre - 64 : 63 - pre;
    if (state > 62) state = 62;
    *ctx = (uint8_t)((state << 1) | mps);
}

static void cabac_refill(QwHevcCabac *c)
{
    c->bits_needed++;
    if (c->bits_needed == 0) {
        c->bits_needed = -8;
        if (c->pos < c->size)
            c->value |= c->data[c->pos++];
    }
}

int qwhevc_cabac_bin(QwHevcCabac *c, uint8_t *ctx)
{
    uint32_t state = (uint32_t)(*ctx >> 1);
    qw_cabac_pre_range = c->range;
    qw_cabac_pre_value = c->value;
    uint32_t mps = (uint32_t)(*ctx & 1u);
    uint32_t lps;
    uint32_t scaled;
    int bit;
    if (state > 63) {
        c->error = 1;
        return 0;
    }
    if (getenv("QW_BINGO") && qw_cabac_bin_index == 51943)
        fprintf(stderr, "QBINGO state=%u mps=%u range=%u value=%u\n", state, mps,
                c->range, c->value);
    lps = qwhevc_lps_table[state][(c->range >> 6) & 3u];
    c->range -= lps;
    scaled = c->range << 7;
    if (c->value < scaled) {
        bit = (int)mps;
        *ctx = (uint8_t)((qwhevc_next_mps[state] << 1) | mps);
        if (scaled < (256u << 7)) {
            c->range = scaled >> 6;
            c->value <<= 1;
            cabac_refill(c);
        }
    } else {
        unsigned k = 0;
        c->value -= scaled;
        bit = (int)(mps ^ 1u);
        if (state == 0) mps ^= 1u;
        *ctx = (uint8_t)((qwhevc_next_lps[state] << 1) | mps);
        while ((lps << k) < 256) ++k;
        c->range = lps << k;
        c->value <<= k;
        c->bits_needed += (int)k;
        if (c->bits_needed >= 0) {
            if (c->pos < c->size)
                c->value |= (uint32_t)c->data[c->pos++] << c->bits_needed;
            c->bits_needed -= 8;
        }
    }
    qw_cabac_log(0, bit, c);
    return bit;
}

int qwhevc_cabac_bypass(QwHevcCabac *c)
{
    uint32_t scaled;
    qw_cabac_pre_range = c->range;
    qw_cabac_pre_value = c->value;
    c->value <<= 1;
    cabac_refill(c);
    scaled = c->range << 7;
    if (c->value >= scaled) {
        c->value -= scaled;
        qw_cabac_log(1, 1, c);
        return 1;
    }
    qw_cabac_log(1, 0, c);
    return 0;
}

int qwhevc_cabac_term(QwHevcCabac *c)
{
    uint32_t scaled;
    c->range -= 2;
    scaled = c->range << 7;
    if (c->value >= scaled) return 1;
    if (scaled < (256u << 7)) {
        c->range = scaled >> 6;
        c->value *= 2;
        cabac_refill(c);
    }
    return 0;
}

int qwhevc_cabac_fl_bypass(QwHevcCabac *c, int n)
{
    uint32_t scaled;
    int v;
    unsigned qw_iv = c->value;
    if (n <= 0) return 0;
    c->value <<= n;
    c->bits_needed += n;
    if (c->bits_needed >= 0) {
        if (c->pos < c->size)
            c->value |= (uint32_t)c->data[c->pos++] << c->bits_needed;
        c->bits_needed -= 8;
    }
    scaled = c->range << 7;
    v = (int)(c->value / scaled);
    if (v >= (1 << n)) v = (1 << n) - 1;
    c->value -= (uint32_t)v * scaled;
    if (getenv("QW_FL")) fprintf(stderr, "QFL %ld bin=%ld n=%d iv=%u r=%u v=%d ov=%u\n",
                                  qw_cabac_fl_index++, qw_cabac_bin_index, n, qw_iv, c->range, v, c->value);
    return v;
}

int qwhevc_cabac_tu(QwHevcCabac *c, uint8_t *ctx, int c_max)
{
    int value = 0;
    while (value < c_max && qwhevc_cabac_bin(c, ctx)) value++;
    return value;
}
