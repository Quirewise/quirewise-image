/*
 * Animated-WebP sequence hooks over the standalone quirewise-webp package.
 *
 * The in-tree WebP animation implementation (container parsing, VP8/VP8L/
 * ALPH frame decoding, background/dispose handling and alpha blending) was
 * removed with the other duplicate WebP codec sources and now lives in the
 * standalone package. This translation unit is only a thin adapter over the
 * package's public animation API (qwwebp_animation_*):
 *
 *   - it maps package canvas snapshots onto Image's QwPageImage values;
 *   - it exposes per-frame metadata in plain C types so the sequence
 *     layer can wire WebP frame access into image_pages.c without
 *     including package headers or reimplementing frame composition.
 *
 * The legacy internal API names (qwimage_webp_animation_*) are kept; the
 * opaque handle type was renamed to QwImageWebpAnimation to avoid colliding
 * with the package's public QwWebPAnimation tag. read() keeps the legacy
 * RGB24-over-white output contract; read_rgba() returns straight RGBA32.
 *
 * Adds qwimage_webp_animation_frame_page(): one composited frame decoded
 * directly from encoded bytes, used by image_pages.c for the public indexed
 * frame API and by the provider's per-page PNG path. The still decode verb
 * still returns UNSUPPORTED for animated containers so no frame is silently
 * dropped.
 */

#include "image_sequence.h"

#include "image_internal.h"

#include "quirewise/webp/webp.h"

#include <stdlib.h>
#include <string.h>

struct QwImageWebpAnimation {
    QwWebPAnimation *native;
};

static int image_webp_status(QwWebPStatus status)
{
    switch (status) {
    case QW_WEBP_OK:
        return QW_STATUS_OK;
    case QW_WEBP_ERR_INVALID_ARGUMENT:
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    case QW_WEBP_ERR_OUT_OF_MEMORY:
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    case QW_WEBP_ERR_IO:
        return QW_STATUS_ERR_IO;
    case QW_WEBP_ERR_FORMAT:
        return QW_STATUS_ERR_FORMAT;
    case QW_WEBP_ERR_UNSUPPORTED:
        return QW_STATUS_ERR_UNSUPPORTED;
    case QW_WEBP_ERR_DECODE:
        return QW_STATUS_ERR_DECODE;
    case QW_WEBP_ERR_EMPTY:
        return QW_STATUS_ERR_FORMAT;
    case QW_WEBP_ERR_RESOURCE_LIMIT:
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    case QW_WEBP_ERR_CANCELLED:
        return QW_STATUS_ERR_CANCELLED;
    case QW_WEBP_ERR_INTERNAL:
    default:
        return QW_STATUS_ERR_INTERNAL;
    }
}

/* Bridge from the webp package's per-animation cancel hook to Image's
 * thread-local decode cancel (qwimage_decode_cancel_poll), so a jump to a far
 * frame can be interrupted between frames and inside long compositing loops. */
static int image_webp_cancel_bridge(void *user)
{
    (void)user;
    return qwimage_decode_cancel_poll();
}

