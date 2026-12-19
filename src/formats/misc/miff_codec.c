#include "image_internal.h"

#include "quirewise/deflate/deflate.h"
#include "quirewise/lzma/lzma.h"
#include "quirewise/bzip2/bzip2.h"
#include "quirewise/types/status.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MIFF_MAX_HEADER 65536u
#define MIFF_MAX_PIXELS 20000000u

enum {
    MIFF_COLOR_RGB = 0,
    MIFF_COLOR_GRAY = 1,
    MIFF_COLOR_CMYK = 2
};

enum {
    MIFF_COMPRESSION_NONE = 0,
    MIFF_COMPRESSION_RLE = 1,
    MIFF_COMPRESSION_ZIP = 2,
    MIFF_COMPRESSION_LZMA = 3,
    MIFF_COMPRESSION_BZIP = 4
};

typedef struct QwMiffHeader {
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t sample_bytes;
    uint32_t channels;
    int colorspace;
    int compression;
    int pseudo;
    int floating;
    uint32_t colors;
    size_t pixel_count;
    size_t pixel_offset;
} QwMiffHeader;

static int miff_space(uint8_t value)
{
    return value <= 32u;
}

static int miff_find_separator(const uint8_t *bytes,
                               size_t size,
                               size_t *header_size,
                               size_t *pixel_offset)
{
    size_t limit = size < MIFF_MAX_HEADER ? size : MIFF_MAX_HEADER;
    for (size_t i = 0u; i + 1u < limit; ++i) {
        if (bytes[i] != ':') continue;
        if (bytes[i + 1u] == 0x1au) {
            *header_size = i;
            *pixel_offset = i + 2u;
            return 1;
        }
        if (bytes[i + 1u] == '\n') {
            *header_size = i;
            *pixel_offset = i + 2u;
            return 1;
        }
        if (bytes[i + 1u] == '\r' && i + 2u < limit &&
            bytes[i + 2u] == '\n') {
            *header_size = i;
            *pixel_offset = i + 3u;
            return 1;
        }
    }
    return 0;
}

static int miff_get_value(const uint8_t *header,
                          size_t header_size,
                          const char *key,
                          char *value,
                          size_t value_capacity)
{
    size_t key_length = strlen(key);
    if (!header || !key || !value || value_capacity < 2u) return 0;
    for (size_t i = 0u; i + key_length < header_size; ++i) {
        size_t start;
        size_t length;
        if (i && !miff_space(header[i - 1u])) continue;
        if (memcmp(header + i, key, key_length) != 0 ||
            header[i + key_length] != '=') continue;
        start = i + key_length + 1u;
        if (start >= header_size || header[start] == '{') return 0;
        length = 0u;
        while (start + length < header_size &&
               !miff_space(header[start + length]) &&
               header[start + length] != '}') {
            ++length;
        }
        if (!length || length >= value_capacity) return 0;
        memcpy(value, header + start, length);
        value[length] = '\0';
        return 1;
    }
    return 0;
}

static int miff_get_dimension(const uint8_t *header,
                              size_t header_size,
                              const char *key,
                              uint32_t *out_value)
{
    char value[16];
    uint64_t number = 0u;
    if (!out_value || !miff_get_value(header, header_size, key, value,
                                      sizeof(value))) {
        return 0;
    }
    for (const unsigned char *cursor = (const unsigned char *)value;
         *cursor; ++cursor) {
        if (*cursor < '0' || *cursor > '9') return 0;
        number = number * 10u + (*cursor - '0');
        if (number > UINT32_MAX) return 0;
    }
    if (!number) return 0;
    *out_value = (uint32_t)number;
    return 1;
}

