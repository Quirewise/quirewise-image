/* JPEG XL codestream decoder (lossless modular subset), work in progress.
 *
 * Currently implemented: little-endian bit reader, codestream signature,
 * SizeHeader, and the beginning of ImageMetadata. The public decoder entry
 * point is added once the modular frame path can produce pixels.
 */
#ifndef QWIMAGE_FORMATS_IMAGE_JXL_DECODER_H
#define QWIMAGE_FORMATS_IMAGE_JXL_DECODER_H

#include <stddef.h>
#include <stdint.h>

typedef struct QwJxlBitReader {
    const uint8_t *data;
    size_t size;
    size_t byte_pos;
    uint64_t buf;
    unsigned bits;
    int error;
} QwJxlBitReader;

typedef struct QwJxlSize {
    uint32_t xsize;
    uint32_t ysize;
    int small;
    int ratio;
} QwJxlSize;

void qwjxl_reader_init(QwJxlBitReader *br, const uint8_t *data, size_t size);
uint32_t qwjxl_read_bits(QwJxlBitReader *br, unsigned n);
uint32_t qwjxl_peek_bits(QwJxlBitReader *br, unsigned n);
uint64_t qwjxl_read_bits64(QwJxlBitReader *br, unsigned n);
size_t qwjxl_bits_read(const QwJxlBitReader *br);
void qwjxl_align_byte(QwJxlBitReader *br);

/* Reads the 2-byte codestream signature; returns 1 on success. */
int qwjxl_read_signature(QwJxlBitReader *br);
/* Parses the SizeHeader (after the signature). Returns 1 on success. */
int qwjxl_read_size(QwJxlBitReader *br, QwJxlSize *size);

typedef struct QwJxlImageMetadata {
    int all_default;
    int extra_fields;
    int orientation;
    int bit_depth;
    int floating_point;
    int exponent_bits;
    int modular_16bit_sufficient;
    int extra_channels;
    int xyb_encoded;
    int color_all_default;
    int color_space;
    int want_icc;
} QwJxlImageMetadata;

/* Parses ImageMetadata + optional XYB transform data. */
int qwjxl_read_image_metadata(QwJxlBitReader *br, QwJxlImageMetadata *md);

typedef struct QwJxlFrameHeader {
    int all_default;
    int frame_type;
    int modular;
    uint64_t flags;
    int color_transform; /* 0 none, 1 YCbCr, 2 XYB */
    int upsampling;
    int group_size_shift;
    int num_passes;
    int is_last;
    int gab;
    int epf_iters;
} QwJxlFrameHeader;

/* Parses a complete FrameHeader (through loop filter/extensions). */
int qwjxl_read_frame_header(QwJxlBitReader *br, const QwJxlImageMetadata *md,
                            QwJxlFrameHeader *fh);

#endif
