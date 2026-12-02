/* OpenEXR DWA (DWAA/DWAB) decompression.
 *
 * A DWA chunk starts with eleven little-endian 64-bit counters, followed (for
 * block version 2 and later) by the channel classification rules and then the
 * packed data in this order: UNKNOWN (zlib), AC (static Huffman or zlib),
 * DC (zlib with the ZIP predict/reorder stage) and RLE (zlib + OpenEXR RLE).
 *
 * Channels are classified by their name suffix into lossy DCT (R/G/B, Y/RY/BY),
 * RLE (A) or UNKNOWN.  R/G/B triplets that share a name prefix are decoded to
 * Y'CbCr, inverse DCT'd, colour converted back to R'G'B' and finally mapped
 * from the perceptual space through a half-float lookup table.  The result is
 * the scanline block in the layout the rest of the EXR reader expects.
 *
 * The transform follows the reference decoder (scalar code paths), including
 * its half-float rounding and lookup tables. */

#include "image_internal.h"

#include "quirewise/base/compression.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DWA_COUNTER_COUNT 11u
#define DWA_COUNTER_BYTES (DWA_COUNTER_COUNT * 8u)
#define DWA_CHANNEL_LIMIT 4u
#define DWA_RULE_LIMIT 32u
#define DWA_NAME_LIMIT 64u
#define DWA_HUF_MAX_LENGTH 58u
#define DWA_SHORT_ZEROCODE_RUN 59u
#define DWA_LONG_ZEROCODE_RUN 63u
#define DWA_SHORTEST_LONG_RUN \
    (2u + DWA_LONG_ZEROCODE_RUN - DWA_SHORT_ZEROCODE_RUN)

#define DWA_SCHEME_UNKNOWN 0
#define DWA_SCHEME_LOSSY_DCT 1
#define DWA_SCHEME_RLE 2

typedef struct QwDwaRule {
    char suffix[DWA_NAME_LIMIT];
    uint8_t scheme;
    uint8_t type;
    int8_t csc_index;
    uint8_t case_insensitive;
} QwDwaRule;

typedef struct QwDwaPlan {
    const QwExrDwaChannel *channel;
    int scheme;
    int csc_index;
} QwDwaPlan;

typedef struct QwDwaPrefix {
    char prefix[DWA_NAME_LIMIT];
    size_t length;
    int index[3];
} QwDwaPrefix;

typedef struct QwDwaDecode {
    uint32_t width;
    uint32_t lines;
    size_t row_stride;
    uint8_t *destination;
    size_t base[DWA_CHANNEL_LIMIT];
    size_t bpe[DWA_CHANNEL_LIMIT];
    size_t channel_count;
    const uint16_t *ac;
    const uint16_t *ac_end;
    const uint16_t *dc;
    const uint16_t *dc_end;
} QwDwaDecode;

typedef struct QwDwaBits {
    const uint8_t *data;
    size_t size;
    size_t bit;
    size_t limit;
} QwDwaBits;

static uint16_t dwa_read_u16le(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
}

static uint32_t dwa_read_u32le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint64_t dwa_read_u64le(const uint8_t *bytes)
{
    return (uint64_t)bytes[0] | ((uint64_t)bytes[1] << 8) |
           ((uint64_t)bytes[2] << 16) | ((uint64_t)bytes[3] << 24) |
           ((uint64_t)bytes[4] << 32) | ((uint64_t)bytes[5] << 40) |
           ((uint64_t)bytes[6] << 48) | ((uint64_t)bytes[7] << 56);
}

/* IEEE half <-> single precision, round to nearest even. */
static float dwa_half_to_float(uint16_t half)
{
    uint32_t sign = (uint32_t)(half & 0x8000u) << 16u;
    uint32_t exponent = (half >> 10u) & 0x1Fu;
    uint32_t mantissa = half & 0x3FFu;
    uint32_t bits;

    if (exponent == 0u) {
        if (mantissa == 0u) {
            bits = sign;
        } else {
            uint32_t shift = 0u;
            while ((mantissa & 0x400u) == 0u) {
                mantissa <<= 1u;
                shift++;
            }
            mantissa &= 0x3FFu;
            bits = sign | ((113u - shift) << 23u) | (mantissa << 13u);
        }
    } else if (exponent == 0x1Fu) {
        bits = sign | 0x7F800000u | (mantissa << 13u);
    } else {
        bits = sign | ((exponent + 112u) << 23u) | (mantissa << 13u);
    }
    {
        float value;
        memcpy(&value, &bits, sizeof(value));
        return value;
    }
}

static uint16_t dwa_float_to_half(float value)
{
    uint32_t bits;
    uint32_t sign;
    uint32_t exponent;
    uint32_t mantissa;

    memcpy(&bits, &value, sizeof(bits));
    sign = (bits >> 16u) & 0x8000u;
    exponent = (bits >> 23u) & 0xFFu;
    mantissa = bits & 0x7FFFFFu;
    if (exponent == 0xFFu) {
        return (uint16_t)(sign | 0x7C00u | (mantissa != 0u ? 0x200u : 0u));
    }
    if (exponent == 0u) return (uint16_t)sign;
    if (exponent > 142u) return (uint16_t)(sign | 0x7C00u);
    if (exponent < 113u) {
        uint32_t shift = 113u - exponent;
        uint32_t mant = mantissa | 0x00800000u;
        uint32_t result;
        if (shift > 24u) return (uint16_t)sign;
        result = mant >> shift;
        {
            uint32_t mask = (1u << shift) - 1u;
            uint32_t remainder = mant & mask;
            uint32_t halfway = 1u << (shift - 1u);
            if (remainder > halfway ||
                (remainder == halfway && (result & 1u) != 0u)) {
                result++;
            }
        }
        return (uint16_t)(sign | result);
    }
    {
        uint32_t half_exponent = exponent - 112u;
        uint32_t half_mantissa = mantissa >> 13u;
        uint32_t remainder = mantissa & 0x1FFFu;
        if (remainder > 0x1000u ||
            (remainder == 0x1000u && (half_mantissa & 1u) != 0u)) {
            half_mantissa++;
            if (half_mantissa == 0x400u) {
                half_mantissa = 0u;
                half_exponent++;
            }
        }
        if (half_exponent >= 31u) return (uint16_t)(sign | 0x7C00u);
        return (uint16_t)(sign | (half_exponent << 10u) | half_mantissa);
    }
}