static int miff_read_header(const void *data, size_t size, QwMiffHeader *header)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t header_size;
    char value[32];
    uint32_t depth = 8u;
    uint32_t channels;
    if (!bytes || !header || size < 16u ||
        !miff_find_separator(bytes, size, &header_size, &header->pixel_offset) ||
        header_size < 14u || memcmp(bytes, "id=ImageMagick", 14u) != 0 ||
        !miff_get_dimension(bytes, header_size, "columns", &header->width) ||
        !miff_get_dimension(bytes, header_size, "rows", &header->height) ||
        !miff_get_dimension(bytes, header_size, "number-channels", &channels)) {
        return 0;
    }
    if (miff_get_value(bytes, header_size, "depth", value, sizeof(value))) {
        uint64_t parsed = 0u;
        for (const unsigned char *cursor = (const unsigned char *)value;
             *cursor; ++cursor) {
            if (*cursor < '0' || *cursor > '9') return 0;
            parsed = parsed * 10u + (*cursor - '0');
            if (parsed > UINT32_MAX) return 0;
        }
        depth = (uint32_t)parsed;
    }
    header->floating = 0;
    if (miff_get_value(bytes, header_size, "quantum:format", value,
                       sizeof(value)) &&
        strcmp(value, "floating-point") == 0) {
        header->floating = 1;
    }
    if (depth != 8u && depth != 16u && depth != 32u && depth != 64u) {
        return 0;
    }
    if (!header->floating && depth != 8u && depth != 16u) {
        return 0;
    }
    if (channels != 1u && channels != 3u && channels != 4u) return 0;
    header->depth = depth;
    header->sample_bytes = depth / 8u;
    header->channels = channels;
    header->pseudo = 0;
    header->colors = 0u;
    if (miff_get_value(bytes, header_size, "class", value, sizeof(value))) {
        if (strcmp(value, "PseudoClass") == 0) {
            header->pseudo = 1;
        } else if (strcmp(value, "DirectClass") != 0) {
            return 0;
        }
    }
    if (!miff_get_value(bytes, header_size, "colorspace", value,
                        sizeof(value))) {
        return 0;
    }
    if (strcmp(value, "sRGB") == 0 || strcmp(value, "RGB") == 0) {
        header->colorspace = MIFF_COLOR_RGB;
    } else if (strcmp(value, "Gray") == 0 ||
               strcmp(value, "Grayscale") == 0) {
        header->colorspace = MIFF_COLOR_GRAY;
    } else if (strcmp(value, "CMYK") == 0) {
        header->colorspace = MIFF_COLOR_CMYK;
    } else {
        return 0;
    }
    header->compression = MIFF_COMPRESSION_NONE;
    if (miff_get_value(bytes, header_size, "compression", value,
                       sizeof(value))) {
        if (strcmp(value, "None") == 0 || strcmp(value, "NoCompression") == 0) {
            header->compression = MIFF_COMPRESSION_NONE;
        } else if (strcmp(value, "RLE") == 0) {
            header->compression = MIFF_COMPRESSION_RLE;
        } else if (strcmp(value, "Zip") == 0) {
            header->compression = MIFF_COMPRESSION_ZIP;
        } else if (strcmp(value, "LZMA") == 0) {
            header->compression = MIFF_COMPRESSION_LZMA;
        } else if (strcmp(value, "BZip") == 0) {
            header->compression = MIFF_COMPRESSION_BZIP;
        } else {
            return 0;
        }
    }
    if (header->pseudo) {
        if (!miff_get_dimension(bytes, header_size, "colors",
                                &header->colors) ||
            header->colors == 0u ||
            header->colors > 65536u ||
            header->colorspace == MIFF_COLOR_CMYK ||
            header->compression != MIFF_COMPRESSION_NONE) {
            return 0;
        }
        /* PseudoClass stores the colormap then one index per pixel; the
         * channel count in the header describes the colormap entries. */
        {
            uint64_t pixel_count = (uint64_t)header->width * header->height;
            uint64_t colormap_channels =
                (uint64_t)header->colors *
                (header->colorspace == MIFF_COLOR_GRAY ? 1u : 3u) *
                header->sample_bytes;
            uint64_t expected = pixel_count * header->sample_bytes +
                                colormap_channels;
            if (!pixel_count || pixel_count > MIFF_MAX_PIXELS ||
                expected > SIZE_MAX ||
                expected != (uint64_t)(size - header->pixel_offset)) {
                return 0;
            }
            header->pixel_count = (size_t)pixel_count;
        }
        return 1;
    }
    if (header->colorspace == MIFF_COLOR_CMYK && channels != 4u) return 0;
    if (header->colorspace == MIFF_COLOR_GRAY && channels != 1u) return 0;
    if (header->colorspace == MIFF_COLOR_RGB && channels == 1u) return 0;
    if (header->colorspace == MIFF_COLOR_CMYK &&
        header->compression == MIFF_COMPRESSION_NONE) {
        /* 4-channel CMYK payload. */
    }
    {
        uint64_t pixel_count = (uint64_t)header->width * header->height;
        uint64_t expected = pixel_count * channels * header->sample_bytes;
        if (!pixel_count || pixel_count > MIFF_MAX_PIXELS ||
            expected > SIZE_MAX ||
            (header->compression == MIFF_COMPRESSION_NONE &&
             expected != (uint64_t)(size - header->pixel_offset))) {
            return 0;
        }
        header->pixel_count = (size_t)pixel_count;
    }
    return 1;
}

