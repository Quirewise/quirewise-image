/* First-party FITS decoder: 2-D primary image HDU with BITPIX 8/16/32/64 and
 * IEEE float -32/-64. The physical value is raw*BSCALE+BZERO and is mapped to
 * the 8-bit range by the full dynamic range of the storage type; FITS rows are
 * stored bottom-up, so the output is flipped to the top-down page order. */

#include "image_internal.h"

#include <stdio.h>
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define FITS_BLOCK 2880u
#define FITS_MAX_CARDS 2048u

typedef struct QwFitsInfo {
    int bitpix;
    long long naxis1;
    long long naxis2;
    long long naxis3;
    double bscale;
    double bzero;
    size_t data_offset;
} QwFitsInfo;

int qwimage_fits_probe(const void *data, size_t size)
{
    return data != NULL && size >= 80u &&
           memcmp(data, "SIMPLE  =", 9u) == 0;
}

static int fits_card_value(const char *card, const char **out)
{
    if (card[8] != '=') return 0;
    *out = card + 10;
    return 1;
}

static int fits_number(const char *text, double *out)
{
    char buffer[72];
    size_t length = 0u;
    while (length < sizeof(buffer) - 1u && text[length] != '\0' &&
           text[length] != '/') {
        buffer[length] = text[length];
        length++;
    }
    buffer[length] = '\0';
    if (length == 0u) return 0;
    *out = strtod(buffer, NULL);
    return 1;
}

static int fits_parse_header(const uint8_t *bytes, size_t size,
                             QwFitsInfo *info)
{
    size_t position = 0u;
    size_t card_index = 0u;
    int have_simple = 0;
    int have_bitpix = 0;
    int have_axis = 0;
    int have_naxis1 = 0;
    int have_naxis2 = 0;
    if (!bytes || !info || size < FITS_BLOCK ||
        memcmp(bytes, "SIMPLE  =", 9u) != 0) {
        return 0;
    }
    info->bscale = 1.0;
    info->bzero = 0.0;
    while (position + 80u <= size && card_index < FITS_MAX_CARDS) {
        char card[81];
        const char *value;
        memcpy(card, bytes + position, 80u);
        card[80] = '\0';
        position += 80u;
        card_index++;
        if (memcmp(card, "END     ", 8u) == 0) break;
        if (!fits_card_value(card, &value)) continue;
        if (memcmp(card, "SIMPLE  ", 8u) == 0) {
            while (*value == ' ') value++;
            have_simple = *value == 'T';
        } else if (memcmp(card, "BITPIX  ", 8u) == 0) {
            double number;
            if (fits_number(value, &number))
                info->bitpix = (int)number;
            have_bitpix = 1;
        } else if (memcmp(card, "NAXIS   ", 8u) == 0) {
            double number;
            if (fits_number(value, &number) && (int)number != 2 &&
                (int)number != 3) {
                return 0;
            }
            have_axis = 1;
        } else if (memcmp(card, "NAXIS1  ", 8u) == 0) {
            double number;
            if (fits_number(value, &number)) info->naxis1 = (long long)number;
            have_naxis1 = 1;
        } else if (memcmp(card, "NAXIS3  ", 8u) == 0) {
            double number;
            if (fits_number(value, &number)) info->naxis3 = (long long)number;
        } else if (memcmp(card, "NAXIS2  ", 8u) == 0) {
            double number;
            if (fits_number(value, &number)) info->naxis2 = (long long)number;
            have_naxis2 = 1;
        } else if (memcmp(card, "BSCALE  ", 8u) == 0) {
            double number;
            if (fits_number(value, &number)) info->bscale = number;
        } else if (memcmp(card, "BZERO   ", 8u) == 0) {
            double number;
            if (fits_number(value, &number)) info->bzero = number;
        }
    }
    if (!have_simple || !have_bitpix || !have_axis || !have_naxis1 ||
        !have_naxis2) {
        return 0;
    }
    info->data_offset = ((position + FITS_BLOCK - 1u) / FITS_BLOCK) * FITS_BLOCK;
    return 1;
}

static double fits_scale(const QwFitsInfo *info)
{
    if (info->bitpix > 0) {
        unsigned bits = (unsigned)info->bitpix;
        if (bits >= 64u) return 255.0 / 18446744073709551615.0;
        return 255.0 / (double)((UINT64_C(1) << bits) - 1u);
    }
    return 255.0;
}