static float dwa_half_bits_to_linear(uint16_t half)
{
    float value = dwa_half_to_float(half);
    float sign = value < 0.0f ? -1.0f : 1.0f;
    float magnitude = fabsf(value);
    float result;

    if (half == 0u || (half & 0x7C00u) == 0x7C00u) return 0.0f;
    if (magnitude <= 1.0f) {
        result = powf(magnitude, 2.2f);
    } else {
        result = powf(9.02501329156f, magnitude - 1.0f);
    }
    return sign * result;
}

/* Half bits to half bits lookup, computed once from the reference formula. */
static uint16_t *dwa_linear_table(void)
{
    static uint16_t table[65536];
    static int ready;

    if (!ready) {
        unsigned index;
        for (index = 0u; index < 65536u; ++index) {
            float value = dwa_half_bits_to_linear((uint16_t)index);
            table[index] = dwa_float_to_half(value);
        }
        table[0] = 0u;
        ready = 1;
    }
    return table;
}

static int dwa_bits_get(QwDwaBits *bits)
{
    size_t byte;
    unsigned shift;

    if (bits->bit >= bits->limit) return -1;
    byte = bits->bit >> 3u;
    shift = (unsigned)(7u - (bits->bit & 7u));
    if (byte >= bits->size) return -1;
    bits->bit++;
    return (int)((bits->data[byte] >> shift) & 1u);
}

static int dwa_bits_get_count(QwDwaBits *bits, unsigned count)
{
    int value = 0;

    while (count-- > 0u) {
        int bit = dwa_bits_get(bits);
        if (bit < 0) return -1;
        value = (value << 1) | bit;
    }
    return value;
}

/* Static Huffman stream: 20-byte header, 6-bit length table with zero runs, a
 * canonical code and an 8-bit run count after the pseudo-symbol at iM. */
static int dwa_huf_decode(const uint8_t *source,
                          size_t source_size,
                          uint16_t *out,
                          size_t out_count)
{
    uint32_t im;
    uint32_t i_max;
    uint32_t table_length;
    uint32_t bit_count;
    uint32_t symbol_count;
    uint8_t *lengths = NULL;
    uint64_t counts[DWA_HUF_MAX_LENGTH + 1u];
    uint64_t base[DWA_HUF_MAX_LENGTH + 1u];
    uint32_t start[DWA_HUF_MAX_LENGTH + 1u];
    uint32_t position[DWA_HUF_MAX_LENGTH + 1u];
    uint32_t *symbols = NULL;
    QwDwaBits bits;
    size_t written = 0u;
    uint32_t code;
    int ok = 0;

    if (source_size < 20u) return 0;
    im = dwa_read_u32le(source);
    i_max = dwa_read_u32le(source + 4u);
    table_length = dwa_read_u32le(source + 8u);
    bit_count = dwa_read_u32le(source + 12u);
    if (im > i_max || i_max >= 65537u) return 0;
    if ((size_t)20u + (size_t)table_length > source_size) return 0;
    if (((size_t)bit_count + 7u) / 8u >
        source_size - 20u - (size_t)table_length) {
        return 0;
    }
    symbol_count = i_max - im + 1u;
    lengths = (uint8_t *)calloc(symbol_count, 1u);
    symbols = (uint32_t *)malloc((size_t)symbol_count * sizeof(uint32_t));
    if (lengths == NULL || symbols == NULL) goto done;

    {
        QwDwaBits table;
        uint32_t index = 0u;
        table.data = source + 20u;
        table.size = table_length;
        table.bit = 0u;
        table.limit = (size_t)table_length * 8u;
        while (index < symbol_count) {
            uint32_t length = (uint32_t)dwa_bits_get_count(&table, 6u);
            uint32_t run = 0u;
            if ((int32_t)length < 0) goto done;
            if (length == DWA_LONG_ZEROCODE_RUN) {
                int extra = dwa_bits_get_count(&table, 8u);
                if (extra < 0) goto done;
                run = (uint32_t)extra + DWA_SHORTEST_LONG_RUN;
            } else if (length >= DWA_SHORT_ZEROCODE_RUN) {
                run = length - DWA_SHORT_ZEROCODE_RUN + 2u;
            } else if (length > DWA_HUF_MAX_LENGTH) {
                goto done;
            }
            if (run != 0u) {
                if (run > symbol_count - index) goto done;
                index += run;
            } else {
                lengths[index] = (uint8_t)length;
                index++;
            }
        }
    }

    memset(counts, 0, sizeof(counts));
    for (code = 0u; code < symbol_count; ++code) {
        counts[lengths[code]]++;
    }
    {
        uint64_t next = 0u;
        int length;
        for (length = (int)DWA_HUF_MAX_LENGTH; length > 0; --length) {
            uint64_t following = (next + counts[length]) >> 1u;
            base[length] = next;
            next = following;
        }
    }
    {
        uint32_t cursor = 0u;
        int length;
        for (length = 1; length <= (int)DWA_HUF_MAX_LENGTH; ++length) {
            start[length] = cursor;
            position[length] = cursor;
            cursor += (uint32_t)counts[length];
        }
        for (code = 0u; code < symbol_count; ++code) {
            uint32_t symbol_length = lengths[code];
            if (symbol_length != 0u) {
                symbols[position[symbol_length]++] = im + code;
            }
        }
    }

    bits.data = source + 20u + table_length;
    bits.size = source_size - 20u - (size_t)table_length;
    bits.bit = 0u;
    bits.limit = bit_count;
    while (written < out_count) {
        uint64_t code_value = 0u;
        uint32_t length;
        uint32_t symbol = 0u;
        int found = 0;
        for (length = 1u; length <= DWA_HUF_MAX_LENGTH; ++length) {
            int bit = dwa_bits_get(&bits);
            if (bit < 0) goto done;
            code_value = (code_value << 1u) | (uint64_t)bit;
            if (counts[length] != 0u && code_value >= base[length] &&
                code_value < base[length] + counts[length]) {
                symbol = symbols[start[length] +
                                 (uint32_t)(code_value - base[length])];
                found = 1;
                break;
            }
        }
        if (!found) goto done;
        if (symbol == i_max) {
            int count = dwa_bits_get_count(&bits, 8u);
            uint16_t previous;
            if (count < 0 || written == 0u ||
                (size_t)count > out_count - written) {
                goto done;
            }
            previous = out[written - 1u];
            while (count-- > 0) out[written++] = previous;
        } else if (symbol > 65535u) {
            goto done;
        } else {
            out[written++] = (uint16_t)symbol;
        }
    }
    ok = 1;

done:
    free(lengths);
    free(symbols);
    return ok;
}