static int webp_animation_open(const void *data, size_t size, int copy,
                               QwImageWebpAnimation **out_animation,
                               size_t *out_frame_count)
{
    QwWebPAnimation *native = NULL;
    QwImageWebpAnimation *animation;
    QwWebPStatus status;

    if (out_animation != NULL) {
        *out_animation = NULL;
    }
    if (out_frame_count != NULL) {
        *out_frame_count = 0u;
    }
    if (data == NULL || size == 0u || out_animation == NULL ||
        out_frame_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!qwwebp_probe(data, size)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (copy) {
        status = qwwebp_animation_create(data, size, &native);
    } else {
        status = qwwebp_animation_create_borrowed(data, size, &native);
    }
    if (status != QW_WEBP_OK || native == NULL) {
        qwwebp_animation_free(native);
        return image_webp_status(status);
    }
    animation = (QwImageWebpAnimation *)calloc(1u, sizeof(*animation));
    if (animation == NULL) {
        qwwebp_animation_free(native);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    animation->native = native;
    qwwebp_animation_set_cancel(native, image_webp_cancel_bridge, NULL);
    *out_frame_count = qwwebp_animation_frame_count(native);
    *out_animation = animation;
    return QW_STATUS_OK;
}

int qwimage_webp_animation_create(const void *data, size_t size,
                                  QwImageWebpAnimation **out_animation,
                                  size_t *out_frame_count)
{
    return webp_animation_open(data, size, 1, out_animation, out_frame_count);
}

int qwimage_webp_animation_create_borrowed(const void *data, size_t size,
                                           QwImageWebpAnimation **out_animation,
                                           size_t *out_frame_count)
{
    return webp_animation_open(data, size, 0, out_animation, out_frame_count);
}

void qwimage_webp_animation_free(QwImageWebpAnimation *animation)
{
    if (animation == NULL) {
        return;
    }
    qwwebp_animation_free(animation->native);
    free(animation);
}

int qwimage_webp_animation_canvas(const QwImageWebpAnimation *animation,
                                  uint32_t *out_width, uint32_t *out_height)
{
    QwWebPStatus status;

    if (animation == NULL || animation->native == NULL ||
        out_width == NULL || out_height == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_width = 0u;
    *out_height = 0u;
    status = qwwebp_animation_canvas(animation->native, out_width,
                                     out_height);
    return image_webp_status(status);
}

int qwimage_webp_animation_loop_count(const QwImageWebpAnimation *animation,
                                      uint16_t *out_loop_count)
{
    if (animation == NULL || animation->native == NULL ||
        out_loop_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_loop_count = qwwebp_animation_loop_count(animation->native);
    return QW_STATUS_OK;
}

int qwimage_webp_animation_background(const QwImageWebpAnimation *animation,
                                      uint32_t *out_argb)
{
    if (animation == NULL || animation->native == NULL || out_argb == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_argb = qwwebp_animation_background(animation->native);
    return QW_STATUS_OK;
}

int qwimage_webp_animation_frame_count(const QwImageWebpAnimation *animation,
                                       size_t *out_count)
{
    if (animation == NULL || animation->native == NULL || out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_count = qwwebp_animation_frame_count(animation->native);
    return QW_STATUS_OK;
}

int qwimage_webp_animation_frame_info(const QwImageWebpAnimation *animation,
                                      size_t index,
                                      QwImageWebpFrameInfo *out_info)
{
    QwWebPFrameInfo info;
    QwWebPStatus status;

    if (animation == NULL || animation->native == NULL ||
        out_info == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_info, 0, sizeof(*out_info));
    memset(&info, 0, sizeof(info));
    status = qwwebp_animation_frame_info(animation->native, index, &info);
    if (status != QW_WEBP_OK) {
        return image_webp_status(status);
    }
    out_info->x = info.x;
    out_info->y = info.y;
    out_info->width = info.width;
    out_info->height = info.height;
    out_info->duration_ms = info.duration_ms;
    out_info->codec = (int)info.codec;
    out_info->blend = (int)info.blend;
    out_info->dispose = (int)info.dispose;
    out_info->flags = info.flags;
    out_info->has_alpha = (int)info.has_alpha;
    return QW_STATUS_OK;
}

int qwimage_webp_animation_frame_duration(const QwImageWebpAnimation *animation,
                                          size_t index,
                                          uint32_t *out_duration_ms)
{
    QwWebPStatus status;

    if (animation == NULL || animation->native == NULL ||
        out_duration_ms == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_duration_ms = 0u;
    status = qwwebp_animation_frame_duration(animation->native, index,
                                             out_duration_ms);
    return image_webp_status(status);
}

static int webp_animation_snapshot(QwImageWebpAnimation *animation,
                                   size_t index, int with_alpha,
                                   QwPageImage *out_page)
{
    uint8_t *pixels = NULL;
    uint32_t width = 0u;
    uint32_t height = 0u;
    size_t channels = with_alpha ? 4u : 3u;
    size_t expected_size;
    QwWebPStatus status;

    if (out_page != NULL) {
        memset(out_page, 0, sizeof(*out_page));
    }
    if (animation == NULL || animation->native == NULL || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (with_alpha) {
        status = qwwebp_animation_render_rgba(animation->native, index,
                                              &pixels, &width, &height);
    } else {
        status = qwwebp_animation_render_rgb24(animation->native, index,
                                               &pixels, &width, &height);
    }
    if (status != QW_WEBP_OK) {
        qwwebp_free(pixels);
        return image_webp_status(status);
    }
    if (qwimage_decode_cancel_poll()) {
        qwwebp_free(pixels);
        return QW_STATUS_ERR_CANCELLED;
    }
    if (pixels == NULL || width == 0u || height == 0u ||
        (size_t)width > SIZE_MAX / channels ||
        (size_t)height > (SIZE_MAX / channels) / (size_t)width) {
        qwwebp_free(pixels);
        return QW_STATUS_ERR_FORMAT;
    }
    expected_size = (size_t)width * (size_t)height * channels;
    out_page->data = pixels;
    out_page->size = expected_size;
    out_page->kind = with_alpha ? QW_PAGE_IMAGE_RGBA32 : QW_PAGE_IMAGE_RGB24;
    out_page->width = width;
    out_page->height = height;
    return QW_STATUS_OK;
}

int qwimage_webp_animation_read(QwImageWebpAnimation *animation, size_t index,
                                QwPageImage *out_page)
{
    return webp_animation_snapshot(animation, index, 0, out_page);
}

int qwimage_webp_animation_read_rgba(QwImageWebpAnimation *animation,
                                     size_t index, QwPageImage *out_page)
{
    return webp_animation_snapshot(animation, index, 1, out_page);
}

int qwimage_webp_animation_frame_page(const void *data, size_t size,
                                      size_t index, QwPageImage *out_page)
{
    QwImageWebpAnimation *animation = NULL;
    QwPageImage rgba;
    size_t frame_count = 0u;
    size_t pixel_count;
    size_t position;
    int opaque = 1;
    int rc;

    if (out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (data == NULL || size == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    rc = qwimage_webp_animation_create_borrowed(data, size, &animation,
                                                &frame_count);
    if (rc != QW_STATUS_OK) {
        return rc;
    }
    if (frame_count == 0u || index >= frame_count) {
        qwimage_webp_animation_free(animation);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (qwimage_decode_cancel_poll()) {
        qwimage_webp_animation_free(animation);
        return QW_STATUS_ERR_CANCELLED;
    }
    memset(&rgba, 0, sizeof(rgba));
    rc = qwimage_webp_animation_read_rgba(animation, index, &rgba);
    qwimage_webp_animation_free(animation);
    if (rc != QW_STATUS_OK) {
        return rc;
    }
    if (qwimage_decode_cancel_poll()) {
        qwimage_release_page(&rgba);
        return QW_STATUS_ERR_CANCELLED;
    }
    {
        size_t composed_index;
        for (composed_index = 0u; composed_index <= index; ++composed_index)
            qwimage_decode_accounting_composed();
    }
    if (rgba.kind != QW_PAGE_IMAGE_RGBA32 || rgba.data == NULL ||
        rgba.width == 0u || rgba.height == 0u ||
        (size_t)rgba.height > SIZE_MAX / (size_t)rgba.width) {
        qwimage_release_page(&rgba);
        return QW_STATUS_ERR_FORMAT;
    }
    pixel_count = (size_t)rgba.width * (size_t)rgba.height;
    for (position = 0u; position < pixel_count; ++position) {
        if ((position & 0xffffu) == 0u && position != 0u &&
            qwimage_decode_cancel_poll()) {
            qwimage_release_page(&rgba);
            return QW_STATUS_ERR_CANCELLED;
        }
        if (rgba.data[position * 4u + 3u] != 255u) {
            opaque = 0;
            break;
        }
    }
    if (opaque) {
        uint8_t *rgb = (uint8_t *)malloc(pixel_count * 3u);
        if (rgb == NULL) {
            qwimage_release_page(&rgba);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (position = 0u; position < pixel_count; ++position) {
            if ((position & 0xffffu) == 0u && position != 0u &&
                qwimage_decode_cancel_poll()) {
                free(rgb);
                qwimage_release_page(&rgba);
                return QW_STATUS_ERR_CANCELLED;
            }
            rgb[position * 3u] = rgba.data[position * 4u];
            rgb[position * 3u + 1u] = rgba.data[position * 4u + 1u];
            rgb[position * 3u + 2u] = rgba.data[position * 4u + 2u];
        }
        out_page->data = rgb;
        out_page->size = pixel_count * 3u;
        out_page->kind = QW_PAGE_IMAGE_RGB24;
        out_page->width = rgba.width;
        out_page->height = rgba.height;
        qwimage_release_page(&rgba);
        return QW_STATUS_OK;
    }
    out_page->data = rgba.data;
    out_page->size = rgba.size;
    out_page->kind = QW_PAGE_IMAGE_RGBA32;
    out_page->width = rgba.width;
    out_page->height = rgba.height;
    rgba.data = NULL;
    qwimage_release_page(&rgba);
    return QW_STATUS_OK;
}
