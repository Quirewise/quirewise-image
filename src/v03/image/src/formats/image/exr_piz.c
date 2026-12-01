/* OpenEXR PIZ decompression: 16-bit wavelet transform plus a canonical
 * Huffman code with run-length escape, ported from the reference decoding
 * sequence (reverse LUT, Huffman payload, inverse wavelet, LUT apply). */

#include "image_internal.h"

#include "quirewise/base/compression.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PIZ_HUF_ENCBITS 16
#define PIZ_HUF_DECBITS 14
#define PIZ_HUF_ENCSIZE ((1u << PIZ_HUF_ENCBITS) + 1u)
#define PIZ_HUF_DECSIZE (1u << PIZ_HUF_DECBITS)
#define PIZ_BITMAP_SIZE 8192u
#define PIZ_MAX_TABLE_BITS 58u

#define PIZ_SHORT_ZEROCODE_RUN 59u
#define PIZ_LONG_ZEROCODE_RUN 63u
#define PIZ_SHORTEST_LONG_RUN (2u + PIZ_LONG_ZEROCODE_RUN - PIZ_SHORT_ZEROCODE_RUN)
#define PIZ_LONGEST_LONG_RUN (255u + PIZ_SHORTEST_LONG_RUN)

typedef struct QwPizBits {
    const uint8_t *data;
    size_t size;
    size_t position; /* in bytes */
    unsigned bit;    /* 0..7, next bit index within the byte */
    int eof;
} QwPizBits;

static void piz_bits_init(QwPizBits *bits, const uint8_t *data, size_t size)
{
    bits->data = data;
    bits->size = size;
    bits->position = 0u;
    bits->bit = 0u;
    bits->eof = 0;
}

static unsigned piz_get_bit(QwPizBits *bits)
{
    unsigned value;
    if (bits->position >= bits->size) {
        bits->eof = 1;
        return 0u;
    }
    value = (unsigned)((bits->data[bits->position] >> (7u - bits->bit)) & 1u);
    bits->bit++;
    if (bits->bit == 8u) {
        bits->bit = 0u;
        bits->position++;
    }
    return value;
}

static uint32_t piz_get_bits(QwPizBits *bits, unsigned count)
{
    uint32_t value = 0u;
    unsigned index;
    for (index = 0u; index < count; ++index) {
        value = (value << 1u) | piz_get_bit(bits);
    }
    return value;
}

static uint32_t piz_read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint16_t piz_read_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
}

static int piz_canonical_codes(uint64_t *codes, uint32_t im, uint32_t iM)
{
    uint64_t counts[PIZ_MAX_TABLE_BITS + 1u];
    uint64_t code;
    uint32_t index;
    memset(counts, 0, sizeof(counts));
    for (index = im; index <= iM; ++index) {
        uint64_t length = codes[index] & 63u;
        if (length > PIZ_MAX_TABLE_BITS) return 0;
        counts[length]++;
    }
    code = 0;
    for (index = PIZ_MAX_TABLE_BITS; index > 0u; --index) {
        uint64_t next = (code + counts[index]) >> 1u;
        counts[index] = code;
        code = next;
    }
    for (index = im; index <= iM; ++index) {
        uint64_t length = codes[index] & 63u;
        if (length > 0u) {
            codes[index] = length | (counts[length]++ << 6u);
        }
    }
    return 1;
}

