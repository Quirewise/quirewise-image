/*
 * HEIF adapter for the standalone quirewise-heif package (AVIF + HEIC).
 *
 * Image no longer carries its own AV1, HEVC or HEIF implementation: the
 * adapter calls only the public quirewise/heif/heif.h entry points and the
 * HEIF package dispatches AVIF ('av01') items to quirewise-av1 and HEIC
 * ('hvc1'/'hev1') items to quirewise-hevc.
 *
 * The ordered read-codec table has one entry for AVIF and one for HEIC. The
 * probes below keep those entries disjoint: when the container parses, the
 * primary item type selects the engine (AV1 / HEVC); when the container is
 * recognisable but cannot be parsed, its ftyp brands keep the error routed to
 * the engine named by the container so the dependency's status is preserved.
 * Decode uses the explicit qwheif_decode_avif()/qwheif_decode_heic() entry
 * points, so a container whose primary item belongs to the other codec is
 * rejected with UNSUPPORTED instead of being decoded by the wrong engine.
 *
 * Memory and status contract:
 *   - decoded pixels are copied out of the QwHeifDecodedImage and the HEIF
 *     value is released with qwheif_image_free(); Image owns the returned
 *     page buffer and releases it with free() through qwimage_release_page();
 *   - encoded containers are copied out of the qwheif_free()-owned buffer so
 *     the public qwimage_pixels_buffer_release() contract (free()) holds;
 *   - the HEIF package's malformed/truncated/structural-status errors map to FORMAT,
 *     unsupported item/bit-depth/codec errors map to UNSUPPORTED, limit
 *     errors map to RESOURCE_LIMIT and argument errors map to
 *     INVALID_ARGUMENT (see heif_status_to_image()).
 */

#include "adapters.h"

#include "core/byte_utils.h"
#include "image_internal.h"

#include "quirewise/heif/heif.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------- helpers --- */

/* Maps a HEIF-package status onto Image's QwStatus contract. */
static int heif_status_to_image(QwHeifStatus status)
{
    switch (status) {
    case QWHEIF_OK:
        return QW_STATUS_OK;
    case QWHEIF_ERR_INVALID_ARGUMENT:
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    case QWHEIF_ERR_OUT_OF_MEMORY:
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    case QWHEIF_ERR_LIMIT_EXCEEDED:
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    case QWHEIF_ERR_UNSUPPORTED_ITEM:
    case QWHEIF_ERR_UNSUPPORTED_BIT_DEPTH:
    case QWHEIF_ERR_UNSUPPORTED_CODEC:
        return QW_STATUS_ERR_UNSUPPORTED;
    case QWHEIF_ERR_INTERNAL:
        return QW_STATUS_ERR_INTERNAL;
    case QWHEIF_ERR_MALFORMED:
    case QWHEIF_ERR_TRUNCATED:
    case QWHEIF_ERR_NO_PRIMARY:
    case QWHEIF_ERR_INVALID_REFERENCE:
    case QWHEIF_ERR_MISSING_PROPERTY:
    case QWHEIF_ERR_INVALID_PROPERTY:
    case QWHEIF_ERR_BUFFER_TOO_SMALL:
    default:
        /* Image has no separate truncated/corrupt-container code: every
         * structurally invalid or incomplete HEIF container reports FORMAT,
         * matching the pre-migration avif/heic front ends. */
        return QW_STATUS_ERR_FORMAT;
    }
}