int qwimage_miff_probe(const void *data, size_t size)
{
    QwMiffHeader header;
    return miff_read_header(data, size, &header);
}

static double miff_half_to_double(uint32_t half)
{
    int sign = (int)((half >> 15u) & 1u);
    int exponent = (int)((half >> 10u) & 0x1fu);
    int mantissa = (int)(half & 0x3ffu);
    double value;
    if (exponent == 0) {
        value = (double)mantissa / 1024.0 * pow(2.0, -14.0);
    } else if (exponent == 31) {
        value = mantissa != 0 ? 0.0 : 1e30;
    } else {
        value = (1.0 + (double)mantissa / 1024.0) * pow(2.0, exponent - 15.0);
    }
    return sign ? -value : value;
}

static int miff_sample_to_byte(const uint8_t *source,
                               const QwMiffHeader *header,
                               size_t index)
{
    if (header->floating) {
        double value;
        if (header->depth == 16u) {
            uint32_t bits = ((uint32_t)source[index * 2u] << 8u) |
                            source[index * 2u + 1u];
            value = miff_half_to_double(bits);
        } else if (header->depth == 32u) {
            uint32_t bits = ((uint32_t)source[index * 4u] << 24u) |
                            ((uint32_t)source[index * 4u + 1u] << 16u) |
                            ((uint32_t)source[index * 4u + 2u] << 8u) |
                            (uint32_t)source[index * 4u + 3u];
            float single;
            memcpy(&single, &bits, sizeof(single));
            value = (double)single;
        } else {
            uint64_t bits = 0u;
            double wide;
            int byte;
            for (byte = 0; byte < 8; ++byte) {
                bits = (bits << 8u) | source[index * 8u + (size_t)byte];
            }
            memcpy(&wide, &bits, sizeof(wide));
            value = wide;
        }
        if (value < 0.0) value = 0.0;
        if (value > 1.0) value = 1.0;
        return (int)(value * 255.0 + 0.5);
    }
    if (header->sample_bytes == 1u) {
        return (int)source[index];
    }
    {
        uint32_t sample = ((uint32_t)source[index * 2u] << 8u) |
                          source[index * 2u + 1u];
        return (int)((sample * 255u + 32767u) / 65535u);
    }
}