/* Decodes the Huffman table and the coefficient stream. */
static int piz_huffman_decode(const uint8_t *source, size_t source_size,
                              uint16_t *out, size_t out_count)
{
    uint32_t table_size;
    uint32_t im;
    uint32_t iM;
    uint32_t nbits;
    size_t position = 0u;
    uint64_t *codes;
    QwPizBits bits;
    size_t written = 0u;
    uint32_t rlc;

    if (source_size < 24u) {
        return 0;
    }
    table_size = piz_read_u32(source);
    im = piz_read_u32(source + 4u);
    iM = piz_read_u32(source + 8u);
    nbits = piz_read_u32(source + 16u);
    (void)table_size;
    if (im >= PIZ_HUF_ENCSIZE || iM >= PIZ_HUF_ENCSIZE || im > iM) {
        return 0;
    }
    position = 24u;
    codes = (uint64_t *)calloc(PIZ_HUF_ENCSIZE, sizeof(*codes));
    if (codes == NULL) return 0;
    /* Unpack the 6-bit length table. */
    {
        QwPizBits table;
        piz_bits_init(&table, source + position, source_size - position);
        {
            uint32_t index;
            for (index = im; index <= iM; ++index) {
                uint32_t length = piz_get_bits(&table, 6u);
                codes[index] = length;
                if (length == PIZ_LONG_ZEROCODE_RUN) {
                    uint32_t run = piz_get_bits(&table, 8u) +
                                   PIZ_SHORTEST_LONG_RUN;
                    if (index + run > iM + 1u) {
                        free(codes);
                        return 0;
                    }
                    while (run-- > 0u) codes[index++] = 0u;
                    index--;
                } else if (length >= PIZ_SHORT_ZEROCODE_RUN) {
                    uint32_t run = length - PIZ_SHORT_ZEROCODE_RUN + 2u;
                    if (index + run > iM + 1u) {
                        free(codes);
                        return 0;
                    }
                    while (run-- > 0u) codes[index++] = 0u;
                    index--;
                }
                if (table.eof) {
                    free(codes);
                    return 0;
                }
            }
        }
        position += (table.position + (table.bit ? 1u : 0u));
        if (position > source_size) {
            free(codes);
            return 0;
        }
    }
    if (!piz_canonical_codes(codes, im, iM)) {
        free(codes);
        return 0;
    }
    rlc = iM;
    piz_bits_init(&bits, source + position, source_size - position);
    {
        /* Hash map from (length, code) to symbol. */
        size_t map_size = 1u << 17;
        uint64_t *map_keys = (uint64_t *)calloc(map_size, sizeof(*map_keys));
        uint8_t *map_lengths = (uint8_t *)calloc(map_size, 1u);
        uint32_t *map_values = (uint32_t *)malloc(map_size *
                                                 sizeof(*map_values));
        uint8_t *map_used = (uint8_t *)calloc(map_size, 1u);
        uint32_t index;
        if (map_keys == NULL || map_lengths == NULL ||
            map_values == NULL || map_used == NULL) {
            free(map_keys);
            free(map_lengths);
            free(map_values);
            free(map_used);
            free(codes);
            return 0;
        }
        for (index = im; index <= iM; ++index) {
            uint32_t length = (uint32_t)(codes[index] & 63u);
            uint64_t code;
            size_t slot;
            if (length == 0u) continue;
            code = codes[index] >> 6u;
            slot = (size_t)((code * 1099511628211u + length) & (map_size - 1u));
            while (map_used[slot]) {
                slot = (slot + 1u) & (map_size - 1u);
            }
            map_used[slot] = 1u;
            map_keys[slot] = code;
            map_lengths[slot] = (uint8_t)length;
            map_values[slot] = index;
        }
        while (written < out_count) {
            uint32_t length = 0u;
            uint64_t code = 0u;
            uint32_t symbol = 0u;
            int found = 0;
            while (length < PIZ_MAX_TABLE_BITS) {
                size_t slot;
                code = (code << 1u) | piz_get_bit(&bits);
                length++;
                if (bits.eof) break;
                slot = (size_t)((code * 1099511628211u + length) &
                                (map_size - 1u));
                while (map_used[slot]) {
                    if (map_lengths[slot] == length && map_keys[slot] == code) {
                        symbol = map_values[slot];
                        found = 1;
                        break;
                    }
                    slot = (slot + 1u) & (map_size - 1u);
                }
                if (found) break;
            }
            if (!found) {
                free(map_keys);
                free(map_lengths);
                free(map_values);
                free(map_used);
                free(codes);
                return 0;
            }
            if (written < 8u) {
            }
            if (symbol == rlc) {
                uint32_t count = piz_get_bits(&bits, 8u);
                uint16_t previous;
                if (bits.eof || written == 0u ||
                    (size_t)count > out_count - written) {
                    free(map_keys);
                    free(map_values);
                    free(map_used);
                    free(codes);
                    return 0;
                }
                previous = out[written - 1u];
                while (count-- > 0u) out[written++] = previous;
            } else {
                out[written++] = (uint16_t)symbol;
            }
        }
        free(map_keys);
        free(map_lengths);
        free(map_values);
        free(map_used);
    }
    free(codes);
    (void)nbits;
    return 1;
}

