#include "image_internal.h"
#include "jpeg_decoder.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DCM_PREAMBLE_SIZE 132u
#define DCM_MAX_PIXELS 20000000u

typedef struct QwDcmElement {
    uint16_t group;
    uint16_t element;
    uint8_t vr[2];
    uint32_t length;
    size_t value_offset;
} QwDcmElement;

typedef struct QwDcmHeader {
    uint32_t width;
    uint32_t height;
    uint32_t samples_per_pixel;
    uint32_t planar_configuration;
    uint32_t bits_allocated;
    uint32_t bits_stored;
    uint32_t high_bit;
    uint32_t pixel_representation;
    size_t pixel_count;
    size_t pixel_offset;
    size_t pixel_length;
    uint32_t frame_count;
    int photometric;
    int compressed; /* 0 = native, 1 = JPEG, 2 = JPEG 2000 */
} QwDcmHeader;

enum {
    DCM_PHOTOMETRIC_MONOCHROME1 = 1,
    DCM_PHOTOMETRIC_MONOCHROME2 = 2,
    DCM_PHOTOMETRIC_RGB = 3
};



static int dcm_vr_is_long(const uint8_t vr[2])
{
    static const char *const long_vrs[] = {
        "OB", "OD", "OF", "OL", "OV", "OW", "SQ", "UC", "UR", "UT", "UN"
    };
    for (size_t i = 0u; i < sizeof(long_vrs) / sizeof(long_vrs[0]); ++i) {
        if (vr[0] == (uint8_t)long_vrs[i][0] &&
            vr[1] == (uint8_t)long_vrs[i][1]) {
            return 1;
        }
    }
    return 0;
}

static int dcm_read_element(const uint8_t *bytes,
                            size_t size,
                            size_t *position,
                            QwDcmElement *element)
{
    size_t value_offset;
    uint32_t length;
    if (!bytes || !position || !element || *position > size ||
        size - *position < 8u) {
        return 0;
    }
    element->group = qwimage_read_u16_le(bytes + *position);
    element->element = qwimage_read_u16_le(bytes + *position + 2u);
    element->vr[0] = bytes[*position + 4u];
    element->vr[1] = bytes[*position + 5u];
    if (element->vr[0] < 'A' || element->vr[0] > 'Z' ||
        element->vr[1] < 'A' || element->vr[1] > 'Z') {
        return 0;
    }
    if (dcm_vr_is_long(element->vr)) {
        if (size - *position < 12u || bytes[*position + 6u] != 0u ||
            bytes[*position + 7u] != 0u) {
            return 0;
        }
        length = qwimage_read_u32_le(bytes + *position + 8u);
        value_offset = *position + 12u;
    } else {
        length = qwimage_read_u16_le(bytes + *position + 6u);
        value_offset = *position + 8u;
    }
    if (length == UINT32_MAX) {
        /* Undefined length: the value is a sequence of items that the caller
         * walks itself (encapsulated pixel data). */
        if (!dcm_vr_is_long(element->vr) || value_offset > size) return 0;
        element->length = UINT32_MAX;
        element->value_offset = value_offset;
        *position = value_offset;
        return 1;
    }
    if (value_offset > size || (size_t)length > size - value_offset) {
        return 0;
    }
    element->length = length;
    element->value_offset = value_offset;
    *position = value_offset + length;
    return 1;
}

static int dcm_element_is(const QwDcmElement *element,
                          uint16_t group,
                          uint16_t tag,
                          const char *vr)
{
    return element && element->group == group && element->element == tag &&
           element->vr[0] == (uint8_t)vr[0] &&
           element->vr[1] == (uint8_t)vr[1];
}

static int dcm_read_us(const uint8_t *bytes,
                       const QwDcmElement *element,
                       uint32_t *out_value)
{
    if (!bytes || !element || !out_value || element->length != 2u ||
        (element->vr[0] != 'U' && element->vr[0] != 'S') ||
        element->vr[1] != 'S') {
        return 0;
    }
    *out_value = qwimage_read_u16_le(bytes + element->value_offset);
    return 1;
}