static int miff_read_samples(const uint8_t *bytes,
                             size_t total_size,
                             const QwMiffHeader *header,
                             uint8_t **out_samples)
{
    const uint8_t *payload = bytes + header->pixel_offset;
    size_t payload_size = total_size - header->pixel_offset;
    size_t pixel_bytes = (size_t)header->channels * header->sample_bytes;
    size_t expected = header->pixel_count * pixel_bytes;
    uint8_t *samples;
    uint8_t *joined = NULL;

    if (expected == 0u) {
        return 0;
    }
    samples = (uint8_t *)malloc(expected);
    if (samples == NULL) {
        return 0;
    }
    if (header->compression == MIFF_COMPRESSION_NONE) {
        if (payload_size != expected) {
            free(samples);
            return 0;
        }
        memcpy(samples, payload, expected);
        *out_samples = samples;
        return 1;
    }
    if (header->compression == MIFF_COMPRESSION_ZIP ||
        header->compression == MIFF_COMPRESSION_LZMA ||
        header->compression == MIFF_COMPRESSION_BZIP) {
        /* Compressed payloads are a sequence of [4-byte big-endian fragment
         * length][fragment] records forming one zlib or xz stream. */
        size_t position = 0u;
        size_t joined_size = 0u;
        QwStatus ok;
        joined = (uint8_t *)malloc(payload_size ? payload_size : 1u);
        if (joined == NULL) {
            free(samples);
            return 0;
        }
        while (position + 4u <= payload_size) {
            size_t fragment =
                ((size_t)payload[position] << 24u) |
                ((size_t)payload[position + 1u] << 16u) |
                ((size_t)payload[position + 2u] << 8u) |
                (size_t)payload[position + 3u];
            position += 4u;
            if (fragment > payload_size - position) {
                if (joined != NULL) free(joined);
                free(samples);
                return 0;
            }
            memcpy(joined + joined_size, payload + position, fragment);
            joined_size += fragment;
            position += fragment;
        }
        /* Reaching the payload end exactly is required for a valid record
         * sequence. */
        if (position != payload_size) {
            if (joined != NULL) free(joined);
            free(samples);
            return 0;
        }
        if (header->compression == MIFF_COMPRESSION_LZMA) {
            ok = qwlzma_inflate_xz(joined, joined_size, samples,
                                               expected,
                                               256u * 1024u * 1024u);
            free(joined);
            if (ok != QW_STATUS_OK) {
                free(samples);
                return 0;
            }
            *out_samples = samples;
            return 1;
        }
        if (header->compression == MIFF_COMPRESSION_BZIP) {
            ok = qwbzip2_decompress(joined, joined_size, samples,
                                    expected);
            free(joined);
            if (ok != QW_STATUS_OK) {
                free(samples);
                return 0;
            }
            *out_samples = samples;
            return 1;
        }
        ok = qwdeflate_inflate_zlib(joined, joined_size, samples,
                                    expected);
        if (ok != QW_STATUS_OK && joined_size > 2u) {
            /* ImageMagick terminates MIFF Zip streams with Z_SYNC_FLUSH, so
             * the zlib trailer is missing: close the raw deflate stream with
             * an empty final stored block instead. */
            static const uint8_t final_block[5] = {0x01u, 0x00u, 0x00u, 0xffu,
                                                   0xffu};
            uint8_t *padded = (uint8_t *)malloc(joined_size - 2u +
                                                sizeof(final_block));
            if (padded != NULL) {
                memcpy(padded, joined + 2u, joined_size - 2u);
                memcpy(padded + joined_size - 2u, final_block,
                       sizeof(final_block));
                ok = qwdeflate_inflate_raw(
                    padded, joined_size - 2u + sizeof(final_block),
                    samples, expected);
                free(padded);
            }
        }
        free(joined);
        if (ok != QW_STATUS_OK) {
            free(samples);
            return 0;
        }
        *out_samples = samples;
        return 1;
    }
    {
        /* RLE: each run is the full pixel sample followed by count-1. */
        size_t produced = 0u;
        size_t position = 0u;
        while (produced < header->pixel_count) {
            unsigned int run;
            if (position + pixel_bytes + 1u > payload_size) {
                free(samples);
                return 0;
            }
            run = (unsigned int)payload[position + pixel_bytes] + 1u;
            if (run > header->pixel_count - produced) {
                free(samples);
                return 0;
            }
            for (unsigned int i = 0u; i < run; ++i) {
                memcpy(samples + produced * pixel_bytes, payload + position,
                       pixel_bytes);
                produced++;
            }
            position += pixel_bytes + 1u;
        }
        *out_samples = samples;
        return 1;
    }
}