static void piz_wdec14(uint16_t l, uint16_t h, uint16_t *a, uint16_t *b)
{
    int16_t ls = (int16_t)l;
    int16_t hs = (int16_t)h;
    int hi = (int)hs;
    int ai = (int)ls + (hi & 1) + (hi >> 1);
    *a = (uint16_t)(int16_t)ai;
    *b = (uint16_t)(int16_t)(ai - hi);
}

static void piz_wdec16(uint16_t l, uint16_t h, uint16_t *a, uint16_t *b)
{
    int m = (int)l;
    int d = (int)h;
    int bb = (m - (d >> 1)) & 0xFFFF;
    int aa = (d + bb - 32768) & 0xFFFF;
    *b = (uint16_t)bb;
    *a = (uint16_t)aa;
}

static void piz_wavelet_decode(uint16_t *data, size_t nx, size_t ox,
                               size_t ny, size_t oy, uint16_t maxval)
{
    int use14 = maxval < (1u << 14);
    size_t n = nx > ny ? ny : nx;
    size_t p = 1u;
    size_t p2;

    while (p <= n) p <<= 1u;
    p >>= 1u;
    p2 = p;
    p >>= 1u;
    while (p >= 1u) {
        size_t oy1 = oy * p;
        size_t oy2 = oy * p2;
        size_t ox1 = ox * p;
        size_t ox2 = ox * p2;
        size_t py;
        for (py = 0u; py <= oy * (ny - p2); py += oy2) {
            size_t px;
            size_t ex = py + ox * (nx - p2);
            for (px = py; px <= ex; px += ox2) {
                size_t p01 = px + ox1;
                size_t p10 = px + oy1;
                size_t p11 = p10 + ox1;
                uint16_t i00;
                uint16_t i01;
                uint16_t i10;
                uint16_t i11;
                if (use14) {
                    piz_wdec14(data[px], data[p10], &i00, &i10);
                    piz_wdec14(data[p01], data[p11], &i01, &i11);
                    piz_wdec14(i00, i01, &data[px], &data[p01]);
                    piz_wdec14(i10, i11, &data[p10], &data[p11]);
                } else {
                    piz_wdec16(data[px], data[p10], &i00, &i10);
                    piz_wdec16(data[p01], data[p11], &i01, &i11);
                    piz_wdec16(i00, i01, &data[px], &data[p01]);
                    piz_wdec16(i10, i11, &data[p10], &data[p11]);
                }
            }
            if (nx & p) {
                size_t p10 = px + oy1;
                uint16_t i00;
                if (use14) {
                    piz_wdec14(data[px], data[p10], &i00, &data[p10]);
                } else {
                    piz_wdec16(data[px], data[p10], &i00, &data[p10]);
                }
                data[px] = i00;
            }
        }
        if (ny & p) {
            size_t px;
            size_t ex = py + ox * (nx - p2);
            for (px = py; px <= ex; px += ox2) {
                size_t p01 = px + ox1;
                uint16_t i00;
                if (use14) {
                    piz_wdec14(data[px], data[p01], &i00, &data[p01]);
                } else {
                    piz_wdec16(data[px], data[p01], &i00, &data[p01]);
                }
                data[px] = i00;
            }
        }
        p2 = p;
        p >>= 1u;
    }
}