static int dcm_parse_frame_count(const uint8_t *bytes,
                                 const QwDcmElement *element,
                                 uint32_t *out_count)
{
    uint32_t count = 0u;
    size_t i = 0u;
    if (!bytes || !element || !out_count || element->vr[0] != 'I' ||
        element->vr[1] != 'S' || !element->length || element->length > 16u) {
        return 0;
    }
    while (i < element->length && bytes[element->value_offset + i] == ' ') ++i;
    for (; i < element->length && bytes[element->value_offset + i] >= '0' &&
           bytes[element->value_offset + i] <= '9'; ++i) {
        count = count * 10u + (bytes[element->value_offset + i] - '0');
        if (count > 65535u) return 0;
    }
    while (i < element->length &&
           (bytes[element->value_offset + i] == ' ' ||
            bytes[element->value_offset + i] == 0u)) ++i;
    if (i != element->length || count == 0u) return 0;
    *out_count = count;
    return 1;
}

static int dcm_parse_photometric(const uint8_t *bytes,
                                 const QwDcmElement *element,
                                 int *out_photometric)
{
    size_t length;
    const uint8_t *value;
    if (!bytes || !element || !out_photometric ||
        element->vr[0] != 'C' || element->vr[1] != 'S' ||
        !element->length || element->length > 32u) {
        return 0;
    }
    value = bytes + element->value_offset;
    length = element->length;
    while (length && (value[length - 1u] == ' ' || value[length - 1u] == 0u)) {
        --length;
    }
    if (length == 11u && memcmp(value, "MONOCHROME1", 11u) == 0) {
        *out_photometric = DCM_PHOTOMETRIC_MONOCHROME1;
    } else if (length == 11u && memcmp(value, "MONOCHROME2", 11u) == 0) {
        *out_photometric = DCM_PHOTOMETRIC_MONOCHROME2;
    } else if (length == 3u && memcmp(value, "RGB", 3u) == 0) {
        *out_photometric = DCM_PHOTOMETRIC_RGB;
    } else {
        return 0;
    }
    return 1;
}

