/* Quirewise::Image APNG write scheduling: Image owns the animation request,
 * quirewise-png owns every APNG format rule and the actual encoding. */
#include "quirewise/image/apng_write.h"

#include "quirewise/png/png.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void qwimage_apng_options_init(QwImageApngOptions *options)
{
    if (options == NULL) return;
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

static int apng_options_ok(const QwImageApngOptions *o)
{
    if (o == NULL) return 0;
    if (o->struct_size != 0u && o->struct_size != sizeof(*o)) return 0;
    if (o->width == 0u || o->height == 0u) return 0;
    if (o->frames == NULL || o->frame_count == 0u) return 0;
    if (o->bit_depth != 8u && o->bit_depth != 16u) return 0;
    return 1;
}

static void map_frames8(const QwImageApngOptions *o, QwPngApngEncodeFrame *out)
{
    size_t i;
    for (i = 0; i < o->frame_count; ++i) {
        out[i].width = o->frames[i].width;
        out[i].height = o->frames[i].height;
        out[i].x_offset = o->frames[i].x_offset;
        out[i].y_offset = o->frames[i].y_offset;
        out[i].delay_num = o->frames[i].delay_num;
        out[i].delay_den = o->frames[i].delay_den;
        out[i].dispose_op = o->frames[i].dispose_op;
        out[i].blend_op = o->frames[i].blend_op;
        out[i].pixels = (const uint8_t *)o->frames[i].samples;
        out[i].pixels_size = o->frames[i].samples_size;
    }
}

static void map_frames16(const QwImageApngOptions *o,
                         QwPngApngEncode16Frame *out)
{
    size_t i;
    for (i = 0; i < o->frame_count; ++i) {
        out[i].width = o->frames[i].width;
        out[i].height = o->frames[i].height;
        out[i].x_offset = o->frames[i].x_offset;
        out[i].y_offset = o->frames[i].y_offset;
        out[i].delay_num = o->frames[i].delay_num;
        out[i].delay_den = o->frames[i].delay_den;
        out[i].dispose_op = o->frames[i].dispose_op;
        out[i].blend_op = o->frames[i].blend_op;
        out[i].samples = (const uint16_t *)o->frames[i].samples;
        out[i].samples_count = o->frames[i].samples_size / sizeof(uint16_t);
    }
}

static void map_opts8(const QwImageApngOptions *o, QwPngApngEncodeOptions *p,
                      QwPngApngEncodeFrame *frames)
{
    map_frames8(o, frames);
    memset(p, 0, sizeof(*p));
    p->struct_size = sizeof(*p);
    p->width = o->width;
    p->height = o->height;
    p->loop_count = o->loop_count;
    p->color_type = o->color_type;
    p->bit_depth = 8u;
    p->default_image_in_animation = o->default_image_in_animation;
    p->default_pixels = (const uint8_t *)o->default_samples;
    p->default_pixels_size = o->default_samples_size;
    p->frames = frames;
    p->frame_count = o->frame_count;
    p->max_fdat_payload = o->max_fdat_payload;
    p->has_transparency = o->has_transparency;
    p->transparent_gray = o->transparent_gray;
    p->transparent_rgb[0] = o->transparent_rgb[0];
    p->transparent_rgb[1] = o->transparent_rgb[1];
    p->transparent_rgb[2] = o->transparent_rgb[2];
}

static void map_opts16(const QwImageApngOptions *o,
                       QwPngApngEncode16Options *p,
                       QwPngApngEncode16Frame *frames)
{
    map_frames16(o, frames);
    memset(p, 0, sizeof(*p));
    p->struct_size = sizeof(*p);
    p->width = o->width;
    p->height = o->height;
    p->loop_count = o->loop_count;
    p->color_type = o->color_type;
    p->default_image_in_animation = o->default_image_in_animation;
    p->default_samples = (const uint16_t *)o->default_samples;
    p->default_samples_count = o->default_samples_size / sizeof(uint16_t);
    p->frames = frames;
    p->frame_count = o->frame_count;
    p->max_fdat_payload = o->max_fdat_payload;
    p->has_transparency = o->has_transparency;
    p->transparent_gray = o->transparent_gray;
    p->transparent_rgb[0] = o->transparent_rgb[0];
    p->transparent_rgb[1] = o->transparent_rgb[1];
    p->transparent_rgb[2] = o->transparent_rgb[2];
}

size_t qwimage_apng_bound(const QwImageApngOptions *options)
{
    size_t bound = 0u;
    if (!apng_options_ok(options)) return 0u;
    if (options->frame_count > QWIMAGE_APNG_MAX_FRAMES) return 0u;
    if (options->bit_depth == 8u) {
        QwPngApngEncodeOptions o;
        QwPngApngEncodeFrame *frames = (QwPngApngEncodeFrame *)calloc(
            options->frame_count, sizeof(*frames));
        if (frames == NULL) return 0u;
        map_opts8(options, &o, frames);
        bound = qwpng_apng_encode_bound(&o);
        free(frames);
        return bound;
    } else {
        QwPngApngEncode16Options o;
        QwPngApngEncode16Frame *frames = (QwPngApngEncode16Frame *)calloc(
            options->frame_count, sizeof(*frames));
        if (frames == NULL) return 0u;
        map_opts16(options, &o, frames);
        bound = qwpng_apng_encode16_bound(&o);
        free(frames);
        return bound;
    }
}

QwStatus qwimage_apng_encode(const QwImageApngOptions *options, uint8_t *out,
                             size_t out_capacity, size_t *out_size)
{
    QwStatus status;
    if (out_size == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_size = 0u;
    if (!apng_options_ok(options) || out == NULL || out_capacity == 0u)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (options->frame_count > QWIMAGE_APNG_MAX_FRAMES)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    if (options->bit_depth == 8u) {
        QwPngApngEncodeOptions o;
        QwPngApngEncodeFrame *frames = (QwPngApngEncodeFrame *)calloc(
            options->frame_count, sizeof(*frames));
        if (frames == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
        map_opts8(options, &o, frames);
        status = qwpng_apng_encode(&o, out, out_capacity, out_size);
        free(frames);
        return status;
    } else {
        QwPngApngEncode16Options o;
        QwPngApngEncode16Frame *frames = (QwPngApngEncode16Frame *)calloc(
            options->frame_count, sizeof(*frames));
        if (frames == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
        map_opts16(options, &o, frames);
        status = qwpng_apng_encode16(&o, out, out_capacity, out_size);
        free(frames);
        return status;
    }
}

QwStatus qwimage_apng_encode_alloc(const QwImageApngOptions *options,
                                   uint8_t **out_data, size_t *out_size)
{
    size_t bound;
    uint8_t *buffer;
    QwStatus status;
    size_t written = 0u;
    if (out_data == NULL || out_size == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    if (!apng_options_ok(options)) return QW_STATUS_ERR_INVALID_ARGUMENT;
    bound = qwimage_apng_bound(options);
    if (bound == 0u) return QW_STATUS_ERR_INVALID_ARGUMENT;
    buffer = (uint8_t *)malloc(bound);
    if (buffer == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    status = qwimage_apng_encode(options, buffer, bound, &written);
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