int qwimage_exr_piz_decompress(const uint8_t *source, size_t source_size,
                               uint8_t *destination, size_t width,
                               size_t lines, size_t channel_count,
                               size_t sample_bytes)
{
    size_t pixel_half_size = sample_bytes == 2u ? 1u : 2u;
    size_t dsize = width * lines * channel_count * sample_bytes;
    size_t value_count;
    uint16_t *values;
    uint16_t *lut;
    uint8_t bitmap[PIZ_BITMAP_SIZE];
    size_t bitmap_size = 0u;
    uint16_t min_non_zero;
    uint16_t max_non_zero;
    uint16_t maxval;
    size_t position = 0u;
    size_t index;
    size_t channel;

    if (source == NULL || destination == NULL || source_size < 4u ||
        width == 0u || lines == 0u || channel_count == 0u ||
        dsize == 0u || dsize / sample_bytes > SIZE_MAX / sizeof(uint16_t)) {
        return 0;
    }
    min_non_zero = piz_read_u16(source);
    max_non_zero = piz_read_u16(source + 2u);
    position = 4u;
    if (max_non_zero >= PIZ_BITMAP_SIZE) {
        return 0;
    }
    memset(bitmap, 0, PIZ_BITMAP_SIZE);
    bitmap_size = (size_t)max_non_zero - min_non_zero + 1u;
    if (min_non_zero > max_non_zero ||
        bitmap_size > source_size - position ||
        (size_t)min_non_zero + bitmap_size > PIZ_BITMAP_SIZE) {
        return 0;
    }
    memcpy(bitmap + min_non_zero, source + position, bitmap_size);
    position += bitmap_size;
    value_count = dsize / 2u;
    values = (uint16_t *)malloc(value_count * sizeof(uint16_t));
    lut = (uint16_t *)malloc((size_t)PIZ_BITMAP_SIZE * 8u *
                             sizeof(uint16_t));
    if (values == NULL || lut == NULL) {
        free(values);
        free(lut);
        return 0;
    }
    /* Reverse lookup table of the values present in the bitmap. */
    {
        size_t count = 0u;
        for (index = 0u; index < (size_t)PIZ_BITMAP_SIZE * 8u; ++index) {
            if (index == 0u ||
                (bitmap[index >> 3u] & (uint8_t)(1u << (index & 7u))) != 0u) {
                lut[count++] = (uint16_t)index;
            }
        }
        maxval = (uint16_t)(count - 1u);
    }
    if (!piz_huffman_decode(source + position, source_size - position,
                            values, value_count)) {
        free(values);
        free(lut);
        return 0;
    }
    {
        uint16_t *cursor = values;
        for (channel = 0u; channel < channel_count; ++channel) {
            size_t plane;
            for (plane = 0u; plane < pixel_half_size; ++plane) {
                piz_wavelet_decode(cursor + plane, width, pixel_half_size,
                                   lines, width * pixel_half_size, maxval);
            }
            cursor += width * lines * pixel_half_size;
        }
    }
    for (index = 0u; index < value_count; ++index) {
        values[index] = lut[values[index]];
    }
    /* Reorder the per-channel planes into row-major channel-interleaved
     * samples. */
    {
        uint8_t *out = destination;
        size_t row;
        for (row = 0u; row < lines; ++row) {
            size_t channel_index = 0u;
            for (channel = 0u; channel < channel_count; ++channel) {
                uint16_t *in = values +
                               channel_index * width * lines +
                               row * width * pixel_half_size;
                memcpy(out, in, width * 2u * pixel_half_size);
                out += width * 2u * pixel_half_size;
                channel_index += pixel_half_size;
            }
        }
    }
    free(values);
    free(lut);
    return 1;
}