/* OpenEXR RLE: negative control is a literal run, non-negative repeats. */
static int dwa_rle_decode(const uint8_t *source,
                          size_t source_size,
                          uint8_t *destination,
                          size_t destination_size)
{
    size_t input = 0u;
    size_t output = 0u;

    while (input < source_size) {
        int control = (int)(int8_t)source[input++];
        if (control < 0) {
            size_t length = (size_t)(-control);
            if (length > source_size - input ||
                length > destination_size - output) {
                return 0;
            }
            memcpy(destination + output, source + input, length);
            input += length;
            output += length;
        } else {
            size_t length = (size_t)control + 1u;
            if (input >= source_size || length > destination_size - output) {
                return 0;
            }
            memset(destination + output, source[input], length);
            input += 1u;
            output += length;
        }
    }
    return output == destination_size;
}

/* The ZIP stage used for DC: delta decode, then undo the even/odd split. */
static int dwa_zip_reconstruct(uint8_t *data, size_t size)
{
    uint8_t *temp;
    size_t half;
    size_t index;
    uint8_t previous;

    if (size == 0u) return 1;
    temp = (uint8_t *)malloc(size);
    if (temp == NULL) return 0;
    previous = data[0];
    for (index = 1u; index < size; ++index) {
        previous = (uint8_t)(previous +
                             (uint8_t)(int8_t)(data[index] - 0x80u));
        data[index] = previous;
    }
    memcpy(temp, data, size);
    half = (size + 1u) / 2u;
    for (index = 0u; index < size; ++index) {
        data[index] = (index & 1u) == 0u ? temp[index / 2u]
                                         : temp[half + index / 2u];
    }
    free(temp);
    return 1;
}

static const uint8_t dwa_zigzag[64] = {
    0u,  1u,  5u,  6u,  14u, 15u, 27u, 28u, 2u,  4u,  7u,  13u, 16u,
    26u, 29u, 42u, 3u,  8u,  12u, 17u, 25u, 30u, 41u, 43u, 9u,  11u,
    18u, 24u, 31u, 40u, 44u, 53u, 10u, 19u, 23u, 32u, 39u, 45u, 52u,
    54u, 20u, 22u, 33u, 38u, 46u, 51u, 55u, 60u, 21u, 34u, 37u, 47u,
    50u, 56u, 59u, 61u, 35u, 36u, 48u, 49u, 57u, 58u, 62u, 63u};

static void dwa_from_zigzag(const uint16_t *source, float *destination)
{
    unsigned index;
    for (index = 0u; index < 64u; ++index) {
        destination[index] = dwa_half_to_float(source[dwa_zigzag[index]]);
    }
}

/* Inverse 8x8 DCT.  The reference decoder dispatches to its SSE2 variant on
 * x86-64, which uses the rounded coefficient literals below and accumulates
 * lane-wise.  Reproducing that order keeps the decoded half floats identical
 * to the oracle build; the scalar formulation would differ in the last bit and
 * can flip an 8-bit sample. */
static void dwa_dct_inverse(float *data, int zeroed_rows)
{
    static const float a = 3.535536e-01f;
    static const float b = 4.903927e-01f;
    static const float c = 4.619398e-01f;
    static const float d = 4.157349e-01f;
    static const float e = 2.777855e-01f;
    static const float f = 1.913422e-01f;
    static const float g = 9.754573e-02f;
    static const float column0[4] = {3.535536e-01f, 3.535536e-01f,
                                     3.535536e-01f, 3.535536e-01f};
    static const float column1[4] = {4.619398e-01f, 1.913422e-01f,
                                     -1.913422e-01f, -4.619398e-01f};
    static const float column2[4] = {3.535536e-01f, -3.535536e-01f,
                                     -3.535536e-01f, 3.535536e-01f};
    static const float column3[4] = {1.913422e-01f, -4.619398e-01f,
                                     4.619398e-01f, -1.913422e-01f};
    static const float column4[4] = {4.903927e-01f, 4.157349e-01f,
                                     2.777855e-01f, 9.754573e-02f};
    static const float column5[4] = {4.157349e-01f, -9.754573e-02f,
                                     -4.903927e-01f, -2.777855e-01f};
    static const float column6[4] = {2.777855e-01f, -4.903927e-01f,
                                     9.754573e-02f, 4.157349e-01f};
    static const float column7[4] = {9.754573e-02f, -2.777855e-01f,
                                     4.157349e-01f, -4.903927e-01f};
    int row;
    int column;

    for (row = 0; row < 8 - zeroed_rows; ++row) {
        float *r = data + row * 8;
        float out[8];
        int lane;
        for (lane = 0; lane < 4; ++lane) {
            float even = ((r[0] * column0[lane] + r[2] * column1[lane]) +
                          r[4] * column2[lane]) +
                         r[6] * column3[lane];
            float odd = ((r[1] * column4[lane] + r[3] * column5[lane]) +
                         r[5] * column6[lane]) +
                        r[7] * column7[lane];
            out[lane] = even + odd;
            out[7 - lane] = even - odd;
        }
        memcpy(r, out, sizeof(out));
    }
    for (column = 0; column < 8; ++column) {
        float in0 = data[column];
        float in1 = data[8 + column];
        float in2 = data[16 + column];
        float in3 = data[24 + column];
        float in4 = data[32 + column];
        float in5 = data[40 + column];
        float in6 = data[48 + column];
        float in7 = data[56 + column];
        float alpha0 = c * in2;
        float alpha1 = f * in2;
        float alpha2 = c * in6;
        float alpha3 = f * in6;
        float beta0 = (in1 * b + in3 * d) + (in5 * e + in7 * g);
        float beta1 = (in1 * d - in3 * g) - (in5 * b + in7 * e);
        float beta2 = (in1 * e - in3 * b) + (in5 * g + in7 * d);
        float beta3 = (in1 * g - in3 * e) + (in5 * d - in7 * b);
        float theta0 = a * (in0 + in4);
        float theta3 = a * (in0 - in4);
        float theta1 = alpha0 + alpha3;
        float theta2 = alpha1 - alpha2;
        float gamma0 = theta0 + theta1;
        float gamma1 = theta3 + theta2;
        float gamma2 = theta3 - theta2;
        float gamma3 = theta0 - theta1;
        data[column] = gamma0 + beta0;
        data[8 + column] = gamma1 + beta1;
        data[16 + column] = gamma2 + beta2;
        data[24 + column] = gamma3 + beta3;
        data[32 + column] = gamma3 - beta3;
        data[40 + column] = gamma2 - beta2;
        data[48 + column] = gamma1 - beta1;
        data[56 + column] = gamma0 - beta0;
    }
}