static int dcm_read_header(const void *data, size_t size, QwDcmHeader *header)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = DCM_PREAMBLE_SIZE;
    int have_transfer_syntax = 0;
    int have_rows = 0;
    int have_columns = 0;
    int have_pixel_data = 0;
    uint32_t frame_count = 1u;
    uint32_t transfer_syntax_length = 0u;
    char transfer_syntax[40];

    if (!bytes || !header || size < DCM_PREAMBLE_SIZE ||
        memcmp(bytes + 128u, "DICM", 4u) != 0) {
        return 0;
    }
    memset(header, 0, sizeof(*header));
    transfer_syntax[0] = '\0';
    while (position < size) {
        QwDcmElement element;
        size_t element_start = position;
        if (!dcm_read_element(bytes, size, &position, &element)) return 0;
        if (element.group != 0x0002u) {
            position = element_start;
            break;
        }
        if (dcm_element_is(&element, 0x0002u, 0x0010u, "UI")) {
            size_t length = element.length;
            while (length && (bytes[element.value_offset + length - 1u] == 0u ||
                              bytes[element.value_offset + length - 1u] == ' ')) {
                --length;
            }
            if (!length || length >= sizeof(transfer_syntax)) return 0;
            memcpy(transfer_syntax, bytes + element.value_offset, length);
            transfer_syntax[length] = '\0';
            transfer_syntax_length = (uint32_t)length;
            have_transfer_syntax = 1;
        }
    }
    if (!have_transfer_syntax) return 0;
    if (transfer_syntax_length == 19u &&
        memcmp(transfer_syntax, "1.2.840.10008.1.2.1", 19u) == 0) {
        header->compressed = 0;
    } else if (strcmp(transfer_syntax, "1.2.840.10008.1.2.4.50") == 0 ||
               strcmp(transfer_syntax, "1.2.840.10008.1.2.4.51") == 0 ||
               strcmp(transfer_syntax, "1.2.840.10008.1.2.4.57") == 0 ||
               strcmp(transfer_syntax, "1.2.840.10008.1.2.4.70") == 0) {
        header->compressed = 1;
    } else if (strcmp(transfer_syntax, "1.2.840.10008.1.2.4.90") == 0 ||
               strcmp(transfer_syntax, "1.2.840.10008.1.2.4.91") == 0) {
        header->compressed = 2;
    } else if (strcmp(transfer_syntax, "1.2.840.10008.1.2.5") == 0) {
        header->compressed = 3;
    } else {
        return 0;
    }

    while (position < size) {
        QwDcmElement element;
        if (!dcm_read_element(bytes, size, &position, &element)) return 0;
        if (dcm_element_is(&element, 0x0028u, 0x0002u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->samples_per_pixel)) return 0;
        } else if (dcm_element_is(&element, 0x0028u, 0x0004u, "CS")) {
            if (!dcm_parse_photometric(bytes, &element, &header->photometric)) return 0;
        } else if (dcm_element_is(&element, 0x0028u, 0x0006u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->planar_configuration)) return 0;
        } else if (dcm_element_is(&element, 0x0028u, 0x0008u, "IS")) {
            if (!dcm_parse_frame_count(bytes, &element, &frame_count)) return 0;
        } else if (dcm_element_is(&element, 0x0028u, 0x0010u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->height)) return 0;
            have_rows = 1;
        } else if (dcm_element_is(&element, 0x0028u, 0x0011u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->width)) return 0;
            have_columns = 1;
        } else if (dcm_element_is(&element, 0x0028u, 0x0100u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->bits_allocated)) return 0;
        } else if (dcm_element_is(&element, 0x0028u, 0x0101u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->bits_stored)) return 0;
        } else if (dcm_element_is(&element, 0x0028u, 0x0102u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->high_bit)) return 0;
        } else if (dcm_element_is(&element, 0x0028u, 0x0103u, "US")) {
            if (!dcm_read_us(bytes, &element, &header->pixel_representation)) return 0;
        } else if (element.group == 0x7fe0u && element.element == 0x0010u) {
            if ((element.vr[0] != 'O' ||
                 (element.vr[1] != 'B' && element.vr[1] != 'W'))) {
                return 0;
            }
            header->pixel_offset = element.value_offset;
            if (header->compressed != 0) {
                if (element.length != 0xFFFFFFFFu) return 0;
            } else if (!element.length) {
                return 0;
            }
            header->pixel_length = element.length;
            have_pixel_data = 1;
            break;
        }
    }
    header->frame_count = frame_count;
    if (!have_rows || !have_columns || !have_pixel_data || frame_count == 0u ||
        !header->width || !header->height ||
        (header->compressed == 0 &&
         (!header->samples_per_pixel ||
          (header->samples_per_pixel != 1u &&
           header->samples_per_pixel != 3u))) ||
        (header->compressed != 0 &&
         (!header->samples_per_pixel ||
          (header->samples_per_pixel != 1u &&
           header->samples_per_pixel != 3u))) ||
        ((header->compressed == 0 || header->compressed == 3) &&
         ((header->bits_allocated != 8u && header->bits_allocated != 16u) ||
          !header->bits_stored ||
          header->bits_stored > header->bits_allocated ||
          header->high_bit + 1u < header->bits_stored ||
          header->high_bit >= header->bits_allocated ||
          header->pixel_representation != 0u)) ||
        (header->samples_per_pixel == 1u &&
         header->photometric != DCM_PHOTOMETRIC_MONOCHROME1 &&
         header->photometric != DCM_PHOTOMETRIC_MONOCHROME2) ||
        (header->samples_per_pixel == 3u &&
         (header->photometric != DCM_PHOTOMETRIC_RGB ||
          header->planar_configuration > 1u))) {
        return 0;
    }
    if (header->compressed != 0) {
        header->pixel_count = (size_t)header->width * header->height;
        return 1;
    }
    {
        uint64_t pixel_count = (uint64_t)header->width * header->height;
        uint64_t sample_count = pixel_count * header->samples_per_pixel;
        uint64_t expected_bytes = sample_count * (header->bits_allocated / 8u);
        if (!pixel_count || pixel_count > DCM_MAX_PIXELS ||
            pixel_count > SIZE_MAX / 3u || expected_bytes > SIZE_MAX ||
            expected_bytes > SIZE_MAX / frame_count) {
            return 0;
        }
        {
            uint64_t frames_bytes = expected_bytes * frame_count;
            if ((uint64_t)header->pixel_length < frames_bytes ||
                (uint64_t)header->pixel_length >
                    frames_bytes + (frames_bytes & 1u)) {
                return 0;
            }
        }
        header->pixel_count = (size_t)pixel_count;
    }
    return 1;
}

