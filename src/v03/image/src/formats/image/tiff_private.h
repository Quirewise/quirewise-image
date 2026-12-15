#ifndef QUIREWISE_IMAGE_TIFF_PRIVATE_H
#define QUIREWISE_IMAGE_TIFF_PRIVATE_H

/* Shared TIFF parser state and the metadata contracts between the TIFF
 * directory reader and the pixel decoder. Not installed API. */

#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_TIFF_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_TIFF_LOCAL
#endif

enum {
    TIFF_TAG_IMAGE_WIDTH = 256,
    TIFF_TAG_IMAGE_LENGTH = 257,
    TIFF_TAG_BITS_PER_SAMPLE = 258,
    TIFF_TAG_COMPRESSION = 259,
    TIFF_TAG_PHOTOMETRIC = 262,
    TIFF_TAG_FILL_ORDER = 266,
    TIFF_TAG_ORIENTATION = 274,
    TIFF_TAG_SAMPLES_PER_PIXEL = 277,
    TIFF_TAG_ROWS_PER_STRIP = 278,
    TIFF_TAG_STRIP_OFFSETS = 273,
    TIFF_TAG_STRIP_BYTE_COUNTS = 279,
    TIFF_TAG_PLANAR_CONFIGURATION = 284,
    TIFF_TAG_PREDICTOR = 317,
    TIFF_TAG_COLOR_MAP = 320,
    TIFF_TAG_TILE_WIDTH = 322,
    TIFF_TAG_TILE_LENGTH = 323,
    TIFF_TAG_TILE_OFFSETS = 324,
    TIFF_TAG_TILE_BYTE_COUNTS = 325,
    TIFF_TAG_T4_OPTIONS = 292,
    TIFF_TAG_T6_OPTIONS = 293,
    TIFF_TAG_EXTRA_SAMPLES = 338,
    TIFF_TAG_SAMPLE_FORMAT = 339,
    TIFF_TAG_JPEG_TABLES = 347
};

enum {
    TIFF_COMPRESSION_NONE = 1,
    TIFF_COMPRESSION_CCITT_T4 = 3,
    TIFF_COMPRESSION_CCITT_T6 = 4,
    TIFF_COMPRESSION_LZW = 5,
    TIFF_COMPRESSION_JPEG_OLD = 6,
    TIFF_COMPRESSION_JPEG = 7,
    TIFF_COMPRESSION_DEFLATE = 8,
    TIFF_COMPRESSION_DEFLATE_OLD = 32946,
    TIFF_COMPRESSION_PACKBITS = 32773
};

enum {
    TIFF_PHOTOMETRIC_WHITE_IS_ZERO = 0,
    TIFF_PHOTOMETRIC_BLACK_IS_ZERO = 1,
    TIFF_PHOTOMETRIC_RGB = 2,
    TIFF_PHOTOMETRIC_PALETTE = 3,
    TIFF_PHOTOMETRIC_SEPARATED = 5,
    TIFF_PHOTOMETRIC_YCBCR = 6
};

typedef struct QwTiffFile {
    const uint8_t *data;
    size_t size;
    uint64_t first_ifd;
    int big_tiff;
    int big_endian;
} QwTiffFile;

typedef struct QwTiffDirectory {
    uint64_t entry_count;
    size_t entries_offset;
    uint64_t next_ifd;
} QwTiffDirectory;

typedef struct QwTiffField {
    uint16_t tag;
    uint16_t type;
    uint64_t count;
    size_t value_offset;
    int inline_value;
} QwTiffField;

typedef struct QwTiffImageInfo {
    uint32_t width;
    uint32_t height;
    uint32_t rows_per_strip;
    uint16_t bits_per_sample;
    uint16_t samples_per_pixel;
    uint16_t compression;
    uint16_t photometric;
    uint16_t orientation;
    uint16_t fill_order;
    uint16_t planar_configuration;
    uint16_t predictor;
    uint16_t extra_sample_type;
    uint16_t sample_format;
    uint16_t base_samples;
    int t4_2d;
    int is_float;
    size_t source_row_bytes;
    size_t output_pixel_count;
    size_t output_size;
    int output_channels;
    int output_photometric;
    int tiled;
    uint32_t tile_width;
    uint32_t tile_length;
    QwTiffField strip_offsets_field;
    QwTiffField strip_byte_counts_field;
    QwTiffField tile_offsets_field;
    QwTiffField tile_byte_counts_field;
    QwTiffField color_map_field;
    QwTiffField jpeg_tables_field;
    const QwTiffField *strip_offsets;
    const QwTiffField *strip_byte_counts;
    const QwTiffField *tile_offsets;
    const QwTiffField *tile_byte_counts;
    const QwTiffField *color_map;
    const QwTiffField *jpeg_tables;
} QwTiffImageInfo;

QW_TIFF_LOCAL int tiff_field_item(const QwTiffFile *file, const QwTiffField *field, uint64_t index, uint64_t *value);
QW_TIFF_LOCAL int tiff_get_page_directory(const QwTiffFile *file, size_t page_index, QwTiffDirectory *out_directory);
QW_TIFF_LOCAL int tiff_parse_header(QwTiffFile *file, const uint8_t *data, size_t size);
QW_TIFF_LOCAL int tiff_parse_image_info(const QwTiffFile *file, const QwTiffDirectory *directory, QwTiffImageInfo *info);
QW_TIFF_LOCAL int tiff_range_ok(const QwTiffFile *file, uint64_t offset, uint64_t length);
QW_TIFF_LOCAL uint64_t tiff_read_uint(const QwTiffFile *file, size_t offset, unsigned length);

#endif /* QUIREWISE_IMAGE_TIFF_PRIVATE_H */