static uint32_t heif_read_u32be(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

static uint64_t heif_read_u64be(const uint8_t *bytes)
{
    return ((uint64_t)heif_read_u32be(bytes) << 32) |
           (uint64_t)heif_read_u32be(bytes + 4u);
}

/* Brand fallback used only when qwheif_parse() rejects the container: scan
 * the leading ftyp box for an AVIF/AVIS brand so a broken container still
 * reaches the engine it names instead of silently falling through to another
 * format probe. Mirrors the pre-migration avif probe's brand rule. */
static int heif_data_has_avif_brand(const uint8_t *bytes, size_t size)
{
    uint64_t box_size;
    size_t header_size = 8u;
    size_t payload;
    size_t payload_size;
    size_t offset;

    if (bytes == NULL || size < 16u) {
        return 0;
    }
    box_size = heif_read_u32be(bytes);
    if (heif_read_u32be(bytes + 4u) != QWHEIF_FOURCC('f', 't', 'y', 'p')) {
        return 0;
    }
    if (box_size == 1u) {
        if (size < 24u) {
            return 0;
        }
        box_size = heif_read_u64be(bytes + 8u);
        header_size = 16u;
    } else if (box_size == 0u) {
        box_size = (uint64_t)size;
    }
    if (box_size < (uint64_t)header_size + 8u ||
        box_size > (uint64_t)size) {
        return 0;
    }
    payload = header_size;
    payload_size = (size_t)box_size - header_size;
    if (heif_read_u32be(bytes + payload) == QWHEIF_BRAND_AVIF ||
        heif_read_u32be(bytes + payload) == QWHEIF_BRAND_AVIS) {
        return 1;
    }
    for (offset = 8u; offset + 4u <= payload_size; offset += 4u) {
        uint32_t brand = heif_read_u32be(bytes + payload + offset);
        if (brand == QWHEIF_BRAND_AVIF || brand == QWHEIF_BRAND_AVIS) {
            return 1;
        }
    }
    return 0;
}

static int heif_file_has_avif_brand(const QwHeifFile *file)
{
    uint32_t index;

    if (file == NULL) {
        return 0;
    }
    if (file->major_brand == QWHEIF_BRAND_AVIF ||
        file->major_brand == QWHEIF_BRAND_AVIS) {
        return 1;
    }
    for (index = 0u; index < file->brand_count; ++index) {
        if (file->brands[index] == QWHEIF_BRAND_AVIF ||
            file->brands[index] == QWHEIF_BRAND_AVIS) {
            return 1;
        }
    }
    return 0;
}

static int heif_adapter_probe(const void *data, size_t size, int want_avif)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwHeifFile file;
    const QwHeifItem *primary;
    int avif_brand;
    int result;

    if (bytes == NULL || size == 0u || !qwheif_probe(bytes, size)) {
        return 0;
    }
    qwheif_file_init(&file);
    if (qwheif_parse(bytes, size, &file) == QWHEIF_OK) {
        primary = qwheif_primary_item(&file);
        if (primary != NULL && primary->type == QWHEIF_ITEM_AV01) {
            result = want_avif;
        } else if (primary != NULL &&
                   (primary->type == QWHEIF_ITEM_HVC1 ||
                    primary->type == QWHEIF_ITEM_HEV1)) {
            result = !want_avif;
        } else {
            avif_brand = heif_file_has_avif_brand(&file);
            result = want_avif ? avif_brand : !avif_brand;
        }
        qwheif_file_free(&file);
        return result;
    }
    qwheif_file_free(&file);
    avif_brand = heif_data_has_avif_brand(bytes, size);
    return want_avif ? avif_brand : !avif_brand;
}

/* --------------------------------------------------------------- decode --- */

