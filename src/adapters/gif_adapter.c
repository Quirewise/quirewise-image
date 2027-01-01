/*
 * GIF adapter for the standalone quirewise-gif package.
 *
 * GIF palette/LZW/interlace/frame/disposal/timing/encoding rules live in
 * quirewise-gif. Image keeps its public timeline/scheduling and passes its
 * thread-local cancellation and composition-accounting hooks through the
 * package callbacks. The public qwimage_pixels_encode_gif_animation() wrapper
 * remains in Image and maps QwImagePixels frame pointers to QwGifImage.
 */

#include "adapters.h"
#include "image_internal.h"

#include "quirewise/gif/gif.h"
#include "quirewise/gif/gif_meta.h"

#include <stdlib.h>
#include <string.h>

static int gif_cancel_cb(void *user)
{
    (void)user;
    return qwimage_decode_cancel_poll();
}

static void gif_composed_cb(void *user)
{
    (void)user;
    qwimage_decode_accounting_composed();
}

static void gif_options(QwGifDecodeOptions *options)
{
    qwgif_decode_options_init(options);
    options->cancel = gif_cancel_cb;
    options->on_composed = gif_composed_cb;
}

static int gif_page_from_library(QwGifImage *decoded, QwPageImage *out_page)
{
    QwStatus status;

    if (out_page == NULL) {
        qwgif_image_release(decoded);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (decoded->format == QW_GIF_PIXEL_RGB24) {
        out_page->kind = QW_PAGE_IMAGE_RGB24;
    } else if (decoded->format == QW_GIF_PIXEL_RGBA32) {
        out_page->kind = QW_PAGE_IMAGE_RGBA32;
    } else {
        qwgif_image_release(decoded);
        return QW_STATUS_ERR_FORMAT;
    }
    out_page->data = decoded->pixels;
    out_page->size = decoded->size;
    out_page->width = decoded->width;
    out_page->height = decoded->height;
    status = QW_STATUS_OK;
    decoded->pixels = NULL;
    qwgif_image_release(decoded);
    return (int)status;
}

int qwimage_gif_probe(const void *data, size_t size)
{
    return qwgif_probe(data, size);
}

int qwimage_gif_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    QwGifDecodeOptions options;
    QwGifImage decoded;
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    gif_options(&options);
    memset(&decoded, 0, sizeof(decoded));
    status = qwgif_decode_ex((const uint8_t *)data, size, &decoded, &options);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    return gif_page_from_library(&decoded, out_page);
}

int qwimage_gif_decode_frame(const void *data, size_t size,
                             size_t frame_index, QwPageImage *out_page)
{
    QwGifDecodeOptions options;
    QwGifImage decoded;
    QwStatus status;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    gif_options(&options);
    memset(&decoded, 0, sizeof(decoded));
    status = qwgif_decode_frame_ex((const uint8_t *)data, size, frame_index,
                                   &decoded, &options);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    return gif_page_from_library(&decoded, out_page);
}

int qwimage_gif_frame_count(const uint8_t *data, size_t size,
                            size_t *out_count)
{
    return (int)qwgif_frame_count(data, size, out_count);
}

int qwimage_gif_timing(const uint8_t *data, size_t size, size_t frame_index,
                       uint32_t *out_delay_ms, uint32_t *out_loop_count,
                       int *out_has_loop)
{
    return (int)qwgif_timing(data, size, frame_index, out_delay_ms,
                             out_loop_count, out_has_loop);
}

int qwimage_gif_info(const uint8_t *data, size_t size,
                     size_t *out_frame_count, uint32_t *out_loop_count,
                     int *out_has_loop, int *out_has_transparency)
{
    return (int)qwgif_info(data, size, out_frame_count, out_loop_count,
                           out_has_loop, out_has_transparency);
}

int qwimage_gif_frame_rect(const uint8_t *data, size_t size,
                           size_t frame_index, uint32_t *out_left,
                           uint32_t *out_top, uint32_t *out_width,
                           uint32_t *out_height)
{
    return (int)qwgif_frame_rect(data, size, frame_index, out_left, out_top,
                                 out_width, out_height);
}

int qwimage_gif_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size)
{
    QwGifImage source;

    if (image == NULL || out_data == NULL || out_size == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&source, 0, sizeof(source));
    if (image->format == QWIMAGE_PIXEL_GRAY8) {
        source.format = QW_GIF_PIXEL_GRAY8;
    } else if (image->format == QWIMAGE_PIXEL_RGB24) {
        source.format = QW_GIF_PIXEL_RGB24;
    } else {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    source.pixels = image->pixels;
    source.size = image->size;
    source.stride = image->stride;
    source.width = image->width;
    source.height = image->height;
    return (int)qwgif_encode(&source, out_data, out_size);
}

QwStatus qwimage_pixels_encode_gif_animation(
    const QwImagePixels *const *frames, const uint32_t *delay_ms,
    size_t frame_count, uint32_t loop_count, uint8_t **out_data,
    size_t *out_size)
{
    QwGifImage *images = NULL;
    const QwGifImage **pointers = NULL;
    size_t i;
    QwStatus status;

    if (out_data == NULL || out_size == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_data = NULL;
    *out_size = 0u;
    if (frames == NULL || delay_ms == NULL || frame_count == 0u ||
        frame_count > 65535u || loop_count > 65535u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    images = (QwGifImage *)calloc(frame_count, sizeof(*images));
    pointers = (const QwGifImage **)calloc(frame_count, sizeof(*pointers));
    if (images == NULL || pointers == NULL) {
        free(images);
        free(pointers);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (i = 0u; i < frame_count; ++i) {
        const QwImagePixels *frame = frames[i];
        if (frame == NULL) {
            pointers[i] = NULL;
            continue;
        }
        if (frame->format == QWIMAGE_PIXEL_GRAY8) {
            images[i].format = QW_GIF_PIXEL_GRAY8;
        } else if (frame->format == QWIMAGE_PIXEL_RGB24) {
            images[i].format = QW_GIF_PIXEL_RGB24;
        } else {
            free(images);
            free(pointers);
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        images[i].pixels = frame->pixels;
        images[i].size = frame->size;
        images[i].stride = frame->stride;
        images[i].width = frame->width;
        images[i].height = frame->height;
        pointers[i] = &images[i];
    }
    status = qwgif_encode_animation(pointers, delay_ms, frame_count,
                                    loop_count, out_data, out_size);
    free(images);
    free(pointers);
    return status;
}
