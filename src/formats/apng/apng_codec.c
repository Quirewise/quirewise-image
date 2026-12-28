/*
 * APNG frame composition.
 *
 * An APNG is a PNG whose default image (the IDAT stream) may be the first
 * animation frame or a separate static image, followed by fcTL/fdAT chunks
 * describing local frames. This translation unit parses the full chunk stream,
 * assembles each frame's compressed data from all of its IDAT (frame 0 only)
 * or fdAT chunks, decodes the frame through the standalone quirewise-png
 * package and composites it onto an RGBA canvas following the APNG
 * specification:
 *
 *   - canvas initialised to fully transparent black;
 *   - frames are rendered in display order at their (x, y) offsets;
 *   - blend_op SOURCE (0) replaces the frame rectangle, OVER (1) performs
 *     straight-alpha source-over (through the pixel adapter);
 *   - dispose_op NONE (0) keeps the canvas, BACKGROUND (1) clears the frame
 *     rectangle to transparent black, PREVIOUS (2) restores the rectangle's
 *     pre-render contents.
 *
 * Index semantics (documented in include/quirewise/image/pixels.h and
 * docs/format-families.md):
 *   - frame_count = acTL num_frames and must equal the number of fcTL chunks;
 *   - when the first fcTL precedes IDAT, the default image is animation
 *     frame 0 and index 0 returns it composed onto the canvas;
 *   - when the first fcTL follows IDAT, the default image is only reachable
 *     through the static PNG/Pixels default decode and index 0 is the first
 *     animation frame (the first fdAT frame);
 *   - index >= frame_count returns INVALID_ARGUMENT.
 *
 * Resource limits: canvas <= 32768 per side, <= 20,000,000 pixels and
 * <= 80,000,000 bytes, at most 4096 frames (same ceiling as the WebP package) and at
 * most 1,000,000,000 total frame pixels. Violations return RESOURCE_LIMIT.
 * All chunk CRCs are validated; structural inconsistencies return FORMAT.
 */

#include "quirewise/image/pixels.h"

#include "adapters.h"
#include "image_internal.h"
#include "internal/image_pixel_adapter.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define APNG_MAX_FRAMES ((size_t)4096u)
#define APNG_MAX_DIMENSION ((size_t)32768u)
#define APNG_MAX_PIXELS ((size_t)20000000u)
#define APNG_MAX_BYTES ((size_t)80000000u)
#define APNG_MAX_TOTAL_FRAME_PIXELS ((size_t)1000000000u)

#define APNG_DISPOSE_NONE 0u
#define APNG_DISPOSE_BACKGROUND 1u
#define APNG_DISPOSE_PREVIOUS 2u
#define APNG_BLEND_SOURCE 0u
#define APNG_BLEND_OVER 1u

typedef struct ApngSpan {
    size_t offset;
    size_t length;
} ApngSpan;

typedef struct ApngFrame {
    uint32_t width;
    uint32_t height;
    uint32_t x;
    uint32_t y;
    uint16_t delay_num;
    uint16_t delay_den;
    uint8_t dispose_op;
    uint8_t blend_op;
    ApngSpan *spans;
    size_t span_count;
    size_t span_capacity;
    size_t data_size;
    int from_idat;
} ApngFrame;

typedef struct ApngInfo {
    uint8_t ihdr[13];
    uint32_t width;
    uint32_t height;
    uint32_t num_frames;
    uint32_t num_plays;
    uint8_t color_type;
    const uint8_t *plte;
    size_t plte_size;
    const uint8_t *trns;
    size_t trns_size;
    ApngFrame *frames;
    size_t frame_count;
    size_t frame_capacity;
    size_t total_frame_pixels;
    int have_ihdr;
    int have_actl;
    int have_plte;
    int have_trns;
    int have_iend;
    int saw_idat;
    int saw_fdat;
    int first_fctl_before_idat;
    int default_in_animation;
} ApngInfo;

