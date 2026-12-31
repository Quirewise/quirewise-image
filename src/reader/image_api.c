/*
 * Public pixel API: probe, decode, indexed frame decode, release, ABI version.
 *
 * The decoded sample storage is QwImagePixels (quirewise/image/pixels.h).  It
 * is intentionally distinct from Core's document resource QwImage
 * (quirewise/core/ir.h).  This translation unit is the only place where the
 * public pixel status/ownership contract meets the reader/sequence boundary;
 * format recognition is driven by the registry read-codec table and frame
 * dispatch by the sequence module.
 */

#include "quirewise/image/pixels.h"

#include "image_internal.h"
#include "image_registry.h"
#include "image_sequence.h"
#include "image_format_stubs.h"

#include <stdlib.h>
#include <string.h>

typedef struct QwImagePixelsDecodeBudget {
    uint32_t max_width;
    uint32_t max_height;
    size_t max_pixels;
    size_t max_decoded_bytes;
} QwImagePixelsDecodeBudget;

uint32_t qwimage_pixels_abi_version(void)
{
    return QWIMAGE_PIXELS_ABI_VERSION;
}

int qwimage_pixels_probe(const void *data, size_t size)
{
    const QwImageReadCodec *codecs;
    size_t codec_count;
    size_t index;

    if (!data || size == 0u) {
        return 0;
    }
    codecs = qwimage_read_codecs(&codec_count);
    for (index = 0u; index < codec_count; ++index) {
        if ((codecs[index].flags & QWIMAGE_CODEC_REGISTERED) != 0u &&
            codecs[index].probe != NULL && codecs[index].probe(data, size)) {
            return 1;
        }
    }
    return 0;
}

