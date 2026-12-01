/* First-party VICAR decoder: ASCII label (LBLSIZE=...) followed by raster
 * data. Supports FORMAT BYTE/HALF/WORD/FULL/REAL and BSQ/BIL/BIP band
 * organisations. BYTE maps directly, wider integer formats are scaled by their
 * full range, REAL is clamped to 0..1. Labels are top-down (unlike FITS). */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define VICAR_MAX_PIXELS 20000000u
#define VICAR_MAX_LABEL (1024u * 1024u)

int qwimage_vicar_probe(const void *data, size_t size)
{
    return data != NULL && size >= 8u &&
           memcmp(data, "LBLSIZE=", 8u) == 0;
}

/* Reads a VICAR label integer ("NL=12" or "NL = 12"). */
static int vicar_label_int(const char *label, const char *key, long long *out)
{
    const char *p = label;
    size_t key_length = strlen(key);
    while (*p != '\0') {
        if (strncmp(p, key, key_length) == 0) {
            const char *q = p + key_length;
            int digits = 0;
            long long value = 0;
            while (*q == ' ') q++;
            if (*q != '=') {
                p++;
                continue;
            }
            q++;
            while (*q == ' ') q++;
            while (*q >= '0' && *q <= '9') {
                value = value * 10 + (*q - '0');
                digits++;
                q++;
            }
            if (digits) {
                *out = value;
                return 1;
            }
        }
        p++;
    }
    return 0;
}

/* Reads a quoted VICAR label string ("FORMAT='BYTE'"). */
static int vicar_label_string(const char *label, const char *key, char *out,
                              size_t capacity)
{
    const char *p = label;
    size_t key_length = strlen(key);
    while (*p != '\0') {
        if (strncmp(p, key, key_length) == 0) {
            const char *q = p + key_length;
            size_t written = 0u;
            while (*q == ' ') q++;
            if (*q != '=') {
                p++;
                continue;
            }
            q++;
            while (*q == ' ') q++;
            if (*q != '\'') return 0;
            q++;
            while (*q != '\0' && *q != '\'' && written + 1u < capacity) {
                out[written++] = *q++;
            }
            out[written] = '\0';
            return written > 0u;
        }
        p++;
    }
    return 0;
}

static double vicar_read_sample(const uint8_t *sample, int bytes,
                                int is_float)
{
    if (is_float) {
        if (bytes == 4) {
            uint32_t bits = ((uint32_t)sample[0] << 24) |
                            ((uint32_t)sample[1] << 16) |
                            ((uint32_t)sample[2] << 8) | sample[3];
            float value;
            memcpy(&value, &bits, 4u);
            return (double)value;
        } else {
            uint64_t bits = 0u;
            double value;
            int i;
            for (i = 0; i < 8; ++i) bits = (bits << 8) | sample[i];
            memcpy(&value, &bits, 8u);
            return value;
        }
    }
    if (bytes == 1) return (double)sample[0];
    if (bytes == 2) {
        return (double)(((uint32_t)sample[0] << 8) | sample[1]);
    }
    return (double)(((uint32_t)sample[0] << 24) |
                    ((uint32_t)sample[1] << 16) |
                    ((uint32_t)sample[2] << 8) | sample[3]);
}