static int heif_decode_page(const void *data, size_t size,
                            QwPageImage *out_page,
                            QwHeifContainerKind container)
{
    QwHeifDecodeOptions options;
    QwHeifDecodedImage decoded;
    QwHeifStatus status;
    size_t pixel_count;
    size_t output_size;
    uint8_t *rgb;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    memset(&decoded, 0, sizeof(decoded));

    /* Use Image's built-in decode ceilings (32768 per dimension, 20,000,000
     * pixels) instead of the HEIF package's smaller 8192 default so decoding
     * keeps the resource limits the other Image codecs expose. Caller decode
     * options can still tighten the budget in image_api.c. */
    qwheif_decode_options_init(&options);
    options.output_format = QWHEIF_OUTPUT_RGB24;
    options.max_width = (uint32_t)QWIMAGE_MAX_DIMENSION;
    options.max_height = (uint32_t)QWIMAGE_MAX_DIMENSION;
    options.max_pixels = (uint32_t)QWIMAGE_MAX_DECODED_PIXELS;

    if (container == QWHEIF_CONTAINER_AVIF) {
        status = qwheif_decode_avif(data, size, &options, &decoded);
    } else {
        status = qwheif_decode_heic(data, size, &options, &decoded);
    }
    if (status != QWHEIF_OK) {
        return heif_status_to_image(status);
    }
    if (decoded.format != QWHEIF_OUTPUT_RGB24 || decoded.rgb == NULL ||
        decoded.width == 0u || decoded.height == 0u) {
        qwheif_image_free(&decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    if (!qwimage_checked_size_mul((size_t)decoded.width,
                                  (size_t)decoded.height, &pixel_count) ||
        !qwimage_checked_size_mul(pixel_count, 3u, &output_size)) {
        qwheif_image_free(&decoded);
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    rgb = (uint8_t *)malloc(output_size ? output_size : 1u);
    if (rgb == NULL) {
        qwheif_image_free(&decoded);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(rgb, decoded.rgb, output_size);
    out_page->data = rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = decoded.width;
    out_page->height = decoded.height;
    qwheif_image_free(&decoded);
    return QW_STATUS_OK;
}

int qwimage_avif_probe(const void *data, size_t size)
{
    return heif_adapter_probe(data, size, 1);
}

int qwimage_heic_probe(const void *data, size_t size)
{
    return heif_adapter_probe(data, size, 0);
}

int qwimage_avif_decode_page(const void *data, size_t size,
                             QwPageImage *out_page)
{
    return heif_decode_page(data, size, out_page, QWHEIF_CONTAINER_AVIF);
}

int qwimage_heic_decode_page(const void *data, size_t size,
                             QwPageImage *out_page)
{
    return heif_decode_page(data, size, out_page, QWHEIF_CONTAINER_HEIC);
}

/* --------------------------------------------------------------- encode --- */

static int heif_encode_image(const QwImagePixels *image,
                             QwHeifContainerKind container,
                             uint8_t **out_data, size_t *out_size)
{
    const uint8_t *rgb;
    uint8_t *packed = NULL;
    uint8_t *padded = NULL;
    uint8_t *encoded = NULL;
    uint8_t *result;
    size_t encoded_size = 0u;
    size_t padded_size = 0u;
    size_t input_row_bytes;
    size_t output_row_bytes;
    size_t rgb_size;
    size_t row;
    uint32_t coded_width;
    uint32_t coded_height;
    QwHeifEncodeOptions options;
    QwHeifStatus status;

    if (out_data == NULL || out_size == NULL) {
        if (out_data != NULL) *out_data = NULL;
        if (out_size != NULL) *out_size = 0u;
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_data = NULL;
    *out_size = 0u;
    if (image == NULL || image->pixels == NULL || image->width == 0u ||
        image->height == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (image->format == QWIMAGE_PIXEL_GRAY8) {
        input_row_bytes = (size_t)image->width;
    } else if (image->format == QWIMAGE_PIXEL_RGB24) {
        input_row_bytes = (size_t)image->width * 3u;
    } else {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (image->stride < input_row_bytes ||
        !qwimage_checked_size_mul((size_t)image->width, 3u,
                                  &output_row_bytes) ||
        !qwimage_checked_size_mul(output_row_bytes, (size_t)image->height,
                                  &rgb_size)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    /* The HEIF encoder needs tightly packed RGB24. Copy only when the input
     * is Gray8 or has row padding (dimension/format validation already
     * happened in image_encode.c). */
    if (image->format == QWIMAGE_PIXEL_GRAY8) {
        uint8_t *gray_rgb = (uint8_t *)malloc(rgb_size ? rgb_size : 1u);
        if (gray_rgb == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (row = 0u; row < (size_t)image->height; ++row) {
            const uint8_t *source = image->pixels + row * image->stride;
            uint8_t *target = gray_rgb + row * (size_t)image->width * 3u;
            size_t column;
            for (column = 0u; column < (size_t)image->width; ++column) {
                target[column * 3u + 0u] = source[column];
                target[column * 3u + 1u] = source[column];
                target[column * 3u + 2u] = source[column];
            }
        }
        packed = gray_rgb;
        rgb = packed;
    } else if (image->stride != output_row_bytes) {
        packed = (uint8_t *)malloc(rgb_size ? rgb_size : 1u);
        if (packed == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (row = 0u; row < (size_t)image->height; ++row) {
            memcpy(packed + row * output_row_bytes,
                   image->pixels + row * image->stride, output_row_bytes);
        }
        rgb = packed;
    } else {
        rgb = image->pixels;
    }

    /* HEVC 4:2:0 codes an even picture of at least 8x8. For HEIC inputs that
     * are odd or smaller, replicate the border onto the next legal coded
     * canvas and record the original rectangle as a clean aperture. The
     * padded origin matches the decoder's integer centre crop. Already-legal
     * HEIC dimensions and every AVIF encode keep the original path. */
    coded_width = image->width;
    coded_height = image->height;
    if (container == QWHEIF_CONTAINER_HEIC) {
        uint64_t width64 = image->width;
        uint64_t height64 = image->height;
        if (width64 < 8u) {
            width64 = 8u;
        } else if ((width64 & 1u) != 0u) {
            width64++;
        }
        if (height64 < 8u) {
            height64 = 8u;
        } else if ((height64 & 1u) != 0u) {
            height64++;
        }
        if (width64 > UINT32_MAX || height64 > UINT32_MAX) {
            free(packed);
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        coded_width = (uint32_t)width64;
        coded_height = (uint32_t)height64;
    }
    if (coded_width != image->width || coded_height != image->height) {
        size_t padded_row_bytes;
        size_t origin_x = ((size_t)coded_width - (size_t)image->width) / 2u;
        size_t origin_y = ((size_t)coded_height - (size_t)image->height) / 2u;
        if (!qwimage_checked_size_mul((size_t)coded_width, 3u,
                                      &padded_row_bytes) ||
            !qwimage_checked_size_mul(padded_row_bytes, (size_t)coded_height,
                                      &padded_size)) {
            free(packed);
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        padded = (uint8_t *)malloc(padded_size ? padded_size : 1u);
        if (padded == NULL) {
            free(packed);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (row = 0u; row < (size_t)coded_height; ++row) {
            size_t source_y;
            const uint8_t *source_row;
            uint8_t *target_row = padded + row * padded_row_bytes;
            size_t column;
            if (row < origin_y) {
                source_y = 0u;
            } else if (row - origin_y >= (size_t)image->height) {
                source_y = (size_t)image->height - 1u;
            } else {
                source_y = row - origin_y;
            }
            source_row = rgb + source_y * output_row_bytes;
            for (column = 0u; column < (size_t)coded_width; ++column) {
                size_t source_x;
                if (column < origin_x) {
                    source_x = 0u;
                } else if (column - origin_x >= (size_t)image->width) {
                    source_x = (size_t)image->width - 1u;
                } else {
                    source_x = column - origin_x;
                }
                memcpy(target_row + column * 3u,
                       source_row + source_x * 3u, 3u);
            }
        }
    }

    /* Defaults: AVIF writes lossless (qindex 0, 4:4:4 identity) so RGB24
     * round-trips byte-exactly; HEIC keeps the package default QP 26 because
     * HEVC has no lossless mode. Neither target exposes a quality knob in this
     * ABI. */
    qwheif_encode_options_init(&options);
    if (container == QWHEIF_CONTAINER_AVIF) {
        options.quality = 0;
        status = qwheif_encode_avif(rgb, rgb_size, image->width,
                                    image->height, &options, &encoded,
                                    &encoded_size);
    } else {
        if (padded != NULL) {
            options.clap_enabled = 1;
            options.clap_width = image->width;
            options.clap_height = image->height;
            status = qwheif_encode_heic(padded, padded_size, coded_width,
                                        coded_height, &options, &encoded,
                                        &encoded_size);
        } else {
            status = qwheif_encode_heic(rgb, rgb_size, image->width,
                                        image->height, &options, &encoded,
                                        &encoded_size);
        }
    }
    free(packed);
    free(padded);
    if (status != QWHEIF_OK) {
        return heif_status_to_image(status);
    }
    if (encoded == NULL || encoded_size == 0u) {
        qwheif_free(encoded);
        return QW_STATUS_ERR_INTERNAL;
    }
    result = (uint8_t *)malloc(encoded_size);
    if (result == NULL) {
        qwheif_free(encoded);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(result, encoded, encoded_size);
    qwheif_free(encoded);
    *out_data = result;
    *out_size = encoded_size;
    return QW_STATUS_OK;
}

int qwimage_avif_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    return heif_encode_image(image, QWHEIF_CONTAINER_AVIF, out_data,
                             out_size);
}

int qwimage_heic_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size)
{
    return heif_encode_image(image, QWHEIF_CONTAINER_HEIC, out_data,
                             out_size);
}