void qwimage_pixels_decode_options_init(QwImagePixelsDecodeOptions *options)
{
    if (!options) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

static int decode_options_valid(const QwImagePixelsDecodeOptions *options)
{
    return options == NULL || options->struct_size == 0u ||
           options->struct_size == sizeof(*options);
}

static void resolve_decode_budget(const QwImagePixelsDecodeOptions *options,
                                  QwImagePixelsDecodeBudget *budget)
{
    size_t max_pixels;
    size_t max_bytes;

    max_pixels = (options != NULL && options->max_pixels != 0u)
                     ? options->max_pixels
                     : QWIMAGE_PIXELS_MAX_DECODED_PIXELS;
    if (options != NULL && options->max_decoded_bytes != 0u) {
        max_bytes = options->max_decoded_bytes;
    } else if (max_pixels <= SIZE_MAX / 4u) {
        max_bytes = max_pixels * 4u;
    } else {
        max_bytes = SIZE_MAX;
    }
    budget->max_width = (options != NULL && options->max_width != 0u)
                            ? options->max_width
                            : QWIMAGE_PIXELS_MAX_DIMENSION;
    budget->max_height = (options != NULL && options->max_height != 0u)
                             ? options->max_height
                             : QWIMAGE_PIXELS_MAX_DIMENSION;
    budget->max_pixels = max_pixels;
    budget->max_decoded_bytes = max_bytes;
}

static int decode_cancelled(const QwImagePixelsDecodeOptions *options)
{
    return options != NULL && options->cancel != NULL &&
           options->cancel(options->cancel_context) != 0;
}

/* M6-3 enabler: the cancel hook and composition counter of the current
 * public decode call.  Thread-local; installed only around the codec call so
 * codec/compose loops can poll without public signature changes. */
static _Thread_local QwImagePixelsCancelFn decode_cancel_fn;
static _Thread_local void *decode_cancel_context;
static _Thread_local uint64_t decode_composed_frames;
static _Thread_local int decode_budget_active;
static _Thread_local size_t decode_budget_width;
static _Thread_local size_t decode_budget_height;
static _Thread_local size_t decode_budget_pixels;
static _Thread_local size_t decode_budget_bytes;

int qwimage_decode_cancel_poll(void)
{
    QwImagePixelsCancelFn fn = decode_cancel_fn;
    if (fn == NULL) {
        return 0;
    }
    return fn(decode_cancel_context) != 0;
}

int qwimage_decode_budget_get(size_t *max_width, size_t *max_height,
                              size_t *max_pixels, size_t *max_decoded_bytes)
{
    if (!decode_budget_active) {
        return 0;
    }
    if (max_width != NULL) *max_width = decode_budget_width;
    if (max_height != NULL) *max_height = decode_budget_height;
    if (max_pixels != NULL) *max_pixels = decode_budget_pixels;
    if (max_decoded_bytes != NULL) *max_decoded_bytes = decode_budget_bytes;
    return 1;
}

typedef struct DecodeBudgetSaved {
    int active;
    size_t width, height, pixels, bytes;
} DecodeBudgetSaved;

static void decode_budget_push(const QwImagePixelsDecodeBudget *budget,
                               DecodeBudgetSaved *saved)
{
    saved->active = decode_budget_active;
    saved->width = decode_budget_width;
    saved->height = decode_budget_height;
    saved->pixels = decode_budget_pixels;
    saved->bytes = decode_budget_bytes;
    decode_budget_active = 1;
    decode_budget_width = budget->max_width;
    decode_budget_height = budget->max_height;
    decode_budget_pixels = budget->max_pixels;
    decode_budget_bytes = budget->max_decoded_bytes;
}

static void decode_budget_pop(const DecodeBudgetSaved *saved)
{
    decode_budget_active = saved->active;
    decode_budget_width = saved->width;
    decode_budget_height = saved->height;
    decode_budget_pixels = saved->pixels;
    decode_budget_bytes = saved->bytes;
}

void qwimage_decode_accounting_reset(void)
{
    decode_composed_frames = 0u;
}

void qwimage_decode_accounting_composed(void)
{
    ++decode_composed_frames;
}

uint64_t qwimage_decode_accounting_composed_count(void)
{
    return decode_composed_frames;
}

/* Validates a decoded page against the pixel contract and moves its pixel
 * buffer into out_image.  On success page->data is set to NULL; on failure
 * the caller still owns and releases the page. */
static QwStatus pixels_take_page(QwPageImage *page, QwImagePixels *out_image,
                                 const QwImagePixelsDecodeBudget *budget)
{
    size_t channels;
    size_t stride;
    size_t expected_size;
    size_t pixel_count;
    QwImagePixelFormat format;

    if (!page->data || !page->size || !page->width || !page->height) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (page->kind == QW_PAGE_IMAGE_GRAY8) {
        channels = 1u;
        format = QWIMAGE_PIXEL_GRAY8;
    } else if (page->kind == QW_PAGE_IMAGE_RGB24) {
        channels = 3u;
        format = QWIMAGE_PIXEL_RGB24;
    } else if (page->kind == QW_PAGE_IMAGE_RGBA32) {
        channels = 4u;
        format = QWIMAGE_PIXEL_RGBA32;
    } else {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (page->width > budget->max_width || page->height > budget->max_height) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if ((size_t)page->width > SIZE_MAX / channels) {
        return QW_STATUS_ERR_FORMAT;
    }
    stride = (size_t)page->width * channels;
    if ((size_t)page->height > SIZE_MAX / stride) {
        return QW_STATUS_ERR_FORMAT;
    }
    expected_size = stride * (size_t)page->height;
    if (page->size != expected_size) {
        return QW_STATUS_ERR_FORMAT;
    }
    pixel_count = (size_t)page->width * (size_t)page->height;
    if (pixel_count > budget->max_pixels ||
        expected_size > budget->max_decoded_bytes) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }

    out_image->pixels = (uint8_t *)page->data;
    out_image->size = page->size;
    out_image->stride = stride;
    out_image->width = page->width;
    out_image->height = page->height;
    out_image->format = format;
    page->data = NULL;
    return QW_STATUS_OK;
}

static QwStatus pixels_decode_impl(const void *data, size_t size,
                                   QwImagePixels *out_image,
                                   const QwImagePixelsDecodeOptions *options)
{
    QwImagePixelsDecodeBudget budget;
    QwPageImage page = {0};
    QwStatus status;

    if (!out_image) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_image, 0, sizeof(*out_image));
    if (!decode_options_valid(options)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!data || size == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resolve_decode_budget(options, &budget);
    if (decode_cancelled(options)) {
        return QW_STATUS_ERR_CANCELLED;
    }
    qwimage_decode_accounting_reset();
    {
        QwImagePixelsCancelFn previous_fn = decode_cancel_fn;
        void *previous_context = decode_cancel_context;
        DecodeBudgetSaved saved_budget;
        decode_cancel_fn = options != NULL ? options->cancel : NULL;
        decode_cancel_context = options != NULL ? options->cancel_context : NULL;
        decode_budget_push(&budget, &saved_budget);
        status = (QwStatus)qwimage_decode_page(data, size, &page);
        decode_budget_pop(&saved_budget);
        decode_cancel_fn = previous_fn;
        decode_cancel_context = previous_context;
    }
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = pixels_take_page(&page, out_image, &budget);
    if (status == QW_STATUS_OK && decode_cancelled(options)) {
        qwimage_pixels_release(out_image);
        status = QW_STATUS_ERR_CANCELLED;
    }
    qwimage_release_page(&page);
    return status;
}

QwStatus qwimage_pixels_decode(const void *data, size_t size,
                               QwImagePixels *out_image)
{
    return pixels_decode_impl(data, size, out_image, NULL);
}

QwStatus qwimage_pixels_decode_ex(const void *data, size_t size,
                                  QwImagePixels *out_image,
                                  const QwImagePixelsDecodeOptions *options)
{
    return pixels_decode_impl(data, size, out_image, options);
}

QwStatus qwimage_pixels_frame_count(const void *data, size_t size,
                                    size_t *out_count)
{
    if (!out_count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (!data || size == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qwimage_sequence_page_count(data, size, out_count);
}

QwStatus qwimage_pixels_animation_timing(
    const void *data, size_t size, size_t frame_index, uint32_t *out_delay_ms,
    uint32_t *out_loop_count, int *out_has_loop)
{
    size_t count = 0u;
    int rc;
    if (out_delay_ms) *out_delay_ms = 0u;
    if (out_loop_count) *out_loop_count = 0u;
    if (out_has_loop) *out_has_loop = 0;
    if (!data || size == 0u || !out_delay_ms || !out_loop_count ||
        !out_has_loop) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (qwimage_gif_probe(data, size)) {
        rc = qwimage_gif_frame_count((const uint8_t *)data, size, &count);
        if (rc != QW_STATUS_OK) return (QwStatus)rc;
        if (frame_index >= count) return QW_STATUS_ERR_INVALID_ARGUMENT;
        return (QwStatus)qwimage_gif_timing((const uint8_t *)data, size,
                                            frame_index, out_delay_ms,
                                            out_loop_count, out_has_loop);
    }
    if (qwimage_apng_probe(data, size)) {
        rc = qwimage_apng_frame_count((const uint8_t *)data, size, &count);
        if (rc != QW_STATUS_OK) return (QwStatus)rc;
        if (frame_index >= count) return QW_STATUS_ERR_INVALID_ARGUMENT;
        return (QwStatus)qwimage_apng_timing((const uint8_t *)data, size,
                                             frame_index, out_delay_ms,
                                             out_loop_count, out_has_loop);
    }
    {
        QwImageWebpAnimation *animation = NULL;
        uint16_t loop_count = 0u;
        uint32_t duration = 0u;
        rc = qwimage_webp_animation_create_borrowed(data, size, &animation,
                                                    &count);
        if (rc != QW_STATUS_OK) return (QwStatus)rc;
        if (frame_index >= count) {
            qwimage_webp_animation_free(animation);
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        rc = qwimage_webp_animation_frame_duration(animation, frame_index,
                                                   &duration);
        if (rc == QW_STATUS_OK) {
            rc = qwimage_webp_animation_loop_count(animation, &loop_count);
        }
        qwimage_webp_animation_free(animation);
        if (rc != QW_STATUS_OK) return (QwStatus)rc;
        *out_delay_ms = duration;
        *out_loop_count = (uint32_t)loop_count;
        *out_has_loop = 1;
        return QW_STATUS_OK;
    }
}

static QwStatus pixels_decode_frame_impl(
    const void *data, size_t size, size_t frame_index,
    QwImagePixels *out_image, const QwImagePixelsDecodeOptions *options)
{
    QwImagePixelsDecodeBudget budget;
    QwPageImage page = {0};
    QwStatus status;
    size_t frame_count = 0u;

    if (!out_image) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_image, 0, sizeof(*out_image));
    if (!decode_options_valid(options)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!data || size == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resolve_decode_budget(options, &budget);
    if (decode_cancelled(options)) {
        return QW_STATUS_ERR_CANCELLED;
    }
    status = qwimage_sequence_page_count(data, size, &frame_count);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (frame_count == 0u) {
        frame_count = 1u;
    }
    if (frame_index >= frame_count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    /* Index 0 is the default image for every format except APNG and animated
     * WebP, whose frame 0 is a composed animation frame produced by the
     * sequence module. For APNG whose first fcTL follows IDAT, the static
     * default image stays reachable through qwimage_pixels_decode() and
     * decode_frame(0) is the first animation frame. */
    if (frame_index == 0u &&
        !qwimage_sequence_frame_zero_is_animated(data, size)) {
        return pixels_decode_impl(data, size, out_image, options);
    }
    if (decode_cancelled(options)) {
        return QW_STATUS_ERR_CANCELLED;
    }
    qwimage_decode_accounting_reset();
    {
        QwImagePixelsCancelFn previous_fn = decode_cancel_fn;
        void *previous_context = decode_cancel_context;
        DecodeBudgetSaved saved_budget;
        decode_cancel_fn = options != NULL ? options->cancel : NULL;
        decode_cancel_context = options != NULL ? options->cancel_context : NULL;
        decode_budget_push(&budget, &saved_budget);
        status = qwimage_sequence_decode_frame(data, size, frame_index, &page);
        decode_budget_pop(&saved_budget);
        decode_cancel_fn = previous_fn;
        decode_cancel_context = previous_context;
    }
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = pixels_take_page(&page, out_image, &budget);
    if (status == QW_STATUS_OK && decode_cancelled(options)) {
        qwimage_pixels_release(out_image);
        status = QW_STATUS_ERR_CANCELLED;
    }
    qwimage_release_page(&page);
    return status;
}

QwStatus qwimage_pixels_decode_frame(const void *data, size_t size,
                                     size_t frame_index,
                                     QwImagePixels *out_image)
{
    return pixels_decode_frame_impl(data, size, frame_index, out_image, NULL);
}

QwStatus qwimage_pixels_decode_frame_ex(
    const void *data, size_t size, size_t frame_index,
    QwImagePixels *out_image, const QwImagePixelsDecodeOptions *options)
{
    return pixels_decode_frame_impl(data, size, frame_index, out_image,
                                    options);
}

void qwimage_pixels_release(QwImagePixels *image)
{
    if (!image) {
        return;
    }
    free(image->pixels);
    memset(image, 0, sizeof(*image));
}

void qwimage_pixels_buffer_release(void *buffer)
{
    free(buffer);
}