int qwimage_fits_decode_page(const void *data, size_t size,
                             QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwFitsInfo info;
    memset(&info, 0, sizeof(info));
    size_t width;
    size_t height;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;
    size_t sample_bytes;
    size_t expected;
    double scale;
    size_t planes;
    size_t y;

    if (!out_page || !qwimage_fits_probe(data, size) ||
        !fits_parse_header(bytes, size, &info)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (info.naxis1 <= 0 || info.naxis2 <= 0) return QW_STATUS_ERR_FORMAT;
    width = (size_t)info.naxis1;
    height = (size_t)info.naxis2;
    if (width > 1000000u || height > 1000000u ||
        !qwimage_dimensions_within_limits((uint32_t)width, (uint32_t)height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (info.bitpix == 8 || info.bitpix == 16 || info.bitpix == 32 ||
        info.bitpix == 64) {
        sample_bytes = (size_t)info.bitpix / 8u;
    } else if (info.bitpix == -32) {
        sample_bytes = 4u;
    } else if (info.bitpix == -64) {
        sample_bytes = 8u;
    } else {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (info.naxis3 != 0 && info.naxis3 != 1 && info.naxis3 != 3) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    planes = info.naxis3 == 3 ? 3u : 1u;
    if (width > SIZE_MAX / height) return QW_STATUS_ERR_FORMAT;
    pixel_count = width * height;
    if (sample_bytes > SIZE_MAX / pixel_count) return QW_STATUS_ERR_FORMAT;
    expected = pixel_count * sample_bytes;
    if (planes > 1u && expected > SIZE_MAX / planes) {
        return QW_STATUS_ERR_FORMAT;
    }
    expected *= planes;
    if (info.data_offset > size || expected > size - info.data_offset) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    scale = fits_scale(&info);
    for (y = 0u; y < height; ++y) {
        size_t source_y = height - 1u - y;
        const uint8_t *row = bytes + info.data_offset +
                             source_y * width * sample_bytes;
        size_t x;
        for (x = 0u; x < width; ++x) {
            const uint8_t *sample = row + x * sample_bytes;
            double raw;
            double physical;
            double value;
            uint8_t gray;
            if (info.bitpix == 8) {
                raw = (double)sample[0];
            } else if (info.bitpix == 16) {
                raw = (double)(int16_t)(((uint16_t)sample[0] << 8) |
                                        sample[1]);
            } else if (info.bitpix == 32) {
                raw = (double)(int32_t)(((uint32_t)sample[0] << 24) |
                                        ((uint32_t)sample[1] << 16) |
                                        ((uint32_t)sample[2] << 8) |
                                        sample[3]);
            } else if (info.bitpix == 64) {
                uint64_t bits = 0u;
                int i;
                for (i = 0; i < 8; ++i) bits = (bits << 8) | sample[i];
                raw = (double)(int64_t)bits;
            } else if (info.bitpix == -32) {
                uint32_t bits = ((uint32_t)sample[0] << 24) |
                                ((uint32_t)sample[1] << 16) |
                                ((uint32_t)sample[2] << 8) | sample[3];
                float number;
                memcpy(&number, &bits, 4u);
                raw = (double)number;
            } else {
                uint64_t bits = 0u;
                double number;
                int i;
                for (i = 0; i < 8; ++i) bits = (bits << 8) | sample[i];
                memcpy(&number, &bits, 8u);
                raw = number;
            }
            physical = raw * info.bscale + info.bzero;
            value = physical * scale;
            if (!(value > 0.0) || value <= 0.0) gray = 0u;
            else if (value >= 255.0) gray = 255u;
            else gray = (uint8_t)(value + 0.5);
            if (planes == 3u) {
                /* Planar RGB: the same pixel offset in the next two planes. */
                const uint8_t *green_sample =
                    sample + pixel_count * sample_bytes;
                const uint8_t *blue_sample =
                    green_sample + pixel_count * sample_bytes;
                double channels[3];
                size_t channel;
                channels[0] = raw * info.bscale + info.bzero;
                for (channel = 0u; channel < 2u; ++channel) {
                    const uint8_t *plane_sample =
                        channel == 0u ? green_sample : blue_sample;
                    double plane_raw;
                    if (info.bitpix == 8) {
                        plane_raw = (double)plane_sample[0];
                    } else if (info.bitpix == 16) {
                        plane_raw = (double)(int16_t)(
                            ((uint16_t)plane_sample[0] << 8) |
                            plane_sample[1]);
                    } else if (info.bitpix == 32) {
                        plane_raw = (double)(int32_t)(
                            ((uint32_t)plane_sample[0] << 24) |
                            ((uint32_t)plane_sample[1] << 16) |
                            ((uint32_t)plane_sample[2] << 8) |
                            plane_sample[3]);
                    } else if (info.bitpix == -32) {
                        uint32_t bits = ((uint32_t)plane_sample[0] << 24) |
                                        ((uint32_t)plane_sample[1] << 16) |
                                        ((uint32_t)plane_sample[2] << 8) |
                                        plane_sample[3];
                        float number;
                        memcpy(&number, &bits, 4u);
                        plane_raw = (double)number;
                    } else if (info.bitpix == -64) {
                        uint64_t bits = 0u;
                        double number;
                        int i;
                        for (i = 0; i < 8; ++i) {
                            bits = (bits << 8) | plane_sample[i];
                        }
                        memcpy(&number, &bits, 8u);
                        plane_raw = number;
                    } else {
                        uint64_t bits = 0u;
                        int i;
                        for (i = 0; i < 8; ++i) {
                            bits = (bits << 8) | plane_sample[i];
                        }
                        plane_raw = (double)(int64_t)bits;
                    }
                    channels[channel + 1u] =
                        plane_raw * info.bscale + info.bzero;
                }
                for (channel = 0u; channel < 3u; ++channel) {
                    double plane_value = channels[channel] * scale;
                    uint8_t byte;
                    if (!(plane_value > 0.0)) byte = 0u;
                    else if (plane_value >= 255.0) byte = 255u;
                    else byte = (uint8_t)(plane_value + 0.5);
                    rgb[(y * width + x) * 3u + channel] = byte;
                }
            } else {
                rgb[(y * width + x) * 3u] = gray;
                rgb[(y * width + x) * 3u + 1u] = gray;
                rgb[(y * width + x) * 3u + 2u] = gray;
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