static void dwa_dct_inverse_dc(float *data)
{
    float value = data[0] * 3.535536e-01f * 3.535536e-01f;
    unsigned index;
    for (index = 0u; index < 64u; ++index) data[index] = value;
}

static void dwa_csc_inverse(float *comp0, float *comp1, float *comp2)
{
    float y = *comp0;
    float cb = *comp1;
    float cr = *comp2;

    *comp0 = y + 1.5747f * cr;
    *comp1 = y - 0.1873f * cb - 0.4682f * cr;
    *comp2 = y + 1.8556f * cb;
}

static void dwa_store_half(uint8_t *destination, uint16_t value)
{
    destination[0] = (uint8_t)(value & 0xFFu);
    destination[1] = (uint8_t)(value >> 8u);
}

static uint16_t dwa_load_half(const uint8_t *source)
{
    return (uint16_t)((uint16_t)source[0] | ((uint16_t)source[1] << 8u));
}

static uint8_t *dwa_row_pointer(const QwDwaDecode *decode, size_t channel,
                                size_t row)
{
    return decode->destination + decode->base[channel] +
           row * decode->row_stride;
}

static int dwa_unrle_ac(const uint16_t **ac_pointer,
                        const uint16_t *ac_end,
                        uint16_t *zigzag_values,
                        int *last_non_zero)
{
    const uint16_t *ac = *ac_pointer;
    int component = 1;
    int last = 0;

    while (component < 64) {
        uint16_t value;
        if (ac >= ac_end) return 0;
        value = *ac;
        if (value == 0xFF00u) {
            component = 64;
        } else if ((value >> 8u) == 0xFFu) {
            unsigned run = (unsigned)(value & 0xFFu);
            component += (run == 0u) ? 64 : (int)run;
        } else {
            last = component;
            zigzag_values[component] = value;
            component++;
        }
        ac++;
    }
    *ac_pointer = ac;
    *last_non_zero = last;
    return 1;
}

/* Decode one LOSSY_DCT channel set (one channel, or R/G/B through Y'CbCr). */
static int dwa_decode_dct_set(QwDwaDecode *decode,
                              const size_t *indices,
                              size_t component_count,
                              const uint16_t *const *linear_lut)
{
    size_t blocks_x = ((size_t)decode->width + 7u) / 8u;
    size_t blocks_y = ((size_t)decode->lines + 7u) / 8u;
    size_t leftover_x = decode->width - (blocks_x - 1u) * 8u;
    size_t leftover_y = decode->lines - (blocks_y - 1u) * 8u;
    size_t full_blocks_x = decode->width / 8u;
    size_t block_count = blocks_x * blocks_y;
    const uint16_t *ac = decode->ac;
    const uint16_t *dc_cursor[DWA_CHANNEL_LIMIT];
    uint16_t *row_block = NULL;
    uint16_t zigzag_values[DWA_CHANNEL_LIMIT][64];
    float dct_data[DWA_CHANNEL_LIMIT][64];
    size_t component;
    size_t block_y;
    int ok = 0;

    if (component_count == 0u || component_count > DWA_CHANNEL_LIMIT) return 0;
    if (blocks_x > SIZE_MAX / 64u) return 0;
    if (decode->dc == NULL || decode->ac == NULL ||
        (size_t)(decode->dc_end - decode->dc) <
            block_count * component_count) {
        return 0;
    }
    row_block = (uint16_t *)calloc(component_count * blocks_x * 64u,
                                   sizeof(uint16_t));
    if (row_block == NULL) return 0;

    dc_cursor[0] = decode->dc;
    for (component = 1u; component < component_count; ++component) {
        dc_cursor[component] = dc_cursor[component - 1u] + block_count;
    }

    for (block_y = 0u; block_y < blocks_y; ++block_y) {
        size_t max_y = block_y == blocks_y - 1u ? leftover_y : 8u;
        size_t block_x;

        for (block_x = 0u; block_x < blocks_x; ++block_x) {
            int block_is_constant = 1;

            for (component = 0u; component < component_count; ++component) {
                int last_non_zero = 0;
                memset(zigzag_values[component], 0,
                       sizeof(zigzag_values[component]));
                zigzag_values[component][0] = *dc_cursor[component]++;
                if (!dwa_unrle_ac(&ac, decode->ac_end,
                                  zigzag_values[component], &last_non_zero)) {
                    goto done;
                }
                if (last_non_zero == 0) {
                    dct_data[component][0] =
                        dwa_half_to_float(zigzag_values[component][0]);
                    dwa_dct_inverse_dc(dct_data[component]);
                } else {
                    int zeroed_rows;
                    block_is_constant = 0;
                    dwa_from_zigzag(zigzag_values[component],
                                    dct_data[component]);
                    if (last_non_zero < 2) {
                        zeroed_rows = 7;
                    } else if (last_non_zero < 3) {
                        zeroed_rows = 6;
                    } else if (last_non_zero < 9) {
                        zeroed_rows = 5;
                    } else if (last_non_zero < 10) {
                        zeroed_rows = 4;
                    } else if (last_non_zero < 20) {
                        zeroed_rows = 3;
                    } else if (last_non_zero < 21) {
                        zeroed_rows = 2;
                    } else if (last_non_zero < 35) {
                        zeroed_rows = 1;
                    } else {
                        zeroed_rows = 0;
                    }
                    dwa_dct_inverse(dct_data[component], zeroed_rows);
                }
            }

            if (component_count == 3u) {
                if (!block_is_constant) {
                    size_t index;
                    for (index = 0u; index < 64u; ++index) {
                        dwa_csc_inverse(&dct_data[0][index],
                                        &dct_data[1][index],
                                        &dct_data[2][index]);
                    }
                } else {
                    dwa_csc_inverse(&dct_data[0][0], &dct_data[1][0],
                                    &dct_data[2][0]);
                }
            }

            for (component = 0u; component < component_count; ++component) {
                uint16_t *destination =
                    row_block + (component * blocks_x + block_x) * 64u;
                if (!block_is_constant) {
                    size_t index;
                    for (index = 0u; index < 64u; ++index) {
                        destination[index] =
                            dwa_float_to_half(dct_data[component][index]);
                    }
                } else {
                    uint16_t value =
                        dwa_float_to_half(dct_data[component][0]);
                    size_t index;
                    for (index = 0u; index < 64u; ++index) {
                        destination[index] = value;
                    }
                }
            }
        }

        for (component = 0u; component < component_count; ++component) {
            const uint16_t *lut = linear_lut[component];
            size_t row;
            for (row = 8u * block_y; row < 8u * block_y + max_y; ++row) {
                uint8_t *destination =
                    dwa_row_pointer(decode, indices[component], row);
                size_t write_block;
                for (write_block = 0u; write_block < full_blocks_x;
                     ++write_block) {
                    const uint16_t *source =
                        row_block +
                        (component * blocks_x + write_block) * 64u +
                        (row & 7u) * 8u;
                    size_t x;
                    for (x = 0u; x < 8u; ++x) {
                        uint16_t value = source[x];
                        if (lut != NULL) value = lut[value];
                        dwa_store_half(destination, value);
                        destination += 2u;
                    }
                }
                if (full_blocks_x != blocks_x) {
                    const uint16_t *source =
                        row_block +
                        (component * blocks_x + full_blocks_x) * 64u +
                        (row & 7u) * 8u;
                    size_t x;
                    for (x = 0u; x < leftover_x; ++x) {
                        uint16_t value = *source++;
                        if (lut != NULL) value = lut[value];
                        dwa_store_half(destination, value);
                        destination += 2u;
                    }
                }
            }
        }
    }
    decode->dc += block_count * component_count;
    decode->ac = ac;
    ok = 1;

done:
    free(row_block);
    return ok;
}