int qwimage_vicar_decode_page(const void *data, size_t size,
                              QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    char label[VICAR_MAX_LABEL];
    long long label_size = 0;
    long long n1 = 0;
    long long n2 = 0;
    long long n3 = 0;
    long long nl = 0;
    long long ns = 0;
    long long nb = 0;
    char format[16] = "BYTE";
    char organisation[8] = "BSQ";
    size_t width;
    size_t height;
    size_t bands;
    size_t sample_bytes = 1u;
    int is_float = 0;
    int is_byte = 0;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;
    size_t band;
    size_t y;
    size_t label_length;
    size_t data_offset;

    if (!out_page || !qwimage_vicar_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (size > VICAR_MAX_LABEL) {
        label_length = VICAR_MAX_LABEL - 1u;
    } else {
        label_length = size - 1u;
    }
    memcpy(label, bytes, label_length);
    label[label_length] = '\0';
    if (!vicar_label_int(label, "LBLSIZE", &label_size) || label_size <= 0 ||
        (uint64_t)label_size > size) {
        return QW_STATUS_ERR_FORMAT;
    }
    vicar_label_string(label, "FORMAT", format, sizeof(format));
    vicar_label_string(label, "ORG", organisation, sizeof(organisation));
    vicar_label_int(label, "N1", &n1);
    vicar_label_int(label, "N2", &n2);
    vicar_label_int(label, "N3", &n3);
    vicar_label_int(label, "NL", &nl);
    vicar_label_int(label, "NS", &ns);
    vicar_label_int(label, "NB", &nb);
    width = (size_t)(n1 > 0 ? n1 : ns);
    height = (size_t)(n2 > 0 ? n2 : nl);
    bands = (size_t)(n3 > 0 ? n3 : (nb > 0 ? nb : 1));
    if (width == 0u || height == 0u || bands == 0u || bands > 4u) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (strcmp(format, "BYTE") == 0) {
        sample_bytes = 1u;
        is_byte = 1;
    } else if (strcmp(format, "HALF") == 0 || strcmp(format, "WORD") == 0) {
        sample_bytes = 2u;
    } else if (strcmp(format, "FULL") == 0) {
        sample_bytes = 4u;
    } else if (strcmp(format, "REAL") == 0) {
        sample_bytes = 4u;
        is_float = 1;
    } else if (strcmp(format, "DOUB") == 0) {
        sample_bytes = 8u;
        is_float = 1;
    } else {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if ((uint64_t)width * height > VICAR_MAX_PIXELS ||
        !qwimage_dimensions_within_limits((uint32_t)width, (uint32_t)height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (width > SIZE_MAX / height) return QW_STATUS_ERR_FORMAT;
    pixel_count = width * height;
    if (sample_bytes > SIZE_MAX / pixel_count ||
        pixel_count * sample_bytes > SIZE_MAX / bands ||
        (uint64_t)pixel_count * sample_bytes * bands >
            size - (size_t)label_size) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    data_offset = (size_t)label_size;
    for (band = 0u; band < bands; ++band) {
        for (y = 0u; y < height; ++y) {
            size_t x;
            for (x = 0u; x < width; ++x) {
                size_t index;
                const uint8_t *sample;
                double value;
                double scaled;
                uint8_t gray;
                size_t pixel = y * width + x;
                int interleaved = strcmp(organisation, "BIP") == 0;
                int per_line = strcmp(organisation, "BIL") == 0;
                if (interleaved) {
                    index = (pixel * bands + band);
                } else if (per_line) {
                    index = (y * bands + band) * width + x;
                } else {
                    index = (band * height + y) * width + x;
                }
                sample = bytes + data_offset + index * sample_bytes;
                value = vicar_read_sample(sample, (int)sample_bytes,
                                          is_float);
                if (is_byte) scaled = value;
                else if (is_float) scaled = value * 255.0;
                else if (sample_bytes == 2u) scaled = value * 255.0 / 65535.0;
                else scaled = value * 255.0 / 4294967295.0;
                if (!(scaled > 0.0)) gray = 0u;
                else if (scaled >= 255.0) gray = 255u;
                else gray = (uint8_t)(scaled + 0.5);
                if (bands >= 3u) {
                    if (band < 3u) rgb[pixel * 3u + band] = gray;
                } else {
                    rgb[pixel * 3u] = gray;
                    rgb[pixel * 3u + 1u] = gray;
                    rgb[pixel * 3u + 2u] = gray;
                }
            }
        }
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = (uint32_t)width;
    out_page->height = (uint32_t)height;
    return QW_STATUS_OK;
}