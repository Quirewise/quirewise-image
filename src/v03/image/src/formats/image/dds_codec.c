#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DDS_HEADER_SIZE 128u
#define DDS_MAX_PIXELS 20000000u

enum {
    DDS_FORMAT_DXT1 = 1,
    DDS_FORMAT_DXT3 = 2,
    DDS_FORMAT_DXT5 = 3,
    DDS_FORMAT_BC4 = 4,
    DDS_FORMAT_BC5 = 5,
    DDS_FORMAT_RGB = 6
};

typedef struct QwDdsHeader {
    uint32_t width;
    uint32_t height;
    int format;
    size_t block_bytes;
    size_t block_columns;
    size_t block_rows;
    size_t block_data_size;
    uint32_t bits;
    uint32_t red_mask;
    uint32_t green_mask;
    uint32_t blue_mask;
    uint32_t alpha_mask;
} QwDdsHeader;

static int dds_fourcc_format(const uint8_t *fourcc) {
    if (memcmp(fourcc, "DXT1", 4u) == 0) return DDS_FORMAT_DXT1;
    if (memcmp(fourcc, "DXT3", 4u) == 0) return DDS_FORMAT_DXT3;
    if (memcmp(fourcc, "DXT5", 4u) == 0) return DDS_FORMAT_DXT5;
    if (memcmp(fourcc, "ATI1", 4u) == 0 ||
        memcmp(fourcc, "BC4U", 4u) == 0 ||
        memcmp(fourcc, "BC4S", 4u) == 0) {
        return DDS_FORMAT_BC4;
    }
    if (memcmp(fourcc, "ATI2", 4u) == 0 ||
        memcmp(fourcc, "BC5U", 4u) == 0 ||
        memcmp(fourcc, "BC5S", 4u) == 0) {
        return DDS_FORMAT_BC5;
    }
    return 0;
}

static int dds_read_header(const void *data, size_t size, QwDdsHeader *header)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t pixel_flags;
    size_t block_count;
    uint64_t pixel_count;
    if (!bytes || !header || size < DDS_HEADER_SIZE ||
        memcmp(bytes, "DDS ", 4u) != 0 ||
        qwimage_read_u32_le(bytes + 4u) != 124u ||
        qwimage_read_u32_le(bytes + 76u) != 32u ||
        qwimage_read_u32_le(bytes + 24u) != 0u ||
        (qwimage_read_u32_le(bytes + 112u) & 0x00200200u) != 0u) {
        return 0;
    }
    memset(header, 0, sizeof(*header));
    pixel_flags = qwimage_read_u32_le(bytes + 80u);
    if ((pixel_flags & 0x4u) != 0u) {
        header->format = dds_fourcc_format(bytes + 84u);
    } else if ((pixel_flags & 0x40u) != 0u) {
        header->format = DDS_FORMAT_RGB;
        header->bits = qwimage_read_u32_le(bytes + 88u);
        header->red_mask = qwimage_read_u32_le(bytes + 92u);
        header->green_mask = qwimage_read_u32_le(bytes + 96u);
        header->blue_mask = qwimage_read_u32_le(bytes + 100u);
        header->alpha_mask = qwimage_read_u32_le(bytes + 104u);
        if ((header->bits != 24u && header->bits != 32u) ||
            !header->red_mask || !header->green_mask || !header->blue_mask) {
            return 0;
        }
    } else {
        return 0;
    }
    if (header->format == 0) return 0;
    header->height = qwimage_read_u32_le(bytes + 12u);
    header->width = qwimage_read_u32_le(bytes + 16u);
    if (!header->width || !header->height) return 0;
    pixel_count = (uint64_t)header->width * header->height;
    if (pixel_count > DDS_MAX_PIXELS) return 0;
    header->block_columns = ((size_t)header->width + 3u) / 4u;
    header->block_rows = ((size_t)header->height + 3u) / 4u;
    if (header->block_columns > SIZE_MAX / header->block_rows) return 0;
    block_count = header->block_columns * header->block_rows;
    switch (header->format) {
    case DDS_FORMAT_DXT1:
    case DDS_FORMAT_BC4:
        header->block_bytes = 8u;
        break;
    case DDS_FORMAT_DXT3:
    case DDS_FORMAT_DXT5:
    case DDS_FORMAT_BC5:
        header->block_bytes = 16u;
        break;
    default:
        header->block_bytes = 0u;
        break;
    }
    if (header->block_bytes != 0u) {
        if (block_count > SIZE_MAX / header->block_bytes) return 0;
        header->block_data_size = block_count * header->block_bytes;
    } else {
        header->block_data_size = (size_t)header->width * header->height *
                                  ((size_t)header->bits / 8u);
    }
    return header->block_data_size <= size - DDS_HEADER_SIZE;
}

