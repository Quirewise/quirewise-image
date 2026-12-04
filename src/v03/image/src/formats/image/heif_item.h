#ifndef QUIREWISE_IMAGE_HEIF_ITEM_H
#define QUIREWISE_IMAGE_HEIF_ITEM_H

/* ISO BMFF (HEIF) item extraction used by the AVIF and HEIC decoders.
 * The parser resolves the primary image item, its coded payload, the image
 * spatial extent, the colour information and the codec configuration record,
 * plus an optional auxiliary alpha item.  Every returned pointer refers into
 * the caller's input buffer. */

#include <stddef.h>
#include <stdint.h>

#define QWIMAGE_HEIF_MAX_ITEMS 32
#define QWIMAGE_HEIF_MAX_EXTENTS 4
#define QWIMAGE_HEIF_MAX_PROPERTIES 24
#define QWIMAGE_HEIF_MAX_ASSOCIATIONS 16

typedef struct QwHeifExtent {
    size_t offset;
    size_t length;
} QwHeifExtent;

typedef struct QwHeifItem {
    uint32_t id;
    uint32_t type; /* fourcc, 0 when the entry is not an 'infe' item */
    uint8_t construction_method;
    uint64_t base_offset;
    size_t idat_offset;
    size_t extent_count;
    QwHeifExtent extents[QWIMAGE_HEIF_MAX_EXTENTS];
    uint32_t associations[QWIMAGE_HEIF_MAX_ASSOCIATIONS];
    size_t association_count;
} QwHeifItem;

typedef struct QwHeifProperty {
    uint32_t type;
    const uint8_t *data;
    size_t size;
} QwHeifProperty;

typedef struct QwHeifImageInfo {
    const uint8_t *payload;
    size_t payload_size;
    const uint8_t *alpha_payload;
    size_t alpha_size;
    uint32_t item_type;
    uint32_t width;
    uint32_t height;
    uint32_t alpha_width;
    uint32_t alpha_height;
    uint8_t channel_count;
    uint8_t bits_per_channel[4];
    uint32_t color_primaries;
    uint32_t transfer_characteristics;
    uint32_t matrix_coefficients;
    int full_range;
    int has_alpha;
    const uint8_t *icc_profile;
    size_t icc_size;
    const uint8_t *codec_config; /* av1C or hvcC payload */
    size_t codec_config_size;
} QwHeifImageInfo;

/* expected_type is the primary item type fourcc: 'av01' for AVIF, or one of
 * 'hvc1'/'hev1'/'heic' for HEIC.  Returns 1 on success. */
int qwimage_heif_extract(const void *data, size_t size, uint32_t expected_type,
                         QwHeifImageInfo *out_info);

uint32_t qwimage_heif_fourcc(const char text[4]);

#endif
