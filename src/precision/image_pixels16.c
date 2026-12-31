/* Quirewise::Image native 16-bit raster contract, lossless 16-bit edit
 * session and explicit 8-bit down-conversion report (M8-A4/G3).
 *
 * PNG owns every PNG format rule (IHDR validation, Adam7, tRNS promotion,
 * checksums, filters, deterministic 16-bit encoding).  Image owns this raster
 * contract, the session/snapshot/undo/original semantics and diagnostics. */
#include "quirewise/image/precision.h"

#include "quirewise/image/pixels.h"
#include "quirewise/png/png.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define QW_PIXELS16_MAX_EDIT_STATES 16u

static size_t pixels16_channels(QwImagePixels16Format format)
{
    switch (format) {
    case QWIMAGE_PIXELS16_GRAY16: return 1u;
    case QWIMAGE_PIXELS16_GRAY_ALPHA32: return 2u;
    case QWIMAGE_PIXELS16_RGB48: return 3u;
    case QWIMAGE_PIXELS16_RGBA64: return 4u;
    default: return 0u;
    }
}

static int pixels16_valid(const QwImagePixels16 *image)
{
    size_t channels;
    if (image == NULL || image->samples == NULL || image->width == 0u ||
        image->height == 0u) {
        return 0;
    }
    channels = pixels16_channels(image->format);
    if (channels == 0u) return 0;
    if ((size_t)image->width > SIZE_MAX / channels) return 0;
    if (image->stride != (size_t)image->width * channels) return 0;
    if ((size_t)image->height > SIZE_MAX / image->stride) return 0;
    return image->count == image->stride * (size_t)image->height;
}