static void dwa_expand_float_channel(QwDwaDecode *decode,
                                     size_t channel,
                                     size_t lines)
{
    size_t row;
    for (row = 0u; row < lines; ++row) {
        uint8_t *pointer = dwa_row_pointer(decode, channel, row);
        size_t x = decode->width;
        while (x-- > 0u) {
            uint16_t half = dwa_load_half(pointer + x * 2u);
            float value = dwa_half_to_float(half);
            uint32_t bits;
            memcpy(&bits, &value, sizeof(bits));
            pointer[x * 4u] = (uint8_t)(bits & 0xFFu);
            pointer[x * 4u + 1u] = (uint8_t)((bits >> 8u) & 0xFFu);
            pointer[x * 4u + 2u] = (uint8_t)((bits >> 16u) & 0xFFu);
            pointer[x * 4u + 3u] = (uint8_t)(bits >> 24u);
        }
    }
}

static void dwa_copy_rle_channel(QwDwaDecode *decode,
                                 size_t channel,
                                 size_t bpe,
                                 const uint8_t *planar)
{
    size_t row;
    for (row = 0u; row < decode->lines; ++row) {
        uint8_t *destination = dwa_row_pointer(decode, channel, row);
        size_t byte;
        for (byte = 0u; byte < bpe; ++byte) {
            const uint8_t *plane =
                planar + byte * (size_t)decode->width * decode->lines +
                row * (size_t)decode->width;
            size_t x;
            for (x = 0u; x < decode->width; ++x) {
                destination[x * bpe + byte] = plane[x];
            }
        }
    }
}

static void dwa_copy_unknown_channel(QwDwaDecode *decode,
                                     size_t channel,
                                     size_t bpe,
                                     const uint8_t *planar)
{
    size_t row_size = (size_t)decode->width * bpe;
    size_t row;
    for (row = 0u; row < decode->lines; ++row) {
        memcpy(dwa_row_pointer(decode, channel, row), planar + row * row_size,
               row_size);
    }
}

static const char *dwa_channel_suffix(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot != NULL ? dot + 1 : name;
}

static int dwa_rule_matches(const QwDwaRule *rule,
                            const char *suffix,
                            uint32_t type)
{
    size_t index;
    if (rule->type != type) return 0;
    if (!rule->case_insensitive) return strcmp(rule->suffix, suffix) == 0;
    for (index = 0u;; ++index) {
        int left = (unsigned char)rule->suffix[index];
        int right = (unsigned char)suffix[index];
        if (left >= 'A' && left <= 'Z') left = left - 'A' + 'a';
        if (right >= 'A' && right <= 'Z') right = right - 'A' + 'a';
        if (left != right) return 0;
        if (left == 0) return 1;
    }
}

static int dwa_read_rules(const uint8_t *source,
                          size_t size,
                          size_t *header_size,
                          QwDwaRule *rules,
                          size_t *rule_count)
{
    uint16_t rule_size;
    size_t position;
    size_t end;
    size_t count = 0u;

    if (size < 2u) return 0;
    rule_size = dwa_read_u16le(source);
    if (rule_size < 2u || (size_t)rule_size > size) return 0;
    position = 2u;
    end = rule_size;
    while (position < end) {
        QwDwaRule rule;
        size_t name_length = 0u;
        uint8_t value;
        uint8_t type;
        memset(&rule, 0, sizeof(rule));
        while (position + name_length < end &&
               source[position + name_length] != 0u) {
            if (name_length + 1u >= DWA_NAME_LIMIT) return 0;
            name_length++;
        }
        if (position + name_length >= end) return 0;
        memcpy(rule.suffix, source + position, name_length);
        rule.suffix[name_length] = '\0';
        position += name_length + 1u;
        if (end - position < 2u) return 0;
        value = source[position];
        type = source[position + 1u];
        position += 2u;
        if (count >= DWA_RULE_LIMIT) return 0;
        rule.csc_index = (int8_t)((value >> 4u) - 1);
        rule.scheme = (uint8_t)((value >> 2u) & 3u);
        rule.case_insensitive = (uint8_t)(value & 1u);
        if (rule.csc_index < -1 || rule.csc_index > 2) return 0;
        if (rule.scheme >= 3u) return 0;
        if (type > 2u) return 0;
        rule.type = type;
        rules[count++] = rule;
    }
    *header_size = (size_t)rule_size;
    *rule_count = count;
    return 1;
}