int qwimage_miff_decode_page(const void *data, size_t size, QwPageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwMiffHeader header;
    uint8_t *samples = NULL;
    uint8_t *pixels;
    size_t output_size;
    size_t pixel_bytes;
    if (!out_page || !miff_read_header(data, size, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(out_page, 0, sizeof(*out_page));
    output_size = header.pixel_count * 3u;
    pixels = (uint8_t *)malloc(output_size);
    if (!pixels) return QW_STATUS_ERR_OUT_OF_MEMORY;
    if (header.pseudo) {
        samples = (uint8_t *)malloc(size - header.pixel_offset);
        if (samples == NULL) {
            free(pixels);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        memcpy(samples, bytes + header.pixel_offset,
               size - header.pixel_offset);
        {
            size_t colormap_channels =
                header.colorspace == MIFF_COLOR_GRAY ? 1u : 3u;
            size_t colormap_bytes = (size_t)header.colors *
                                    colormap_channels * header.sample_bytes;
            const uint8_t *colormap = samples;
            size_t index_bytes = header.sample_bytes;
            for (size_t i = 0u; i < header.pixel_count; ++i) {
                const uint8_t *raw = samples + colormap_bytes +
                                     i * index_bytes;
                uint8_t *out = pixels + i * 3u;
                uint32_t index;
                if (index_bytes == 1u) {
                    index = raw[0];
                } else {
                    index = ((uint32_t)raw[0] << 8u) | raw[1];
                }
                if (index >= header.colors) {
                    out[0] = out[1] = out[2] = 0u;
                    continue;
                }
                {
                    const uint8_t *entry =
                        colormap + (size_t)index * colormap_channels *
                                       header.sample_bytes;
                    if (header.colorspace == MIFF_COLOR_GRAY) {
                        int gray = miff_sample_to_byte(entry, &header,
                                                       0u);
                        out[0] = out[1] = out[2] = (uint8_t)gray;
                    } else {
                        out[0] = (uint8_t)miff_sample_to_byte(
                            entry, &header, 0u);
                        out[1] = (uint8_t)miff_sample_to_byte(
                            entry, &header, 1u);
                        out[2] = (uint8_t)miff_sample_to_byte(
                            entry, &header, 2u);
                    }
                }
            }
        }
        free(samples);
        out_page->data = pixels;
        out_page->size = output_size;
        out_page->kind = QW_PAGE_IMAGE_RGB24;
        out_page->width = header.width;
        out_page->height = header.height;
        return QW_STATUS_OK;
    }
    if (!miff_read_samples(bytes, size, &header, &samples)) {
        free(pixels);
        return QW_STATUS_ERR_FORMAT;
    }
    pixel_bytes = (size_t)header.channels * header.sample_bytes;
    for (size_t i = 0u; i < header.pixel_count; ++i) {
        const uint8_t *pixel = samples + i * pixel_bytes;
        uint8_t *out = pixels + i * 3u;
        if (header.colorspace == MIFF_COLOR_GRAY) {
            int gray = miff_sample_to_byte(pixel, &header, 0u);
            out[0] = out[1] = out[2] = (uint8_t)gray;
        } else if (header.colorspace == MIFF_COLOR_CMYK) {
            int c = miff_sample_to_byte(pixel, &header, 0u);
            int m = miff_sample_to_byte(pixel, &header, 1u);
            int y = miff_sample_to_byte(pixel, &header, 2u);
            int k = miff_sample_to_byte(pixel, &header, 3u);
            out[0] = (uint8_t)(((255 - c) * (255 - k)) / 255);
            out[1] = (uint8_t)(((255 - m) * (255 - k)) / 255);
            out[2] = (uint8_t)(((255 - y) * (255 - k)) / 255);
        } else {
            out[0] = (uint8_t)miff_sample_to_byte(pixel, &header,
                                                  0u);
            out[1] = (uint8_t)miff_sample_to_byte(pixel, &header,
                                                  1u);
            out[2] = (uint8_t)miff_sample_to_byte(pixel, &header,
                                                  2u);
        }
    }
    free(samples);
    out_page->data = pixels;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = header.width;
    out_page->height = header.height;
    return QW_STATUS_OK;
}