int qwimage_dds_probe(const void *data, size_t size)
{
    QwDdsHeader header;
    return dds_read_header(data, size, &header);
}

static uint8_t dds_expand5(uint32_t value)
{
    return (uint8_t)((value * 255u + 15u) / 31u);
}

static uint8_t dds_expand6(uint32_t value)
{
    return (uint8_t)((value * 255u + 31u) / 63u);
}

static void dds_color565(uint16_t value, uint8_t *out_rgb)
{
    out_rgb[0] = dds_expand5((value >> 11) & 31u);
    out_rgb[1] = dds_expand6((value >> 5) & 63u);
    out_rgb[2] = dds_expand5(value & 31u);
}

/* Builds the four-colour palette of a DXT colour block. DXT3/DXT5 always use
 * the four-colour form. */
static void dds_color_palette(const uint8_t *block, int four_color_only,
                              uint8_t colors[4][3])
{
    uint16_t color0 = qwimage_read_u16_le(block);
    uint16_t color1 = qwimage_read_u16_le(block + 2u);
    dds_color565(color0, colors[0]);
    dds_color565(color1, colors[1]);
    if (four_color_only || color0 > color1) {
        for (size_t channel = 0u; channel < 3u; ++channel) {
            colors[2][channel] = (uint8_t)(
                (2u * colors[0][channel] + colors[1][channel]) / 3u);
            colors[3][channel] = (uint8_t)(
                (colors[0][channel] + 2u * colors[1][channel]) / 3u);
        }
    } else {
        for (size_t channel = 0u; channel < 3u; ++channel) {
            colors[2][channel] = (uint8_t)(
                (colors[0][channel] + colors[1][channel]) / 2u);
            colors[3][channel] = 255u;
        }
    }
}

static void dds_alpha_palette_dxt5(const uint8_t *block, uint8_t alphas[8])
{
    uint8_t a0 = block[0];
    uint8_t a1 = block[1];
    alphas[0] = a0;
    alphas[1] = a1;
    if (a0 > a1) {
        int i;
        for (i = 1; i <= 6; ++i) {
            alphas[i + 1u] = (uint8_t)(((7 - i) * a0 + i * a1) / 7);
        }
    } else {
        int i;
        for (i = 1; i <= 4; ++i) {
            alphas[i + 1u] = (uint8_t)(((5 - i) * a0 + i * a1) / 5);
        }
        alphas[6] = 0u;
        alphas[7] = 255u;
    }
}

static uint64_t dds_read48(const uint8_t *source)
{
    uint64_t value = 0u;
    int i;
    for (i = 0; i < 6; ++i) {
        value |= (uint64_t)source[i] << (8 * i);
    }
    return value;
}

static uint8_t dds_mask_component(uint32_t value, uint32_t mask)
{
    unsigned shift = 0;
    uint32_t maximum;
    if (!mask) return 255u;
    while (((mask >> shift) & 1u) == 0u) ++shift;
    maximum = mask >> shift;
    return (uint8_t)((((value & mask) >> shift) * 255u + maximum / 2u) /
                     maximum);
}