static uint32_t apng_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t index;
    for (index = 0u; index < size; ++index) {
        unsigned bit;
        crc ^= data[index];
        for (bit = 0u; bit < 8u; ++bit) {
            crc = (crc >> 1u) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t apng_read_u32_be(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

static uint16_t apng_read_u16_be(const uint8_t *bytes)
{
    return (uint16_t)(((uint16_t)bytes[0] << 8) | (uint16_t)bytes[1]);
}

static void apng_write_u32_be(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)((value >> 24) & 0xFFu);
    bytes[1] = (uint8_t)((value >> 16) & 0xFFu);
    bytes[2] = (uint8_t)((value >> 8) & 0xFFu);
    bytes[3] = (uint8_t)(value & 0xFFu);
}

/* Writes one PNG chunk into the buffer at *position. */
static void apng_put_chunk(uint8_t *buffer, size_t *position,
                           const char *type, const uint8_t *payload,
                           size_t payload_size)
{
    uint32_t crc;
    apng_write_u32_be(buffer + *position, (uint32_t)payload_size);
    memcpy(buffer + *position + 4u, type, 4u);
    if (payload_size > 0u) {
        memcpy(buffer + *position + 8u, payload, payload_size);
    }
    crc = apng_crc32(buffer + *position + 4u, 4u + payload_size);
    apng_write_u32_be(buffer + *position + 8u + payload_size, crc);
    *position += 12u + payload_size;
}

int qwimage_apng_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 8u;
    if (data == NULL || size < 16u ||
        memcmp(bytes, "\x89PNG\r\n\x1a\n", 8u) != 0) {
        return 0;
    }
    while (position + 12u <= size) {
        uint32_t length = apng_read_u32_be(bytes + position);
        const uint8_t *type = bytes + position + 4u;
        if (memcmp(type, "IDAT", 4u) == 0 || memcmp(type, "IEND", 4u) == 0) {
            return 0;
        }
        if (memcmp(type, "acTL", 4u) == 0) {
            return 1;
        }
        if ((size_t)length > size - position - 12u) {
            return 0;
        }
        position += 12u + (size_t)length;
    }
    return 0;
}

static void apng_info_clear(ApngInfo *info)
{
    size_t index;
    if (info == NULL) {
        return;
    }
    for (index = 0u; index < info->frame_count; ++index) {
        free(info->frames[index].spans);
    }
    free(info->frames);
    memset(info, 0, sizeof(*info));
}

static int apng_frame_append(ApngInfo *info)
{
    ApngFrame *grown;
    size_t capacity;
    if (info->frame_count >= APNG_MAX_FRAMES) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (info->frame_count == info->frame_capacity) {
        capacity = info->frame_capacity == 0u ? 8u : info->frame_capacity * 2u;
        if (capacity > APNG_MAX_FRAMES) {
            capacity = APNG_MAX_FRAMES;
        }
        grown = (ApngFrame *)realloc(info->frames, capacity * sizeof(*grown));
        if (grown == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        info->frames = grown;
        info->frame_capacity = capacity;
    }
    memset(&info->frames[info->frame_count], 0, sizeof(ApngFrame));
    info->frame_count += 1u;
    return QW_STATUS_OK;
}

static int apng_frame_add_span(ApngFrame *frame, size_t offset, size_t length)
{
    ApngSpan *grown;
    size_t capacity;
    if (length > SIZE_MAX - frame->data_size) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (frame->span_count == frame->span_capacity) {
        capacity = frame->span_capacity == 0u ? 4u : frame->span_capacity * 2u;
        grown = (ApngSpan *)realloc(frame->spans, capacity * sizeof(*grown));
        if (grown == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        frame->spans = grown;
        frame->span_capacity = capacity;
    }
    frame->spans[frame->span_count].offset = offset;
    frame->spans[frame->span_count].length = length;
    frame->span_count += 1u;
    frame->data_size += length;
    return QW_STATUS_OK;
}

/* Parses and validates the whole APNG chunk stream. `info->plte`/`trns` point
 * into `data`; frames own their span lists. On error info is cleared. */
static int apng_parse(const void *data, size_t size, ApngInfo *info)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 8u;
    uint32_t next_seq = 0u;
    int status = QW_STATUS_ERR_FORMAT;

    memset(info, 0, sizeof(*info));
    if (data == NULL || size < 16u ||
        memcmp(bytes, "\x89PNG\r\n\x1a\n", 8u) != 0) {
        return QW_STATUS_ERR_FORMAT;
    }
    while (position + 12u <= size) {
        uint32_t length = apng_read_u32_be(bytes + position);
        const uint8_t *type = bytes + position + 4u;
        const uint8_t *payload = bytes + position + 8u;
        size_t chunk_size = (size_t)length;

        if (chunk_size > size - position - 12u) {
            status = QW_STATUS_ERR_FORMAT;
            goto done;
        }
        if (apng_crc32(type, 4u + chunk_size) !=
            apng_read_u32_be(payload + chunk_size)) {
            status = QW_STATUS_ERR_FORMAT;
            goto done;
        }
        if (memcmp(type, "IHDR", 4u) == 0) {
            if (info->have_ihdr || position != 8u || chunk_size < 13u) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            memcpy(info->ihdr, payload, 13u);
            info->width = apng_read_u32_be(payload);
            info->height = apng_read_u32_be(payload + 4u);
            info->color_type = payload[9];
            info->have_ihdr = 1;
            if (info->width == 0u || info->height == 0u ||
                (size_t)info->width > APNG_MAX_DIMENSION ||
                (size_t)info->height > APNG_MAX_DIMENSION ||
                (size_t)info->width >
                    APNG_MAX_PIXELS / (size_t)info->height) {
                status = QW_STATUS_ERR_RESOURCE_LIMIT;
                goto done;
            }
            if ((size_t)info->width * (size_t)info->height >
                APNG_MAX_BYTES / 4u) {
                status = QW_STATUS_ERR_RESOURCE_LIMIT;
                goto done;
            }
            if (info->color_type != 0u && info->color_type != 2u &&
                info->color_type != 3u && info->color_type != 4u &&
                info->color_type != 6u) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
        } else if (memcmp(type, "acTL", 4u) == 0) {
            if (info->have_actl || info->saw_idat || chunk_size < 8u) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            info->num_frames = apng_read_u32_be(payload);
            info->num_plays = apng_read_u32_be(payload + 4u);
            info->have_actl = 1;
            if (info->num_frames == 0u) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            if ((size_t)info->num_frames > APNG_MAX_FRAMES) {
                status = QW_STATUS_ERR_RESOURCE_LIMIT;
                goto done;
            }
        } else if (memcmp(type, "fcTL", 4u) == 0) {
            ApngFrame *frame;
            uint32_t frame_w;
            uint32_t frame_h;
            uint32_t frame_x;
            uint32_t frame_y;
            size_t frame_pixels;
            if (!info->have_ihdr || !info->have_actl || chunk_size < 26u) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            if (apng_read_u32_be(payload) != next_seq) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            next_seq += 1u;
            frame_w = apng_read_u32_be(payload + 4u);
            frame_h = apng_read_u32_be(payload + 8u);
            frame_x = apng_read_u32_be(payload + 12u);
            frame_y = apng_read_u32_be(payload + 16u);
            if (frame_w == 0u || frame_h == 0u ||
                (size_t)frame_w > APNG_MAX_DIMENSION ||
                (size_t)frame_h > APNG_MAX_DIMENSION ||
                frame_x > info->width || frame_y > info->height ||
                frame_w > info->width - frame_x ||
                frame_h > info->height - frame_y ||
                payload[24] > APNG_DISPOSE_PREVIOUS ||
                payload[25] > APNG_BLEND_OVER) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            if (info->frame_count == 0u) {
                info->first_fctl_before_idat = !info->saw_idat;
            }
            if ((size_t)frame_w >
                APNG_MAX_TOTAL_FRAME_PIXELS / (size_t)frame_h) {
                status = QW_STATUS_ERR_RESOURCE_LIMIT;
                goto done;
            }
            frame_pixels = (size_t)frame_w * (size_t)frame_h;
            if (frame_pixels >
                APNG_MAX_TOTAL_FRAME_PIXELS - info->total_frame_pixels) {
                status = QW_STATUS_ERR_RESOURCE_LIMIT;
                goto done;
            }
            info->total_frame_pixels += frame_pixels;
            status = apng_frame_append(info);
            if (status != QW_STATUS_OK) {
                goto done;
            }
            frame = &info->frames[info->frame_count - 1u];
            frame->width = frame_w;
            frame->height = frame_h;
            frame->x = frame_x;
            frame->y = frame_y;
            frame->delay_num = apng_read_u16_be(payload + 20u);
            frame->delay_den = apng_read_u16_be(payload + 22u);
            frame->dispose_op = payload[24];
            frame->blend_op = payload[25];
            status = QW_STATUS_ERR_FORMAT;
        } else if (memcmp(type, "IDAT", 4u) == 0) {
            if (!info->have_ihdr || !info->have_actl || info->saw_fdat) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            if (info->frame_count == 0u) {
                /* Default image only; the first fcTL appears after IDAT. */
                info->saw_idat = 1;
            } else if (info->frame_count == 1u &&
                       info->first_fctl_before_idat) {
                ApngFrame *frame = &info->frames[0];
                if (!frame->from_idat) {
                    frame->from_idat = 1;
                }
                if (chunk_size > 0u) {
                    status = apng_frame_add_span(frame, position + 8u,
                                                 chunk_size);
                    if (status != QW_STATUS_OK) {
                        goto done;
                    }
                }
                status = QW_STATUS_ERR_FORMAT;
                info->saw_idat = 1;
            } else {
                /* IDAT after a later fcTL or after fdAT is not valid APNG. */
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
        } else if (memcmp(type, "fdAT", 4u) == 0) {
            ApngFrame *frame;
            if (!info->have_ihdr || !info->have_actl ||
                info->frame_count == 0u || chunk_size < 5u) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            if (apng_read_u32_be(payload) != next_seq) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            next_seq += 1u;
            if (info->frame_count == 1u && info->first_fctl_before_idat) {
                /* Frame 0 of an animation whose default image is part of the
                 * animation must be carried by IDAT. */
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            frame = &info->frames[info->frame_count - 1u];
            status = apng_frame_add_span(frame, position + 12u,
                                         chunk_size - 4u);
            if (status != QW_STATUS_OK) {
                goto done;
            }
            info->saw_fdat = 1;
            status = QW_STATUS_ERR_FORMAT;
        } else if (memcmp(type, "PLTE", 4u) == 0) {
            if (!info->have_plte && !info->saw_idat) {
                info->plte = payload;
                info->plte_size = chunk_size;
                info->have_plte = 1;
            }
        } else if (memcmp(type, "tRNS", 4u) == 0) {
            if (!info->have_trns && !info->saw_idat) {
                info->trns = payload;
                info->trns_size = chunk_size;
                info->have_trns = 1;
            }
        } else if (memcmp(type, "IEND", 4u) == 0) {
            info->have_iend = 1;
            break;
        }
        position += 12u + chunk_size;
    }

    if (!info->have_ihdr || !info->have_actl || !info->have_iend ||
        !info->saw_idat || info->frame_count == 0u) {
        status = QW_STATUS_ERR_FORMAT;
        goto done;
    }
    /* acTL num_frames must match the actual fcTL count (page_count
     * consistency); a truncated or inconsistent animation must not report a
     * usable page count. */
    if (info->frame_count != (size_t)info->num_frames) {
        status = QW_STATUS_ERR_FORMAT;
        goto done;
    }
    info->default_in_animation = info->first_fctl_before_idat;
    {
        size_t index;
        for (index = 0u; index < info->frame_count; ++index) {
            ApngFrame *frame = &info->frames[index];
            if (frame->data_size == 0u || frame->span_count == 0u) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            if (index == 0u && info->default_in_animation &&
                !frame->from_idat) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
            if (index == 0u && !info->default_in_animation &&
                frame->from_idat) {
                status = QW_STATUS_ERR_FORMAT;
                goto done;
            }
        }
    }
    return QW_STATUS_OK;

done:
    apng_info_clear(info);
    return status;
}

int qwimage_apng_frame_count(const uint8_t *data, size_t size,
                             size_t *out_count)
{
    ApngInfo info;
    int status;
    if (out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (!qwimage_apng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    status = apng_parse(data, size, &info);
    if (status != QW_STATUS_OK) {
        return status;
    }
    *out_count = info.frame_count;
    apng_info_clear(&info);
    return QW_STATUS_OK;
}

int qwimage_apng_timing(const uint8_t *data, size_t size, size_t frame_index,
                        uint32_t *out_delay_ms, uint32_t *out_loop_count,
                        int *out_has_loop)
{
    ApngInfo info;
    int status;
    uint32_t denominator;
    if (!data || size == 0u || !out_delay_ms || !out_loop_count ||
        !out_has_loop) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_delay_ms = 0u;
    *out_loop_count = 0u;
    *out_has_loop = 0;
    if (!qwimage_apng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    status = apng_parse(data, size, &info);
    if (status != QW_STATUS_OK) return status;
    if (frame_index >= info.frame_count) {
        apng_info_clear(&info);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    denominator = info.frames[frame_index].delay_den != 0u
                      ? (uint32_t)info.frames[frame_index].delay_den
                      : 100u;
    *out_delay_ms = (uint32_t)((uint64_t)info.frames[frame_index].delay_num *
                               1000u / denominator);
    *out_loop_count = info.num_plays;
    *out_has_loop = 1;
    apng_info_clear(&info);
    return QW_STATUS_OK;
}

/* Assembles the frame's compressed data (all IDAT/fdAT spans) into one PNG
 * byte stream with the frame's own dimensions and the global IHDR parameters,
 * palette and transparency. */
static int apng_frame_png(const uint8_t *bytes, const ApngInfo *info,
                          size_t index, uint8_t **out_png, size_t *out_size)
{
    const ApngFrame *frame = &info->frames[index];
    uint8_t *data = NULL;
    uint8_t *png = NULL;
    uint8_t ihdr[13];
    size_t data_size = frame->data_size;
    size_t plte_size = info->have_plte ? info->plte_size : 0u;
    size_t trns_size = info->have_trns ? info->trns_size : 0u;
    size_t total;
    size_t position;
    size_t span;
    size_t copied = 0u;

    if (data_size == 0u || plte_size > SIZE_MAX - 128u ||
        trns_size > SIZE_MAX - 128u - plte_size ||
        data_size > SIZE_MAX - 128u - plte_size - trns_size) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    total = 81u + plte_size + trns_size + data_size;
    data = (uint8_t *)malloc(data_size);
    if (data == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (span = 0u; span < frame->span_count; ++span) {
        size_t offset = frame->spans[span].offset;
        size_t length = frame->spans[span].length;
        if (length > data_size - copied ||
            offset > SIZE_MAX - length) {
            free(data);
            return QW_STATUS_ERR_FORMAT;
        }
        memcpy(data + copied, bytes + offset, length);
        copied += length;
    }
    if (copied != data_size) {
        free(data);
        return QW_STATUS_ERR_FORMAT;
    }
    png = (uint8_t *)malloc(total);
    if (png == NULL) {
        free(data);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(png, "\x89PNG\r\n\x1a\n", 8u);
    position = 8u;
    memcpy(ihdr, info->ihdr, 13u);
    apng_write_u32_be(ihdr, frame->width);
    apng_write_u32_be(ihdr + 4u, frame->height);
    apng_put_chunk(png, &position, "IHDR", ihdr, 13u);
    if (plte_size > 0u) {
        apng_put_chunk(png, &position, "PLTE", info->plte, plte_size);
    }
    if (trns_size > 0u) {
        apng_put_chunk(png, &position, "tRNS", info->trns, trns_size);
    }
    apng_put_chunk(png, &position, "IDAT", data, data_size);
    apng_put_chunk(png, &position, "IEND", NULL, 0u);
    free(data);
    *out_png = png;
    *out_size = position;
    return QW_STATUS_OK;
}

/* Output pixel format of the composed canvas: RGBA32 when the APNG carries
 * alpha (colour types 4/6 or tRNS on 0/2/3), GRAY8 for opaque grayscale and
 * RGB24 otherwise. This matches the static PNG decode format. */
static QwImagePixelFormat apng_output_format(const ApngInfo *info)
{
    int has_alpha =
        info->color_type == 4u || info->color_type == 6u ||
        (info->trns_size > 0u &&
         (info->color_type == 0u || info->color_type == 2u ||
          info->color_type == 3u));
    if (has_alpha) {
        return QWIMAGE_PIXEL_RGBA32;
    }
    if (info->color_type == 0u) {
        return QWIMAGE_PIXEL_GRAY8;
    }
    return QWIMAGE_PIXEL_RGB24;
}

static QwImagePixelFormat apng_page_format(int kind)
{
    if (kind == QW_PAGE_IMAGE_GRAY8) {
        return QWIMAGE_PIXEL_GRAY8;
    }
    if (kind == QW_PAGE_IMAGE_RGB24) {
        return QWIMAGE_PIXEL_RGB24;
    }
    if (kind == QW_PAGE_IMAGE_RGBA32) {
        return QWIMAGE_PIXEL_RGBA32;
    }
    return 0;
}

/* Non-alpha APNG colour types (opaque RGB/gray) can still leave transparent
 * canvas pixels when a local frame does not cover the whole canvas; in that
 * case the composed frame must be RGBA32 so the transparency is preserved. */
static int apng_canvas_has_transparency(const uint8_t *canvas,
                                        size_t pixel_count)
{
    size_t index;
    for (index = 0u; index < pixel_count; ++index) {
        if (canvas[index * 4u + 3u] != 255u) {
            return 1;
        }
    }
    return 0;
}

static void apng_rect_rows(uint8_t *canvas, size_t canvas_width,
                           const ApngFrame *frame, size_t row,
                           uint8_t *out_row)
{
    size_t offset =
        ((size_t)frame->y + row) * canvas_width + (size_t)frame->x;
    memcpy(out_row, canvas + offset * 4u, (size_t)frame->width * 4u);
}

static void apng_store_rows(uint8_t *canvas, size_t canvas_width,
                            const ApngFrame *frame, size_t row,
                            const uint8_t *in_row)
{
    size_t offset =
        ((size_t)frame->y + row) * canvas_width + (size_t)frame->x;
    memcpy(canvas + offset * 4u, in_row, (size_t)frame->width * 4u);
}

/* Composes frames 0..target on a transparent RGBA canvas. Returns the canvas
 * buffer on success (caller frees). */
static QwStatus apng_compose(const uint8_t *bytes, const ApngInfo *info,
                             size_t target, uint8_t **out_canvas)
{
    size_t width = info->width;
    size_t height = info->height;
    size_t canvas_bytes = width * height * 4u;
    uint8_t *canvas = NULL;
    size_t frame_index;

    *out_canvas = NULL;
    canvas = (uint8_t *)calloc(1u, canvas_bytes);
    if (canvas == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (frame_index = 0u; frame_index <= target; ++frame_index) {
        const ApngFrame *frame = &info->frames[frame_index];
        size_t frame_w = frame->width;
        size_t frame_h = frame->height;
        size_t region_bytes = frame_w * frame_h * 4u;
        uint8_t *saved = NULL;
        uint8_t *png = NULL;
        size_t png_size = 0u;
        QwPageImage frame_page;
        QwImagePixels source_view;
        QwImagePixels overlay;
        QwStatus status;
        QwImagePixelFormat page_format;
        size_t row;

        memset(&frame_page, 0, sizeof(frame_page));
        memset(&source_view, 0, sizeof(source_view));
        memset(&overlay, 0, sizeof(overlay));

        if (qwimage_decode_cancel_poll()) {
            free(canvas);
            return QW_STATUS_ERR_CANCELLED;
        }
        if (frame_index < target &&
            frame->dispose_op == APNG_DISPOSE_PREVIOUS) {
            saved = (uint8_t *)malloc(region_bytes);
            if (saved == NULL) {
                free(canvas);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            for (row = 0u; row < frame_h; ++row) {
                apng_rect_rows(canvas, width, frame, row,
                               saved + row * frame_w * 4u);
            }
        }

        status = (QwStatus)apng_frame_png(bytes, info, frame_index, &png,
                                          &png_size);
        if (status != QW_STATUS_OK) {
            free(saved);
            free(canvas);
            return status;
        }
        if (qwimage_decode_cancel_poll()) {
            qwimage_release_page(&frame_page);
            free(saved);
            free(canvas);
            return QW_STATUS_ERR_CANCELLED;
        }
        status = (QwStatus)qwimage_png_decode_page(png, png_size, &frame_page);
        free(png);
        if (status != QW_STATUS_OK) {
            free(saved);
            free(canvas);
            return status;
        }
        if (qwimage_decode_cancel_poll()) {
            qwimage_release_page(&frame_page);
            free(saved);
            free(canvas);
            return QW_STATUS_ERR_CANCELLED;
        }
        page_format = apng_page_format(frame_page.kind);
        if (frame_page.width != frame->width ||
            frame_page.height != frame->height || page_format == 0) {
            qwimage_release_page(&frame_page);
            free(saved);
            free(canvas);
            return QW_STATUS_ERR_FORMAT;
        }
        source_view.pixels = (uint8_t *)frame_page.data;
        source_view.size = frame_page.size;
        source_view.stride = frame_w * (page_format == QWIMAGE_PIXEL_GRAY8
                                            ? 1u
                                            : (page_format == QWIMAGE_PIXEL_RGB24
                                                   ? 3u
                                                   : 4u));
        source_view.width = frame->width;
        source_view.height = frame->height;
        source_view.format = page_format;
        status = qwimage_pixel_adapter_convert(&source_view,
                                               QWIMAGE_PIXEL_RGBA32, &overlay);
        qwimage_release_page(&frame_page);
        if (status != QW_STATUS_OK) {
            free(saved);
            free(canvas);
            return status;
        }
        if (frame->blend_op == APNG_BLEND_SOURCE) {
            for (row = 0u; row < frame_h; ++row) {
                apng_store_rows(canvas, width, frame, row,
                                overlay.pixels + row * overlay.stride);
            }
            qwimage_pixels_release(&overlay);
        } else {
            QwImagePixels canvas_view;
            memset(&canvas_view, 0, sizeof(canvas_view));
            canvas_view.pixels = canvas;
            canvas_view.size = canvas_bytes;
            canvas_view.stride = width * 4u;
            canvas_view.width = info->width;
            canvas_view.height = info->height;
            canvas_view.format = QWIMAGE_PIXEL_RGBA32;
            status = qwimage_pixel_adapter_composite(
                &canvas_view, &overlay, (int32_t)frame->x,
                (int32_t)frame->y, NULL);
            qwimage_pixels_release(&overlay);
            if (status != QW_STATUS_OK) {
                free(saved);
                free(canvas);
                return status;
            }
        }
        if (frame_index < target) {
            if (frame->dispose_op == APNG_DISPOSE_BACKGROUND) {
                for (row = 0u; row < frame_h; ++row) {
                    size_t offset =
                        ((size_t)frame->y + row) * width + (size_t)frame->x;
                    memset(canvas + offset * 4u, 0,
                           (size_t)frame->width * 4u);
                }
            } else if (frame->dispose_op == APNG_DISPOSE_PREVIOUS) {
                for (row = 0u; row < frame_h; ++row) {
                    apng_store_rows(canvas, width, frame, row,
                                    saved + row * frame_w * 4u);
                }
            }
        }
        qwimage_decode_accounting_composed();
        free(saved);
    }
    *out_canvas = canvas;
    return QW_STATUS_OK;
}

int qwimage_apng_decode_frame(const void *data, size_t size, size_t index,
                              QwPageImage *out_page)
{
    ApngInfo info;
    uint8_t *canvas = NULL;
    QwImagePixelFormat output_format;
    QwStatus status;
    int rc;

    if (out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (data == NULL || size == 0u || !qwimage_apng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    rc = apng_parse(data, size, &info);
    if (rc != QW_STATUS_OK) {
        return rc;
    }
    if (index >= info.frame_count) {
        apng_info_clear(&info);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = apng_compose((const uint8_t *)data, &info, index, &canvas);
    if (status != QW_STATUS_OK) {
        apng_info_clear(&info);
        return (int)status;
    }
    output_format = apng_output_format(&info);
    if (output_format != QWIMAGE_PIXEL_RGBA32 &&
        apng_canvas_has_transparency(
            canvas, (size_t)info.width * (size_t)info.height)) {
        output_format = QWIMAGE_PIXEL_RGBA32;
    }
    if (output_format == QWIMAGE_PIXEL_RGBA32) {
        out_page->data = canvas;
        out_page->size = (size_t)info.width * (size_t)info.height * 4u;
        out_page->kind = QW_PAGE_IMAGE_RGBA32;
        out_page->width = info.width;
        out_page->height = info.height;
        canvas = NULL;
    } else {
        QwImagePixels source;
        QwImagePixels converted;
        memset(&source, 0, sizeof(source));
        memset(&converted, 0, sizeof(converted));
        source.pixels = canvas;
        source.size = (size_t)info.width * (size_t)info.height * 4u;
        source.stride = (size_t)info.width * 4u;
        source.width = info.width;
        source.height = info.height;
        source.format = QWIMAGE_PIXEL_RGBA32;
        status = qwimage_pixel_adapter_convert(&source, output_format,
                                               &converted);
        if (status == QW_STATUS_OK) {
            out_page->data = converted.pixels;
            out_page->size = converted.size;
            out_page->kind = output_format == QWIMAGE_PIXEL_GRAY8
                                 ? QW_PAGE_IMAGE_GRAY8
                                 : QW_PAGE_IMAGE_RGB24;
            out_page->width = info.width;
            out_page->height = info.height;
            converted.pixels = NULL;
        }
        qwimage_pixels_release(&converted);
    }
    free(canvas);
    apng_info_clear(&info);
    return (int)status;
}