static const QwDwaRule* dwa_legacy_rules(size_t *count)
{
    /* Channel rules used by DWA block versions before 2. */
    static const QwDwaRule rules[] = {
        {"r", DWA_SCHEME_LOSSY_DCT, 1u, 0, 1},
        {"r", DWA_SCHEME_LOSSY_DCT, 2u, 0, 1},
        {"red", DWA_SCHEME_LOSSY_DCT, 1u, 0, 1},
        {"red", DWA_SCHEME_LOSSY_DCT, 2u, 0, 1},
        {"g", DWA_SCHEME_LOSSY_DCT, 1u, 1, 1},
        {"g", DWA_SCHEME_LOSSY_DCT, 2u, 1, 1},
        {"grn", DWA_SCHEME_LOSSY_DCT, 1u, 1, 1},
        {"grn", DWA_SCHEME_LOSSY_DCT, 2u, 1, 1},
        {"green", DWA_SCHEME_LOSSY_DCT, 1u, 1, 1},
        {"green", DWA_SCHEME_LOSSY_DCT, 2u, 1, 1},
        {"b", DWA_SCHEME_LOSSY_DCT, 1u, 2, 1},
        {"b", DWA_SCHEME_LOSSY_DCT, 2u, 2, 1},
        {"blu", DWA_SCHEME_LOSSY_DCT, 1u, 2, 1},
        {"blu", DWA_SCHEME_LOSSY_DCT, 2u, 2, 1},
        {"blue", DWA_SCHEME_LOSSY_DCT, 1u, 2, 1},
        {"blue", DWA_SCHEME_LOSSY_DCT, 2u, 2, 1},
        {"y", DWA_SCHEME_LOSSY_DCT, 1u, -1, 1},
        {"y", DWA_SCHEME_LOSSY_DCT, 2u, -1, 1},
        {"by", DWA_SCHEME_LOSSY_DCT, 1u, -1, 1},
        {"by", DWA_SCHEME_LOSSY_DCT, 2u, -1, 1},
        {"ry", DWA_SCHEME_LOSSY_DCT, 1u, -1, 1},
        {"ry", DWA_SCHEME_LOSSY_DCT, 2u, -1, 1},
        {"a", DWA_SCHEME_RLE, 0u, -1, 1},
        {"a", DWA_SCHEME_RLE, 1u, -1, 1},
        {"a", DWA_SCHEME_RLE, 2u, -1, 1}};
    *count = sizeof(rules) / sizeof(rules[0]);
    return rules;
}

static int dwa_add_u64(uint64_t *sum, uint64_t value)
{
    if (*sum > UINT64_MAX - value) return 0;
    *sum += value;
    return 1;
}

static int dwa_inflate(const uint8_t *source,
                       size_t source_size,
                       uint8_t *destination,
                       size_t capacity,
                       size_t *written)
{
    QwBaseCompressionInflateStatus status;

    *written = 0u;
    if (source_size == 0u) return 0;
    status = qwbase_compression_inflate_zlib_bounded(
        source, source_size, destination, capacity, written);
    return status == QWBASE_COMPRESSION_INFLATE_OK;
}