static int dcm_decode_rle(const uint8_t *payload, size_t size,
                          const QwDcmHeader *header,
                          QwBasePageImage *out_page);

/* Concatenates encapsulated fragments (skipping the basic offset table) and
 * decodes the JPEG / JPEG 2000 payload into an RGB24 page. */
static int dcm_decode_encapsulated(const uint8_t *bytes, size_t size,
                                   const QwDcmHeader *header,
                                   QwBasePageImage *out_page)
{
    size_t position = header->pixel_offset;
    size_t total = 0u;
    int first = 1;
    size_t fragment_count = 0u;
    uint8_t *payload;
    size_t copied = 0u;
    QwBasePageImage decoded;

    for (;;) {
        uint16_t group;
        uint16_t element;
        uint32_t length;
        if (position + 8u > size) return QW_STATUS_ERR_FORMAT;
        group = qwimage_read_u16_le(bytes + position);
        element = qwimage_read_u16_le(bytes + position + 2u);
        length = qwimage_read_u32_le(bytes + position + 4u);
        position += 8u;
        if (group == 0xFFFEu && element == 0xE0DDu) break;
        if (group != 0xFFFEu || element != 0xE000u ||
            length == 0xFFFFFFFFu || (size_t)length > size - position) {
            return QW_STATUS_ERR_FORMAT;
        }
        if (first) {
            first = 0; /* basic offset table */
        } else {
            if ((size_t)length > SIZE_MAX - total) return QW_STATUS_ERR_FORMAT;
            total += (size_t)length;
            fragment_count++;
        }
        position += (size_t)length;
    }
    if (fragment_count == 0u || total == 0u) return QW_STATUS_ERR_DECODE;
    if (header->frame_count > 1u) {
        /* Decode the first frame only: keep the first fragment. */
        size_t frame_scan = header->pixel_offset;
        int first_fragment = 1;
        for (;;) {
            uint16_t group = qwimage_read_u16_le(bytes + frame_scan);
            uint16_t element = qwimage_read_u16_le(bytes + frame_scan + 2u);
            uint32_t length = qwimage_read_u32_le(bytes + frame_scan + 4u);
            frame_scan += 8u;
            if (group == 0xFFFEu && element == 0xE0DDu) break;
            if (first_fragment) {
                first_fragment = 0;
            } else {
                total = (size_t)length;
                fragment_count = 1u;
                break;
            }
            frame_scan += (size_t)length;
        }
    }
    payload = (uint8_t *)malloc(total);
    if (payload == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    position = header->pixel_offset;
    first = 1;
    for (;;) {
        uint16_t group = qwimage_read_u16_le(bytes + position);
        uint16_t element = qwimage_read_u16_le(bytes + position + 2u);
        uint32_t length = qwimage_read_u32_le(bytes + position + 4u);
        position += 8u;
        if (group == 0xFFFEu && element == 0xE0DDu) break;
        if (first) {
            first = 0;
        } else {
            memcpy(payload + copied, bytes + position, (size_t)length);
            copied += (size_t)length;
            if (header->frame_count > 1u) break;
        }
        position += (size_t)length;
    }
    memset(&decoded, 0, sizeof(decoded));
    if (header->compressed == 3) {
        int rc = dcm_decode_rle(payload, total, header, out_page);
        free(payload);
        return rc;
    }
    if (header->compressed == 1) {
        QwJpegImage image;
        size_t pixel;
        memset(&image, 0, sizeof(image));
        if (qwimage_jpeg_decode(payload, total, &image) != QW_STATUS_OK) {
            free(payload);
            return QW_STATUS_ERR_DECODE;
        }
        {
            size_t width = (size_t)image.width;
            size_t height = (size_t)image.height;
            size_t pixel_count = width * height;
            uint8_t *rgb = (uint8_t *)malloc(pixel_count * 3u);
            if (rgb == NULL) {
                qwimage_jpeg_image_free(&image);
                free(payload);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            for (pixel = 0u; pixel < pixel_count; ++pixel) {
                if (image.channels == 1) {
                    rgb[pixel * 3u] = image.pixels[pixel];
                    rgb[pixel * 3u + 1u] = image.pixels[pixel];
                    rgb[pixel * 3u + 2u] = image.pixels[pixel];
                } else {
                    rgb[pixel * 3u] = image.pixels[pixel * 3u];
                    rgb[pixel * 3u + 1u] = image.pixels[pixel * 3u + 1u];
                    rgb[pixel * 3u + 2u] = image.pixels[pixel * 3u + 2u];
                }
            }
            free(payload);
            qwimage_jpeg_image_free(&image);
            out_page->data = rgb;
            out_page->size = pixel_count * 3u;
            out_page->kind = QW_PAGE_IMAGE_RGB24;
            out_page->width = (uint32_t)width;
            out_page->height = (uint32_t)height;
            return QW_STATUS_OK;
        }
    }
    if (qwimage_jp2_decode_page(payload, total, &decoded) != QW_STATUS_OK) {
        free(payload);
        return QW_STATUS_ERR_DECODE;
    }
    free(payload);
    if (decoded.kind == QW_PAGE_IMAGE_RGB24) {
        *out_page = decoded;
        return QW_STATUS_OK;
    }
    if (decoded.kind == QW_PAGE_IMAGE_GRAY8) {
        size_t pixel_count = (size_t)decoded.width * decoded.height;
        uint8_t *rgb = (uint8_t *)malloc(pixel_count * 3u);
        size_t pixel;
        if (rgb == NULL) {
            qwimage_release_page(&decoded);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (pixel = 0u; pixel < pixel_count; ++pixel) {
            rgb[pixel * 3u] = decoded.data[pixel];
            rgb[pixel * 3u + 1u] = decoded.data[pixel];
            rgb[pixel * 3u + 2u] = decoded.data[pixel];
        }
        qwimage_release_page(&decoded);
        out_page->data = rgb;
        out_page->size = pixel_count * 3u;
        out_page->kind = QW_PAGE_IMAGE_RGB24;
        out_page->width = decoded.width;
        out_page->height = decoded.height;
        return QW_STATUS_OK;
    }
    qwimage_release_page(&decoded);
    return QW_STATUS_ERR_UNSUPPORTED;
}

/* Decodes DICOM RLE (transfer syntax 1.2.840.10008.1.2.5): a 64-byte
 * segment table followed by PackBits byte planes, ordered by byte
 * significance and colour plane. */
static int dcm_decode_rle(const uint8_t *payload, size_t size,
                          const QwDcmHeader *header,
                          QwBasePageImage *out_page)
{
    uint32_t segments;
    uint32_t rows;
    uint32_t columns;
    uint32_t offsets[15];
    size_t bytes_per_sample;
    size_t plane_size;
    size_t pixel_count;
    uint8_t *planes;
    uint8_t *rgb;
    uint32_t segment;
    size_t pixel;

    if (size < 64u) return QW_STATUS_ERR_FORMAT;
    segments = qwimage_read_u32_le(payload);
    rows = header->height;
    columns = header->width;
    bytes_per_sample = header->bits_allocated / 8u;
    if (rows == 0u || columns == 0u ||
        segments != header->samples_per_pixel * bytes_per_sample ||
        segments > 15u) {
        return QW_STATUS_ERR_FORMAT;
    }
    for (segment = 0u; segment < 15u; ++segment) {
        offsets[segment] = qwimage_read_u32_le(payload + 4u + segment * 4u);
    }
    if ((size_t)columns > SIZE_MAX / rows) return QW_STATUS_ERR_FORMAT;
    plane_size = (size_t)columns * rows;
    pixel_count = plane_size;
    if (plane_size > SIZE_MAX / segments) return QW_STATUS_ERR_FORMAT;
    planes = (uint8_t *)malloc(plane_size * segments);
    if (planes == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (segment = 0u; segment < segments; ++segment) {
        size_t position = offsets[segment];
        size_t produced = 0u;
        uint8_t *plane = planes + (size_t)segment * plane_size;
        if (position == 0u || position >= size) {
            free(planes);
            return QW_STATUS_ERR_FORMAT;
        }
        while (produced < plane_size) {
            uint8_t control;
            if (position >= size) {
                free(planes);
                return QW_STATUS_ERR_FORMAT;
            }
            control = payload[position++];
            if (control <= 127u) {
                size_t count = (size_t)control + 1u;
                if (count > size - position || count > plane_size - produced) {
                    free(planes);
                    return QW_STATUS_ERR_FORMAT;
                }
                memcpy(plane + produced, payload + position, count);
                position += count;
                produced += count;
            } else if (control >= 129u) {
                size_t count = (size_t)257 - control;
                uint8_t value;
                if (position >= size || count > plane_size - produced) {
                    free(planes);
                    return QW_STATUS_ERR_FORMAT;
                }
                value = payload[position++];
                memset(plane + produced, value, count);
                produced += count;
            }
            /* 128 is a no-op. */
        }
    }
    if (pixel_count > SIZE_MAX / 3u) {
        free(planes);
        return QW_STATUS_ERR_FORMAT;
    }
    rgb = (uint8_t *)malloc(pixel_count * 3u);
    if (rgb == NULL) {
        free(planes);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (pixel = 0u; pixel < pixel_count; ++pixel) {
        if (bytes_per_sample == 1u) {
            if (segments == 1u) {
                uint8_t gray = planes[pixel];
                rgb[pixel * 3u] = gray;
                rgb[pixel * 3u + 1u] = gray;
                rgb[pixel * 3u + 2u] = gray;
            } else {
                rgb[pixel * 3u] = planes[pixel];
                rgb[pixel * 3u + 1u] = planes[plane_size + pixel];
                rgb[pixel * 3u + 2u] = planes[2u * plane_size + pixel];
            }
        } else {
            uint32_t value = ((uint32_t)planes[pixel] << 8) |
                             planes[plane_size + pixel];
            uint8_t gray = (uint8_t)((value * 255u + 32767u) / 65535u);
            rgb[pixel * 3u] = gray;
            rgb[pixel * 3u + 1u] = gray;
            rgb[pixel * 3u + 2u] = gray;
        }
    }
    free(planes);
    out_page->data = rgb;
    out_page->size = pixel_count * 3u;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = header->width;
    out_page->height = header->height;
    return QW_STATUS_OK;
}

static int dcm_decode_native(const uint8_t *bytes, size_t size,
                             const QwDcmHeader *header,
                             QwBasePageImage *out_page);

int qwimage_dcm_frame_count(const uint8_t *data, size_t size,
                            size_t *out_count);
int qwimage_dcm_decode_frame(const void *data, size_t size, size_t index,
                             QwBasePageImage *out_page);

int qwimage_dcm_probe(const void *data, size_t size)
{
    QwDcmHeader header;
    return dcm_read_header(data, size, &header);
}

int qwimage_dcm_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwDcmHeader header;
    if (!out_page || !dcm_read_header(data, size, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (header.compressed != 0) {
        return dcm_decode_encapsulated(bytes, size, &header, out_page);
    }
    return dcm_decode_native(bytes, size, &header, out_page);
}

int qwimage_dcm_frame_count(const uint8_t *data, size_t size,
                            size_t *out_count)
{
    QwDcmHeader header;
    if (data == NULL || size == 0u || out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!dcm_read_header(data, size, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    *out_count = header.frame_count ? header.frame_count : 1u;
    return QW_STATUS_OK;
}

int qwimage_dcm_decode_frame(const void *data, size_t size, size_t index,
                             QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwDcmHeader header;
    if (!out_page || !dcm_read_header(data, size, &header)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (index >= header.frame_count) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (header.compressed == 0) {
        size_t frame_bytes = header.pixel_count *
                             (header.bits_allocated / 8u);
        QwDcmHeader shifted = header;
        shifted.pixel_offset += index * frame_bytes;
        return dcm_decode_native(bytes, size, &shifted, out_page);
    }
    /* Encapsulated: use the basic offset table when present, otherwise
     * assume one fragment per frame (the ImageMagick layout). */
    {
        size_t position = header.pixel_offset;
        size_t frame = 0u;
        int first = 1;
        size_t table_length = 0u;
        size_t table_position = 0u;
        size_t frag_base = 0u;
        size_t frame_start = 0u;
        size_t frame_end = 0u;
        int has_offsets = 0;
        size_t collected = 0u;
        uint8_t *collected_bytes = NULL;
        if (position + 8u <= size) {
            table_length = qwimage_read_u32_le(bytes + position + 4u);
            table_position = position + 8u;
            if ((size_t)table_length <= size - table_position) {
                frag_base = table_position + (size_t)table_length;
                if ((size_t)table_length >= (index + 1u) * 4u) {
                    has_offsets = 1;
                    frame_start = qwimage_read_u32_le(bytes + table_position +
                                                      index * 4u);
                    if ((size_t)table_length >= (index + 2u) * 4u) {
                        frame_end = qwimage_read_u32_le(
                            bytes + table_position + (index + 1u) * 4u);
                    }
                }
            }
        }
        for (;;) {
            uint16_t group;
            uint16_t element;
            uint32_t length;
            if (position + 8u > size) {
                free(collected_bytes);
                return QW_STATUS_ERR_FORMAT;
            }
            group = qwimage_read_u16_le(bytes + position);
            element = qwimage_read_u16_le(bytes + position + 2u);
            length = qwimage_read_u32_le(bytes + position + 4u);
            position += 8u;
            if (group == 0xFFFEu && element == 0xE0DDu) break;
            if ((size_t)length > size - position) {
                free(collected_bytes);
                return QW_STATUS_ERR_FORMAT;
            }
            if (first) {
                /* Basic offset table: not a frame. */
                first = 0;
                position += (size_t)length;
                continue;
            }
            if (has_offsets) {
                size_t item_offset = (position - 8u) - frag_base;
                if (frame_end != 0u && item_offset >= frame_end) break;
                if (item_offset >= frame_start) {
                    uint8_t *grown = (uint8_t *)realloc(
                        collected_bytes, collected + (size_t)length);
                    if (grown == NULL) {
                        free(collected_bytes);
                        return QW_STATUS_ERR_OUT_OF_MEMORY;
                    }
                    collected_bytes = grown;
                    memcpy(collected_bytes + collected, bytes + position,
                           (size_t)length);
                    collected += (size_t)length;
                }
                position += (size_t)length;
                continue;
            }
            if (frame == index) {
                size_t synthetic_size = 8u + 8u + (size_t)length + 8u;
                uint8_t *synthetic = (uint8_t *)malloc(synthetic_size);
                QwDcmHeader frame_header = header;
                size_t offset = 0u;
                int rc;
                if (synthetic == NULL) {
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                synthetic[offset++] = 0xFEu;
                synthetic[offset++] = 0xFFu;
                synthetic[offset++] = 0x00u;
                synthetic[offset++] = 0xE0u;
                synthetic[offset++] = 0u;
                synthetic[offset++] = 0u;
                synthetic[offset++] = 0u;
                synthetic[offset++] = 0u;
                synthetic[offset++] = 0xFEu;
                synthetic[offset++] = 0xFFu;
                synthetic[offset++] = 0x00u;
                synthetic[offset++] = 0xE0u;
                synthetic[offset++] = (uint8_t)(length & 0xFFu);
                synthetic[offset++] = (uint8_t)((length >> 8u) & 0xFFu);
                synthetic[offset++] = (uint8_t)((length >> 16u) & 0xFFu);
                synthetic[offset++] = (uint8_t)((length >> 24u) & 0xFFu);
                memcpy(synthetic + offset, bytes + position, (size_t)length);
                offset += (size_t)length;
                synthetic[offset++] = 0xFEu;
                synthetic[offset++] = 0xFFu;
                synthetic[offset++] = 0xDDu;
                synthetic[offset++] = 0xE0u;
                synthetic[offset++] = 0u;
                synthetic[offset++] = 0u;
                synthetic[offset++] = 0u;
                synthetic[offset++] = 0u;
                frame_header.frame_count = 1u;
                frame_header.pixel_offset = 0u;
                frame_header.pixel_length = (size_t)length;
                rc = dcm_decode_encapsulated(synthetic, synthetic_size,
                                             &frame_header, out_page);
                free(synthetic);
                free(collected_bytes);
                return rc;
            }
            frame++;
            position += (size_t)length;
        }
        if (has_offsets && collected > 0u) {
            size_t synthetic_size = 8u + 8u + collected + 8u;
            uint8_t *synthetic = (uint8_t *)malloc(synthetic_size);
            QwDcmHeader frame_header = header;
            size_t offset = 0u;
            int rc;
            if (synthetic == NULL) {
                free(collected_bytes);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            synthetic[offset++] = 0xFEu;
            synthetic[offset++] = 0xFFu;
            synthetic[offset++] = 0x00u;
            synthetic[offset++] = 0xE0u;
            synthetic[offset++] = 0u;
            synthetic[offset++] = 0u;
            synthetic[offset++] = 0u;
            synthetic[offset++] = 0u;
            synthetic[offset++] = 0xFEu;
            synthetic[offset++] = 0xFFu;
            synthetic[offset++] = 0x00u;
            synthetic[offset++] = 0xE0u;
            synthetic[offset++] = (uint8_t)(collected & 0xFFu);
            synthetic[offset++] = (uint8_t)((collected >> 8u) & 0xFFu);
            synthetic[offset++] = (uint8_t)((collected >> 16u) & 0xFFu);
            synthetic[offset++] = (uint8_t)((collected >> 24u) & 0xFFu);
            memcpy(synthetic + offset, collected_bytes, collected);
            offset += collected;
            synthetic[offset++] = 0xFEu;
            synthetic[offset++] = 0xFFu;
            synthetic[offset++] = 0xDDu;
            synthetic[offset++] = 0xE0u;
            synthetic[offset++] = 0u;
            synthetic[offset++] = 0u;
            synthetic[offset++] = 0u;
            synthetic[offset++] = 0u;
            frame_header.frame_count = 1u;
            frame_header.pixel_offset = 0u;
            frame_header.pixel_length = collected;
            rc = dcm_decode_encapsulated(synthetic, synthetic_size,
                                         &frame_header, out_page);
            free(synthetic);
            free(collected_bytes);
            return rc;
        }
        free(collected_bytes);
    }
    return QW_STATUS_ERR_FORMAT;
}

static int dcm_decode_native(const uint8_t *bytes, size_t size,
                             const QwDcmHeader *header,
                             QwBasePageImage *out_page)
{
    uint8_t *pixels;
    size_t output_size;
    uint32_t shift;
    uint32_t maximum;
    (void)size;
    memset(out_page, 0, sizeof(*out_page));
    output_size = header->pixel_count * 3u;
    pixels = (uint8_t *)malloc(output_size);
    if (!pixels) return QW_STATUS_ERR_OUT_OF_MEMORY;
    shift = header->high_bit + 1u - header->bits_stored;
    maximum = header->bits_stored == 16u ? 65535u :
              ((1u << header->bits_stored) - 1u);
    for (size_t i = 0u; i < header->pixel_count; ++i) {
        if (header->samples_per_pixel == 1u) {
            const uint8_t *sample = bytes + header->pixel_offset +
                                    i * (header->bits_allocated / 8u);
            uint32_t value = header->bits_allocated == 8u
                                 ? sample[0] : qwimage_read_u16_le(sample);
            uint8_t gray;
            value = (value >> shift) & maximum;
            gray = (uint8_t)((value * 255u + maximum / 2u) / maximum);
            if (header->photometric == DCM_PHOTOMETRIC_MONOCHROME1) {
                gray = (uint8_t)(255u - gray);
            }
            pixels[i * 3u] = pixels[i * 3u + 1u] = pixels[i * 3u + 2u] = gray;
        } else {
            for (size_t channel = 0u; channel < 3u; ++channel) {
                size_t sample_index = header->planar_configuration == 0u
                                          ? i * 3u + channel
                                          : channel * header->pixel_count + i;
                const uint8_t *sample = bytes + header->pixel_offset +
                    sample_index * (header->bits_allocated / 8u);
                uint32_t value = header->bits_allocated == 8u
                                     ? sample[0] : qwimage_read_u16_le(sample);
                value = (value >> shift) & maximum;
                pixels[i * 3u + channel] = (uint8_t)(
                    (value * 255u + maximum / 2u) / maximum);
            }
        }
    }
    out_page->data = pixels;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = header->width;
    out_page->height = header->height;
    return QW_STATUS_OK;
}