void qwimage_pixels16_decode_options_init(QwImagePixels16DecodeOptions *options)
{
    if (options == NULL) return;
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

uint32_t qwimage_pixels16_abi_version(void)
{
    return QWIMAGE_PIXELS16_ABI_VERSION;
}

int qwimage_pixels16_probe(const void *data, size_t size)
{
    static const uint8_t sig[8] = {137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u};
    const uint8_t *p = (const uint8_t *)data;
    if (p == NULL || size < 33u) return 0;
    if (memcmp(p, sig, 8u) != 0) return 0;
    if (memcmp(p + 12u, "IHDR", 4u) != 0) return 0;
    return p[24] == 16u ? 1 : 0;
}

void qwimage_pixels16_release(QwImagePixels16 *image)
{
    if (image == NULL) return;
    free(image->samples);
    memset(image, 0, sizeof(*image));
}

static QwStatus pixels16_take_png(QwPngImage16 *png, QwImagePixels16 *out)
{
    QwImagePixels16Format format;
    switch (png->format) {
    case QW_PNG_PIXEL_GRAY16: format = QWIMAGE_PIXELS16_GRAY16; break;
    case QW_PNG_PIXEL_GRAY_ALPHA32: format = QWIMAGE_PIXELS16_GRAY_ALPHA32; break;
    case QW_PNG_PIXEL_RGB48: format = QWIMAGE_PIXELS16_RGB48; break;
    case QW_PNG_PIXEL_RGBA64: format = QWIMAGE_PIXELS16_RGBA64; break;
    default:
        qwpng_image16_release(png);
        return QW_STATUS_ERR_FORMAT;
    }
    out->samples = png->samples;
    out->count = png->count;
    out->stride = png->stride;
    out->width = png->width;
    out->height = png->height;
    out->format = format;
    png->samples = NULL; /* ownership moved to the Image raster */
    qwpng_image16_release(png);
    if (!pixels16_valid(out)) {
        qwimage_pixels16_release(out);
        return QW_STATUS_ERR_FORMAT;
    }
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_decode_ex(const void *data, size_t size,
                                    const QwImagePixels16DecodeOptions *options,
                                    QwImagePixels16 *out_image)
{
    QwPngImage16 png;
    QwPngDecodeLimits limits;
    QwStatus status;
    if (out_image == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_image, 0, sizeof(*out_image));
    if (data == NULL || size == 0u) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (options != NULL && options->struct_size != 0u &&
        options->struct_size != sizeof(*options)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    qwpng_decode_limits_init(&limits);
    if (options != NULL) {
        limits.max_width = options->max_width;
        limits.max_height = options->max_height;
        if (options->max_samples != 0u) {
            if (options->max_samples > SIZE_MAX / 2u)
                return QW_STATUS_ERR_RESOURCE_LIMIT;
            limits.max_pixels = options->max_samples;
            limits.max_decoded_bytes = options->max_samples * 2u;
            limits.max_inflated_bytes = 0u;
        }
    }
    memset(&png, 0, sizeof(png));
    status = qwpng_decode16_ex((const uint8_t *)data, size, &png, &limits);
    if (status != QW_STATUS_OK) {
        qwpng_image16_release(&png);
        return status;
    }
    return pixels16_take_png(&png, out_image);
}

QwStatus qwimage_pixels16_decode(const void *data, size_t size,
                                 QwImagePixels16 *out_image)
{
    return qwimage_pixels16_decode_ex(data, size, NULL, out_image);
}

QwStatus qwimage_pixels16_encode(const QwImagePixels16 *image, const char *format,
                                 uint8_t **out_data, size_t *out_size)
{
    size_t bound;
    uint8_t *buffer;
    size_t written = 0u;
    QwStatus status;
    if (out_data == NULL || out_size == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    if (image == NULL || !pixels16_valid(image)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (format != NULL && strcmp(format, "png") != 0 && strcmp(format, "PNG") != 0)
        return QW_STATUS_ERR_UNSUPPORTED;
    switch (image->format) {
    case QWIMAGE_PIXELS16_GRAY16:
        bound = qwpng_gray16_bound(image->width, image->height);
        break;
    case QWIMAGE_PIXELS16_GRAY_ALPHA32:
        bound = qwpng_gray_alpha16_bound(image->width, image->height);
        break;
    case QWIMAGE_PIXELS16_RGB48:
        bound = qwpng_rgb16_bound(image->width, image->height);
        break;
    case QWIMAGE_PIXELS16_RGBA64:
        bound = qwpng_rgba16_bound(image->width, image->height);
        break;
    default:
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (bound == 0u) return QW_STATUS_ERR_RESOURCE_LIMIT;
    buffer = (uint8_t *)malloc(bound);
    if (buffer == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    switch (image->format) {
    case QWIMAGE_PIXELS16_GRAY16:
        status = qwpng_encode_gray16(image->samples, image->width, image->height,
                                     buffer, bound, &written);
        break;
    case QWIMAGE_PIXELS16_GRAY_ALPHA32:
        status = qwpng_encode_gray_alpha16(image->samples, image->width,
                                           image->height, buffer, bound, &written);
        break;
    case QWIMAGE_PIXELS16_RGB48:
        status = qwpng_encode_rgb16(image->samples, image->width, image->height,
                                    buffer, bound, &written);
        break;
    default:
        status = qwpng_encode_rgba16(image->samples, image->width, image->height,
                                     buffer, bound, &written);
        break;
    }
    if (status != QW_STATUS_OK || written == 0u || written > bound) {
        free(buffer);
        return status != QW_STATUS_OK ? status : QW_STATUS_ERR_INTERNAL;
    }
    if (written < bound) {
        uint8_t *shrunk = (uint8_t *)realloc(buffer, written);
        if (shrunk != NULL) buffer = shrunk;
    }
    *out_data = buffer;
    *out_size = written;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_copy(const QwImagePixels16 *source,
                               QwImagePixels16 *out_copy)
{
    uint16_t *samples;
    if (out_copy == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_copy, 0, sizeof(*out_copy));
    if (source == NULL || !pixels16_valid(source)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (source->count > SIZE_MAX / sizeof(uint16_t)) return QW_STATUS_ERR_RESOURCE_LIMIT;
    samples = (uint16_t *)malloc(source->count * sizeof(uint16_t));
    if (samples == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    memcpy(samples, source->samples, source->count * sizeof(uint16_t));
    out_copy->samples = samples;
    out_copy->count = source->count;
    out_copy->stride = source->stride;
    out_copy->width = source->width;
    out_copy->height = source->height;
    out_copy->format = source->format;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_region(const QwImagePixels16 *source, uint32_t x,
                                 uint32_t y, uint32_t width, uint32_t height,
                                 QwImagePixels16 *out_region)
{
    size_t channels;
    uint16_t *samples;
    size_t out_stride;
    uint32_t row;
    if (out_region == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_region, 0, sizeof(*out_region));
    if (source == NULL || !pixels16_valid(source)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (width == 0u || height == 0u) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (x > source->width || y > source->height ||
        width > source->width - x || height > source->height - y)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    channels = pixels16_channels(source->format);
    if ((size_t)width > SIZE_MAX / channels) return QW_STATUS_ERR_RESOURCE_LIMIT;
    out_stride = (size_t)width * channels;
    if ((size_t)height > SIZE_MAX / out_stride ||
        out_stride * height > SIZE_MAX / sizeof(uint16_t))
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    samples = (uint16_t *)malloc(out_stride * height * sizeof(uint16_t));
    if (samples == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (row = 0u; row < height; ++row) {
        memcpy(samples + (size_t)row * out_stride,
               source->samples + (size_t)(y + row) * source->stride + (size_t)x * channels,
               out_stride * sizeof(uint16_t));
    }
    out_region->samples = samples;
    out_region->count = out_stride * height;
    out_region->stride = out_stride;
    out_region->width = width;
    out_region->height = height;
    out_region->format = source->format;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_rotate(const QwImagePixels16 *source,
                                 uint32_t quarter_turns,
                                 QwImagePixels16 *out_image)
{
    size_t channels;
    uint32_t turns = quarter_turns % 4u;
    uint32_t out_w, out_h;
    size_t out_stride;
    uint16_t *samples;
    uint32_t sx, sy;
    if (out_image == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_image, 0, sizeof(*out_image));
    if (source == NULL || !pixels16_valid(source)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (turns == 0u) return qwimage_pixels16_copy(source, out_image);
    channels = pixels16_channels(source->format);
    out_w = turns == 2u ? source->width : source->height;
    out_h = turns == 2u ? source->height : source->width;
    if ((size_t)out_w > SIZE_MAX / channels) return QW_STATUS_ERR_RESOURCE_LIMIT;
    out_stride = (size_t)out_w * channels;
    if ((size_t)out_h > SIZE_MAX / out_stride ||
        out_stride * out_h > SIZE_MAX / sizeof(uint16_t))
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    samples = (uint16_t *)malloc(out_stride * out_h * sizeof(uint16_t));
    if (samples == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (sy = 0u; sy < source->height; ++sy) {
        for (sx = 0u; sx < source->width; ++sx) {
            uint32_t dx, dy;
            const uint16_t *in = source->samples + (size_t)sy * source->stride +
                                 (size_t)sx * channels;
            uint16_t *out;
            if (turns == 1u) {
                dx = source->height - 1u - sy;
                dy = sx;
            } else if (turns == 2u) {
                dx = source->width - 1u - sx;
                dy = source->height - 1u - sy;
            } else {
                dx = sy;
                dy = source->width - 1u - sx;
            }
            out = samples + (size_t)dy * out_stride + (size_t)dx * channels;
            memcpy(out, in, channels * sizeof(uint16_t));
        }
    }
    out_image->samples = samples;
    out_image->count = out_stride * out_h;
    out_image->stride = out_stride;
    out_image->width = out_w;
    out_image->height = out_h;
    out_image->format = source->format;
    return QW_STATUS_OK;
}

/* ---- edit session ------------------------------------------------------- */

struct QwImagePixels16Edit {
    QwImagePixels16 *states; /* states[0] is the original session state */
    uint64_t *ids;
    uint32_t count;
    uint64_t next_id;
    QwImagePixels16 original;
    uint8_t *original_png;
    size_t original_png_size;
};

static QwStatus edit_push(QwImagePixels16Edit *edit, const QwImagePixels16 *state)
{
    QwImagePixels16 copy;
    QwStatus status;
    if (edit->count >= QW_PIXELS16_MAX_EDIT_STATES) return QW_STATUS_ERR_RESOURCE_LIMIT;
    status = qwimage_pixels16_copy(state, &copy);
    if (status != QW_STATUS_OK) return status;
    edit->states[edit->count] = copy;
    edit->ids[edit->count] = edit->next_id++;
    edit->count += 1u;
    return QW_STATUS_OK;
}

static QwStatus edit_create_common(const QwImagePixels16 *source,
                                   QwImagePixels16Edit **out_edit)
{
    QwImagePixels16Edit *edit;
    QwStatus status;
    if (out_edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_edit = NULL;
    if (source == NULL || !pixels16_valid(source)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    edit = (QwImagePixels16Edit *)calloc(1u, sizeof(*edit));
    if (edit == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    edit->states = (QwImagePixels16 *)calloc(QW_PIXELS16_MAX_EDIT_STATES,
                                             sizeof(*edit->states));
    edit->ids = (uint64_t *)calloc(QW_PIXELS16_MAX_EDIT_STATES, sizeof(*edit->ids));
    if (edit->states == NULL || edit->ids == NULL) {
        free(edit->states);
        free(edit->ids);
        free(edit);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    edit->next_id = 1u;
    status = qwimage_pixels16_copy(source, &edit->original);
    if (status != QW_STATUS_OK) {
        free(edit->states);
        free(edit->ids);
        free(edit);
        return status;
    }
    status = edit_push(edit, source);
    if (status != QW_STATUS_OK) {
        qwimage_pixels16_release(&edit->original);
        free(edit->states);
        free(edit->ids);
        free(edit);
        return status;
    }
    *out_edit = edit;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_edit_create(const QwImagePixels16 *source,
                                      QwImagePixels16Edit **out_edit)
{
    return edit_create_common(source, out_edit);
}

QwStatus qwimage_pixels16_edit_create_from_png(const void *data, size_t size,
                                               QwImagePixels16Edit **out_edit)
{
    QwImagePixels16 decoded;
    QwStatus status;
    uint8_t *png_copy;
    if (out_edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_edit = NULL;
    if (data == NULL || size == 0u) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(&decoded, 0, sizeof(decoded));
    status = qwimage_pixels16_decode(data, size, &decoded);
    if (status != QW_STATUS_OK) return status;
    status = edit_create_common(&decoded, out_edit);
    qwimage_pixels16_release(&decoded);
    if (status != QW_STATUS_OK) return status;
    png_copy = (uint8_t *)malloc(size);
    if (png_copy == NULL) {
        qwimage_pixels16_edit_release(*out_edit);
        *out_edit = NULL;
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(png_copy, data, size);
    (*out_edit)->original_png = png_copy;
    (*out_edit)->original_png_size = size;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_edit_rotate(QwImagePixels16Edit *edit,
                                      uint32_t quarter_turns)
{
    QwImagePixels16 rotated;
    QwStatus status;
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(&rotated, 0, sizeof(rotated));
    status = qwimage_pixels16_rotate(&edit->states[edit->count - 1u],
                                     quarter_turns, &rotated);
    if (status != QW_STATUS_OK) return status;
    status = edit_push(edit, &rotated);
    qwimage_pixels16_release(&rotated);
    return status;
}

QwStatus qwimage_pixels16_edit_crop(QwImagePixels16Edit *edit, uint32_t x,
                                    uint32_t y, uint32_t width, uint32_t height)
{
    QwImagePixels16 cropped;
    QwStatus status;
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(&cropped, 0, sizeof(cropped));
    status = qwimage_pixels16_region(&edit->states[edit->count - 1u], x, y,
                                     width, height, &cropped);
    if (status != QW_STATUS_OK) return status;
    status = edit_push(edit, &cropped);
    qwimage_pixels16_release(&cropped);
    return status;
}

QwStatus qwimage_pixels16_edit_undo(QwImagePixels16Edit *edit)
{
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (edit->count < 2u) return QW_STATUS_ERR_INVALID_ARGUMENT;
    edit->count -= 1u;
    qwimage_pixels16_release(&edit->states[edit->count]);
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_edit_info(const QwImagePixels16Edit *edit,
                                    QwImagePixels16EditInfo *out_info)
{
    const QwImagePixels16 *cur;
    if (edit == NULL || out_info == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out_info->struct_size != 0u && out_info->struct_size != sizeof(*out_info))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    cur = &edit->states[edit->count - 1u];
    out_info->width = cur->width;
    out_info->height = cur->height;
    out_info->format = cur->format;
    out_info->snapshot_count = edit->count;
    out_info->current_id = edit->ids[edit->count - 1u];
    out_info->can_undo = edit->count > 1u ? 1 : 0;
    out_info->has_original = edit->original_png != NULL ? 1 : 0;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_edit_region(const QwImagePixels16Edit *edit,
                                     uint32_t x, uint32_t y, uint32_t width,
                                     uint32_t height,
                                     QwImagePixels16 *out_region)
{
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwimage_pixels16_region(&edit->states[edit->count - 1u], x, y,
                                   width, height, out_region);
}

QwStatus qwimage_pixels16_edit_current_copy(const QwImagePixels16Edit *edit,
                                            QwImagePixels16 *out_copy)
{
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwimage_pixels16_copy(&edit->states[edit->count - 1u], out_copy);
}

QwStatus qwimage_pixels16_edit_original_copy(const QwImagePixels16Edit *edit,
                                             QwImagePixels16 *out_copy)
{
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwimage_pixels16_copy(&edit->original, out_copy);
}

QwStatus qwimage_pixels16_edit_original_png_copy(const QwImagePixels16Edit *edit,
                                                 void **out_data,
                                                 size_t *out_size)
{
    uint8_t *copy;
    if (out_data == NULL || out_size == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (edit->original_png == NULL || edit->original_png_size == 0u)
        return QW_STATUS_ERR_UNSUPPORTED;
    copy = (uint8_t *)malloc(edit->original_png_size);
    if (copy == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    memcpy(copy, edit->original_png, edit->original_png_size);
    *out_data = copy;
    *out_size = edit->original_png_size;
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels16_edit_encode_png(const QwImagePixels16Edit *edit,
                                          uint8_t **out_data, size_t *out_size)
{
    if (out_data != NULL) *out_data = NULL;
    if (out_size != NULL) *out_size = 0u;
    if (edit == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return qwimage_pixels16_encode(&edit->states[edit->count - 1u], "png",
                                   out_data, out_size);
}

void qwimage_pixels16_edit_release(QwImagePixels16Edit *edit)
{
    uint32_t i;
    if (edit == NULL) return;
    for (i = 0u; i < edit->count; ++i) qwimage_pixels16_release(&edit->states[i]);
    for (i = edit->count; i < QW_PIXELS16_MAX_EDIT_STATES; ++i)
        qwimage_pixels16_release(&edit->states[i]);
    qwimage_pixels16_release(&edit->original);
    free(edit->original_png);
    free(edit->states);
    free(edit->ids);
    free(edit);
}

/* ---- explicit legacy down-conversion report ----------------------------- */

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

QwStatus qwimage_pixels_decode_loss(const void *data, size_t size,
                                    QwImagePixels *out_image,
                                    QwImagePixelsDecodeLoss *out_loss)
{
    const uint8_t *p = (const uint8_t *)data;
    QwStatus status;
    int is_png = 0;
    int has_meta = 0;
    uint8_t bit_depth = 0u;
    uint8_t color_type = 0u;
    if (out_loss == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out_loss->struct_size != 0u && out_loss->struct_size != sizeof(*out_loss))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_loss, 0, sizeof(*out_loss));
    out_loss->struct_size = sizeof(*out_loss);
    if (data != NULL && size >= 33u && p[0] == 137u && p[1] == 80u &&
        p[2] == 78u && p[3] == 71u && p[4] == 13u && p[5] == 10u &&
        p[6] == 26u && p[7] == 10u && memcmp(p + 12u, "IHDR", 4u) == 0) {
        is_png = 1;
        out_loss->source_width = be32(p + 16u);
        out_loss->source_height = be32(p + 20u);
        bit_depth = p[24];
        color_type = p[25];
        out_loss->source_bit_depth = bit_depth;
        out_loss->source_color_type = color_type;
        {
            QwPngMetadata *meta = NULL;
            if (qwpng_meta_open(p, size, &meta) == QW_STATUS_OK && meta != NULL) {
                size_t count = 0u;
                if (qwpng_meta_count(meta, &count) == QW_STATUS_OK && count > 0u)
                    has_meta = 1;
                qwpng_meta_close(meta);
            }
        }
    }
    status = qwimage_pixels_decode(data, size, out_image);
    if (status != QW_STATUS_OK) {
        out_loss->detail = "8-bit decode failed; no raster was produced";
        return status;
    }
    out_loss->downconverted_16_to_8 = (uint8_t)(is_png && bit_depth == 16u ? 1 : 0);
    out_loss->metadata_not_exposed = (uint8_t)(is_png && has_meta ? 1 : 0);
    if (out_loss->downconverted_16_to_8 && out_loss->metadata_not_exposed)
        out_loss->detail = "16-bit PNG samples were rounded to 8 bits and ancillary metadata was not exposed; use qwimage_pixels16_decode/encode and the metadata API to preserve them";
    else if (out_loss->downconverted_16_to_8)
        out_loss->detail = "16-bit PNG samples were rounded to 8 bits; use qwimage_pixels16_decode/encode to preserve original precision";
    else if (out_loss->metadata_not_exposed)
        out_loss->detail = "ancillary metadata was not exposed by the 8-bit pixel contract; use the metadata API";
    else
        out_loss->detail = "no rounding or metadata loss was observed for this input";
    return QW_STATUS_OK;
}