int qwimage_dds_decode_page(const void *data, size_t size, QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwDdsHeader header;
    uint8_t *rgb = NULL;
    size_t pixel_count;
    size_t output_size;

    if (!out_page || !dds_read_header(data, size, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(out_page, 0, sizeof(*out_page));
    pixel_count = (size_t)header.width * header.height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (!rgb) return QW_STATUS_ERR_OUT_OF_MEMORY;

    if (header.format == DDS_FORMAT_RGB) {
        size_t bytes_per_pixel = (size_t)header.bits / 8u;
        size_t pixel;
        for (pixel = 0u; pixel < pixel_count; ++pixel) {
            const uint8_t *source = bytes + DDS_HEADER_SIZE +
                                    pixel * bytes_per_pixel;
            uint32_t value = header.bits == 24u
                ? (uint32_t)source[0] | ((uint32_t)source[1] << 8) |
                      ((uint32_t)source[2] << 16)
                : qwimage_read_u32_le(source);
            uint8_t red = dds_mask_component(value, header.red_mask);
            uint8_t green = dds_mask_component(value, header.green_mask);
            uint8_t blue = dds_mask_component(value, header.blue_mask);
            if (header.alpha_mask) {
                uint8_t alpha = dds_mask_component(value, header.alpha_mask);
                red = (uint8_t)((red * alpha + 255u * (255u - alpha) + 127u) / 255u);
                green = (uint8_t)((green * alpha + 255u * (255u - alpha) + 127u) / 255u);
                blue = (uint8_t)((blue * alpha + 255u * (255u - alpha) + 127u) / 255u);
            }
            rgb[pixel * 3u] = red;
            rgb[pixel * 3u + 1u] = green;
            rgb[pixel * 3u + 2u] = blue;
        }
    } else {
        for (size_t block_y = 0u; block_y < header.block_rows; ++block_y) {
            for (size_t block_x = 0u; block_x < header.block_columns; ++block_x) {
                const uint8_t *block = bytes + DDS_HEADER_SIZE +
                    (block_y * header.block_columns + block_x) *
                        header.block_bytes;
                uint8_t colors[4][3];
                uint8_t alphas[8];
                uint32_t indices = 0u;
                int have_alpha = 0;
                int alpha_nibbles = 0;

                switch (header.format) {
                case DDS_FORMAT_DXT1:
                    dds_color_palette(block, 0, colors);
                    indices = qwimage_read_u32_le(block + 4u);
                    break;
                case DDS_FORMAT_DXT3:
                    dds_color_palette(block + 8u, 1, colors);
                    indices = qwimage_read_u32_le(block + 12u);
                    have_alpha = 1;
                    alpha_nibbles = 1;
                    break;
                case DDS_FORMAT_DXT5:
                    dds_alpha_palette_dxt5(block, alphas);
                    dds_color_palette(block + 8u, 1, colors);
                    indices = qwimage_read_u32_le(block + 12u);
                    have_alpha = 1;
                    break;
                case DDS_FORMAT_BC4:
                case DDS_FORMAT_BC5:
                    break;
                default:
                    break;
                }
                if (header.format == DDS_FORMAT_BC4 ||
                    header.format == DDS_FORMAT_BC5) {
                    uint8_t channel0[8];
                    uint8_t channel1[8];
                    uint64_t bits0 = 0u;
                    uint64_t bits1 = 0u;
                    uint8_t alphas0[8];
                    uint8_t alphas1[8];
                    const uint8_t *second = block;
                    if (header.format == DDS_FORMAT_BC5) second = block + 8u;
                    dds_alpha_palette_dxt5(block, alphas0);
                    dds_alpha_palette_dxt5(second, alphas1);
                    bits0 = dds_read48(block + 2u);
                    if (header.format == DDS_FORMAT_BC5) {
                        bits1 = dds_read48(second + 2u);
                    }
                    (void)channel0;
                    (void)channel1;
                    for (size_t y = 0u; y < 4u; ++y) {
                        for (size_t x = 0u; x < 4u; ++x) {
                            size_t image_x = block_x * 4u + x;
                            size_t image_y = block_y * 4u + y;
                            size_t index = y * 4u + x;
                            size_t output;
                            uint8_t red;
                            uint8_t green;
                            if (image_x >= header.width || image_y >= header.height) {
                                continue;
                            }
                            red = alphas0[(bits0 >> (3u * index)) & 7u];
                            green = header.format == DDS_FORMAT_BC5
                                ? alphas1[(bits1 >> (3u * index)) & 7u]
                                : red;
                            output = (image_y * header.width + image_x) * 3u;
                            rgb[output] = red;
                            rgb[output + 1u] = green;
                            rgb[output + 2u] = header.format == DDS_FORMAT_BC5
                                ? 0u : red;
                        }
                    }
                    continue;
                }
                for (size_t y = 0u; y < 4u; ++y) {
                    for (size_t x = 0u; x < 4u; ++x) {
                        size_t image_x = block_x * 4u + x;
                        size_t image_y = block_y * 4u + y;
                        size_t index = y * 4u + x;
                        uint32_t color_index = (indices >> (2u * index)) & 3u;
                        size_t output;
                        uint8_t red;
                        uint8_t green;
                        uint8_t blue;
                        uint8_t alpha = 255u;
                        if (image_x >= header.width || image_y >= header.height) {
                            continue;
                        }
                        red = colors[color_index][0];
                        green = colors[color_index][1];
                        blue = colors[color_index][2];
                        if (have_alpha) {
                            if (alpha_nibbles) {
                                /* Pixel 0 sits in the low nibble. */
                                uint8_t nibble = block[index / 2u];
                                alpha = (uint8_t)(index & 1u
                                    ? (nibble >> 4u) * 17u
                                    : (nibble & 0x0fu) * 17u);
                            } else {
                                uint64_t alpha_bits = dds_read48(block + 2u);
                                alpha = alphas[(alpha_bits >> (3u * index)) & 7u];
                            }
                            red = (uint8_t)((red * alpha +
                                             255u * (255u - alpha) + 127u) / 255u);
                            green = (uint8_t)((green * alpha +
                                               255u * (255u - alpha) + 127u) / 255u);
                            blue = (uint8_t)((blue * alpha +
                                              255u * (255u - alpha) + 127u) / 255u);
                        }
                        output = (image_y * header.width + image_x) * 3u;
                        rgb[output] = red;
                        rgb[output + 1u] = green;
                        rgb[output + 2u] = blue;
                    }
                }
            }
        }
    }
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = header.width;
    out_page->height = header.height;
    return QW_STATUS_OK;
}