int qwimage_exr_dwa_decompress(const uint8_t *source,
                               size_t source_size,
                               uint8_t *destination,
                               size_t destination_size,
                               uint32_t width,
                               uint32_t lines,
                               const QwExrDwaChannel *channels,
                               size_t channel_count)
{
    uint64_t counters[DWA_COUNTER_COUNT];
    uint64_t version;
    uint64_t unknown_uncompressed;
    uint64_t unknown_compressed;
    uint64_t ac_compressed;
    uint64_t dc_compressed;
    uint64_t rle_compressed;
    uint64_t rle_uncompressed;
    uint64_t rle_raw;
    uint64_t ac_count;
    uint64_t dc_count;
    uint64_t ac_compression;
    uint64_t payload_size;
    size_t header_size = DWA_COUNTER_BYTES;
    size_t position;
    QwDwaRule rules[DWA_RULE_LIMIT];
    size_t rule_count = 0u;
    const QwDwaRule *active_rules;
    QwDwaPlan plan[DWA_CHANNEL_LIMIT];
    QwDwaPrefix prefixes[DWA_CHANNEL_LIMIT];
    size_t prefix_count = 0u;
    size_t csc_sets[DWA_CHANNEL_LIMIT][3];
    size_t csc_set_count = 0u;
    size_t bpe[DWA_CHANNEL_LIMIT];
    size_t base[DWA_CHANNEL_LIMIT];
    size_t row_stride = 0u;
    uint8_t *ac_bytes = NULL;
    uint16_t *ac_values = NULL;
    uint8_t *dc_bytes = NULL;
    uint8_t *rle_buffer = NULL;
    uint8_t *planar_rle = NULL;
    uint8_t *planar_unknown = NULL;
    QwDwaDecode decode;
    size_t index;
    int ok = 0;

    if (source == NULL || destination == NULL || channels == NULL ||
        channel_count == 0u || channel_count > DWA_CHANNEL_LIMIT ||
        width == 0u || lines == 0u) {
        return 0;
    }
    if (source_size < DWA_COUNTER_BYTES) return 0;
    for (index = 0u; index < DWA_COUNTER_COUNT; ++index) {
        counters[index] = dwa_read_u64le(source + index * 8u);
    }
    version = counters[0];
    unknown_uncompressed = counters[1];
    unknown_compressed = counters[2];
    ac_compressed = counters[3];
    dc_compressed = counters[4];
    rle_compressed = counters[5];
    rle_uncompressed = counters[6];
    rle_raw = counters[7];
    ac_count = counters[8];
    dc_count = counters[9];
    ac_compression = counters[10];
    if (version > 2u) return 0;
    if (unknown_uncompressed > SIZE_MAX || unknown_compressed > SIZE_MAX ||
        ac_compressed > SIZE_MAX || dc_compressed > SIZE_MAX ||
        rle_compressed > SIZE_MAX || rle_uncompressed > SIZE_MAX ||
        rle_raw > SIZE_MAX || ac_count > SIZE_MAX / 2u ||
        dc_count > SIZE_MAX / 2u || ac_compression > 1u) {
        return 0;
    }
    payload_size = 0u;
    if (unknown_compressed > source_size || ac_compressed > source_size ||
        dc_compressed > source_size || rle_compressed > source_size ||
        !dwa_add_u64(&payload_size, unknown_compressed) ||
        !dwa_add_u64(&payload_size, ac_compressed) ||
        !dwa_add_u64(&payload_size, dc_compressed) ||
        !dwa_add_u64(&payload_size, rle_compressed)) {
        return 0;
    }

    if (version >= 2u) {
        size_t rule_bytes = 0u;
        if (!dwa_read_rules(source + DWA_COUNTER_BYTES,
                            source_size - DWA_COUNTER_BYTES, &rule_bytes,
                            rules, &rule_count)) {
            return 0;
        }
        header_size = DWA_COUNTER_BYTES + rule_bytes;
        active_rules = rules;
    } else {
        active_rules = dwa_legacy_rules(&rule_count);
    }
    if ((uint64_t)header_size + payload_size > source_size) return 0;

    /* Classify channels. */
    memset(plan, 0, sizeof(plan));
    for (index = 0u; index < channel_count; ++index) {
        const char *suffix = dwa_channel_suffix(channels[index].name);
        size_t rule_index;
        plan[index].channel = &channels[index];
        plan[index].scheme = DWA_SCHEME_UNKNOWN;
        plan[index].csc_index = -1;
        for (rule_index = 0u; rule_index < rule_count; ++rule_index) {
            if (dwa_rule_matches(&active_rules[rule_index], suffix,
                                 channels[index].type)) {
                plan[index].scheme = active_rules[rule_index].scheme;
                if (active_rules[rule_index].csc_index >= 0) {
                    plan[index].csc_index =
                        active_rules[rule_index].csc_index;
                }
            }
        }
        if (channels[index].type == 2u) {
            bpe[index] = 4u;
        } else if (channels[index].type == 1u) {
            bpe[index] = 2u;
        } else {
            return 0;
        }
    }

    /* Group channels by name prefix to find R/G/B triplets. */
    memset(prefixes, 0, sizeof(prefixes));
    for (index = 0u; index < channel_count; ++index) {
        const char *name = channels[index].name;
        const char *suffix = dwa_channel_suffix(name);
        size_t length = (size_t)(suffix - name);
        size_t entry;
        size_t existing = prefix_count;
        for (entry = 0u; entry < prefix_count; ++entry) {
            if (prefixes[entry].length == length &&
                memcmp(prefixes[entry].prefix, name, length) == 0) {
                existing = entry;
                break;
            }
        }
        if (existing == prefix_count) {
            if (prefix_count >= DWA_CHANNEL_LIMIT) return 0;
            if (length >= DWA_NAME_LIMIT) return 0;
            memcpy(prefixes[existing].prefix, name, length);
            prefixes[existing].prefix[length] = '\0';
            prefixes[existing].length = length;
            prefixes[existing].index[0] = -1;
            prefixes[existing].index[1] = -1;
            prefixes[existing].index[2] = -1;
            prefix_count++;
        }
        if (plan[index].csc_index >= 0) {
            prefixes[existing].index[plan[index].csc_index] = (int)index;
        }
    }
    for (index = 0u; index < prefix_count; ++index) {
        if (prefixes[index].index[0] >= 0 && prefixes[index].index[1] >= 0 &&
            prefixes[index].index[2] >= 0) {
            csc_sets[csc_set_count][0] = (size_t)prefixes[index].index[0];
            csc_sets[csc_set_count][1] = (size_t)prefixes[index].index[1];
            csc_sets[csc_set_count][2] = (size_t)prefixes[index].index[2];
            csc_set_count++;
        }
    }

    for (index = 0u; index < channel_count; ++index) {
        base[index] = row_stride;
        row_stride += (size_t)width * bpe[index];
    }
    if (row_stride > SIZE_MAX / lines ||
        destination_size != row_stride * (size_t)lines) {
        return 0;
    }

    /* The RLE and UNKNOWN sections must hold exactly the channels they serve;
     * this also bounds the copy loops below. */
    {
        size_t unknown_needed = 0u;
        size_t rle_needed = 0u;
        for (index = 0u; index < channel_count; ++index) {
            size_t bytes = (size_t)width * lines * bpe[index];
            if (plan[index].scheme == DWA_SCHEME_UNKNOWN) {
                if (unknown_needed > SIZE_MAX - bytes) return 0;
                unknown_needed += bytes;
            } else if (plan[index].scheme == DWA_SCHEME_RLE) {
                if (rle_needed > SIZE_MAX - bytes) return 0;
                rle_needed += bytes;
            }
        }
        if (unknown_needed != unknown_uncompressed ||
            rle_needed != rle_raw ||
            (unknown_needed != 0u) != (unknown_compressed != 0u) ||
            (rle_needed != 0u) != (rle_compressed != 0u) ||
            (rle_needed != 0u) != (rle_uncompressed != 0u)) {
            return 0;
        }
    }

    /* Unpack the four packed sections. */
    position = header_size;
    if (unknown_compressed > 0u) {
        size_t written = 0u;
        if (unknown_uncompressed == 0u ||
            unknown_uncompressed > destination_size) {
            return 0;
        }
        planar_unknown = (uint8_t *)malloc((size_t)unknown_uncompressed);
        if (planar_unknown == NULL) return 0;
        if (!dwa_inflate(source + position, (size_t)unknown_compressed,
                         planar_unknown, (size_t)unknown_uncompressed,
                         &written) ||
            written != (size_t)unknown_uncompressed) {
            goto done;
        }
    } else if (unknown_uncompressed != 0u) {
        return 0;
    }
    position += (size_t)unknown_compressed;

    if (ac_compressed > 0u) {
        if (ac_count == 0u) goto done;
        ac_values = (uint16_t *)malloc((size_t)ac_count * 2u);
        if (ac_values == NULL) goto done;
        if (ac_compression == 0u) {
            if (!dwa_huf_decode(source + position, (size_t)ac_compressed,
                                ac_values, (size_t)ac_count)) {
                goto done;
            }
        } else {
            size_t written = 0u;
            size_t bytes = (size_t)ac_count * 2u;
            ac_bytes = (uint8_t *)malloc(bytes);
            if (ac_bytes == NULL) goto done;
            if (!dwa_inflate(source + position, (size_t)ac_compressed,
                             ac_bytes, bytes, &written) ||
                written != bytes) {
                goto done;
            }
            for (index = 0u; index < (size_t)ac_count; ++index) {
                ac_values[index] = dwa_read_u16le(ac_bytes + index * 2u);
            }
        }
    } else if (ac_count != 0u) {
        goto done;
    }
    position += (size_t)ac_compressed;

    if (dc_compressed > 0u) {
        size_t written = 0u;
        size_t bytes = (size_t)dc_count * 2u;
        if (dc_count == 0u) goto done;
        dc_bytes = (uint8_t *)malloc(bytes ? bytes : 1u);
        if (dc_bytes == NULL) goto done;
        if (!dwa_inflate(source + position, (size_t)dc_compressed, dc_bytes,
                         bytes, &written) ||
            written != bytes) {
            goto done;
        }
        if (!dwa_zip_reconstruct(dc_bytes, bytes)) goto done;
        {
            uint16_t *values = (uint16_t *)malloc((size_t)dc_count * 2u);
            if (values == NULL) goto done;
            for (index = 0u; index < (size_t)dc_count; ++index) {
                values[index] = dwa_read_u16le(dc_bytes + index * 2u);
            }
            free(dc_bytes);
            dc_bytes = NULL;
            decode.dc = values;
            decode.dc_end = values + dc_count;
            /* The values buffer is released by the caller-side cleanup below;
             * stash it in dc_bytes so the single exit frees it. */
            dc_bytes = (uint8_t *)values;
        }
    } else if (dc_count != 0u) {
        goto done;
    } else {
        decode.dc = NULL;
        decode.dc_end = NULL;
    }
    position += (size_t)dc_compressed;

    if (rle_raw > 0u) {
        size_t written = 0u;
        if (rle_compressed == 0u || rle_uncompressed == 0u ||
            rle_raw > destination_size) {
            goto done;
        }
        rle_buffer = (uint8_t *)malloc((size_t)rle_uncompressed);
        planar_rle = (uint8_t *)malloc((size_t)rle_raw);
        if (rle_buffer == NULL || planar_rle == NULL) goto done;
        if (!dwa_inflate(source + position, (size_t)rle_compressed,
                         rle_buffer, (size_t)rle_uncompressed, &written) ||
            written != (size_t)rle_uncompressed) {
            goto done;
        }
        if (!dwa_rle_decode(rle_buffer, (size_t)rle_uncompressed,
                            planar_rle, (size_t)rle_raw)) {
            goto done;
        }
    } else if (rle_compressed != 0u || rle_uncompressed != 0u) {
        goto done;
    }

    decode.width = width;
    decode.lines = lines;
    decode.row_stride = row_stride;
    decode.destination = destination;
    decode.channel_count = channel_count;
    for (index = 0u; index < channel_count; ++index) {
        decode.base[index] = base[index];
        decode.bpe[index] = bpe[index];
    }
    decode.ac = ac_values;
    decode.ac_end = ac_values != NULL ? ac_values + ac_count : NULL;

    /* Colour-converted triplets first, then the remaining channels. */
    for (index = 0u; index < csc_set_count; ++index) {
        size_t indices[3];
        const uint16_t *luts[3];
        size_t component;
        indices[0] = csc_sets[index][0];
        indices[1] = csc_sets[index][1];
        indices[2] = csc_sets[index][2];
        for (component = 0u; component < 3u; ++component) {
            if (plan[indices[component]].scheme != DWA_SCHEME_LOSSY_DCT) {
                goto done;
            }
            luts[component] = dwa_linear_table();
        }
        if (!dwa_decode_dct_set(&decode, indices, 3u, luts)) goto done;
        for (component = 0u; component < 3u; ++component) {
            if (plan[indices[component]].channel->type == 2u) {
                dwa_expand_float_channel(&decode, indices[component], lines);
            }
        }
    }

    {
        const uint8_t *unknown_cursor = planar_unknown;
        const uint8_t *rle_cursor = planar_rle;
        for (index = 0u; index < channel_count; ++index) {
            size_t member;
            int in_set = 0;
            for (member = 0u; member < csc_set_count; ++member) {
                if (csc_sets[member][0] == index ||
                    csc_sets[member][1] == index ||
                    csc_sets[member][2] == index) {
                    in_set = 1;
                }
            }
            if (in_set) continue;
            if (plan[index].scheme == DWA_SCHEME_LOSSY_DCT) {
                size_t indices[1];
                const uint16_t *luts[1];
                indices[0] = index;
                if (plan[index].channel->p_linear != 0u) {
                    luts[0] = NULL;
                } else {
                    luts[0] = dwa_linear_table();
                }
                if (!dwa_decode_dct_set(&decode, indices, 1u, luts)) {
                    goto done;
                }
                if (plan[index].channel->type == 2u) {
                    dwa_expand_float_channel(&decode, index, lines);
                }
            } else if (plan[index].scheme == DWA_SCHEME_RLE) {
                if (rle_cursor == NULL) goto done;
                dwa_copy_rle_channel(&decode, index, bpe[index], rle_cursor);
                rle_cursor += (size_t)width * lines * bpe[index];
            } else {
                if (unknown_cursor == NULL) goto done;
                dwa_copy_unknown_channel(&decode, index, bpe[index],
                                         unknown_cursor);
                unknown_cursor += (size_t)width * lines * bpe[index];
            }
        }
    }
    ok = 1;

done:
    free(ac_bytes);
    free(ac_values);
    free(dc_bytes);
    free(rle_buffer);
    free(planar_rle);
    free(planar_unknown);
    return ok;
}

