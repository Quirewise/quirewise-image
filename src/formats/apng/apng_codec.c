/*
 * APNG frame composition.
 *
 * The APNG-specific chunk rules (acTL/fcTL/fdAT sequence numbers, frame
 * counts, geometry, timing, blend/dispose and default-image participation)
 * and each frame's standalone PNG assembly are owned by the standalone
 * quirewise-png package (`qwpng_apng_*`); Image keeps only its sequence
 * scheduling, pixel-format conversion and RGBA composition:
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
 * docs/format-families.md) are unchanged:
 *   - frame_count = acTL num_frames and must equal the number of fcTL chunks;
 *   - when the first fcTL precedes IDAT, the default image is animation
 *     frame 0 and index 0 returns it composed onto the canvas;
 *   - when the first fcTL follows IDAT, the default image is only reachable
 *     through the static PNG/Pixels default decode and index 0 is the first
 *     animation frame;
 *   - index >= frame_count returns INVALID_ARGUMENT.
 *
 * The PNG package owns the APNG resource ceilings (frames, canvas size,
 * total frame pixels); Image still applies its decode cancellation and
 * accounting hooks around each frame decode.
 */

#include "quirewise/image/pixels.h"

#include "adapters.h"
#include "image_internal.h"
#include "internal/image_pixel_adapter.h"
#include "quirewise/png/png.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static QwImagePixelFormat apng_output_format(const QwPngApngInfo *info)
{
    int has_alpha =
        info->color_type == 4u || info->color_type == 6u ||
        (info->has_transparency &&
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
                           const QwPngApngFrameInfo *frame, size_t row,
                           uint8_t *out_row)
{
    size_t offset =
        ((size_t)frame->y_offset + row) * canvas_width + (size_t)frame->x_offset;
    memcpy(out_row, canvas + offset * 4u, (size_t)frame->width * 4u);
}

static void apng_store_rows(uint8_t *canvas, size_t canvas_width,
                            const QwPngApngFrameInfo *frame, size_t row,
                            const uint8_t *in_row)
{
    size_t offset =
        ((size_t)frame->y_offset + row) * canvas_width + (size_t)frame->x_offset;
    memcpy(canvas + offset * 4u, in_row, (size_t)frame->width * 4u);
}

/* Composes frames 0..target on a transparent RGBA canvas. Returns the canvas
 * buffer on success (caller frees). */
static QwStatus apng_compose(const QwPngApng *apng,
                             const QwPngApngInfo *info, size_t target,
                             uint8_t **out_canvas)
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
        QwPngApngFrameInfo frame;
        size_t frame_w;
        size_t frame_h;
        size_t region_bytes;
        uint8_t *saved = NULL;
        uint8_t *png = NULL;
        size_t png_size = 0u;
        QwPageImage frame_page;
        QwImagePixels source_view;
        QwImagePixels overlay;
        QwStatus status;
        QwImagePixelFormat page_format;
        size_t row;

        memset(&frame, 0, sizeof(frame));
        frame.struct_size = sizeof(frame);
        frame_w = 0u;
        frame_h = 0u;
        region_bytes = 0u;
        memset(&frame_page, 0, sizeof(frame_page));
        memset(&source_view, 0, sizeof(source_view));
        memset(&overlay, 0, sizeof(overlay));

        status = qwpng_apng_frame_info(apng, frame_index, &frame);
        if (status != QW_STATUS_OK) {
            free(canvas);
            return status;
        }
        frame_w = frame.width;
        frame_h = frame.height;

        if (qwimage_decode_cancel_poll()) {
            free(canvas);
            return QW_STATUS_ERR_CANCELLED;
        }
        if (frame_index < target &&
            frame.dispose_op == QW_PNG_APNG_DISPOSE_PREVIOUS) {
            region_bytes = frame_w * frame_h * 4u;
            saved = (uint8_t *)malloc(region_bytes);
            if (saved == NULL) {
                free(canvas);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            for (row = 0u; row < frame_h; ++row) {
                apng_rect_rows(canvas, width, &frame, row,
                               saved + row * frame_w * 4u);
            }
        }

        status = qwpng_apng_frame_png(apng, frame_index, &png, &png_size);
        if (status != QW_STATUS_OK) {
            free(saved);
            free(canvas);
            return status;
        }
        if (qwimage_decode_cancel_poll()) {
            qwpng_free(png);
            free(saved);
            free(canvas);
            return QW_STATUS_ERR_CANCELLED;
        }
        status = (QwStatus)qwimage_png_decode_page(png, png_size, &frame_page);
        qwpng_free(png);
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
        if (frame_page.width != frame_w || frame_page.height != frame_h ||
            page_format == 0) {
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
        source_view.width = frame.width;
        source_view.height = frame.height;
        source_view.format = page_format;
        status = qwimage_pixel_adapter_convert(&source_view,
                                               QWIMAGE_PIXEL_RGBA32, &overlay);
        qwimage_release_page(&frame_page);
        if (status != QW_STATUS_OK) {
            free(saved);
            free(canvas);
            return status;
        }
        if (frame.blend_op == QW_PNG_APNG_BLEND_SOURCE) {
            for (row = 0u; row < frame_h; ++row) {
                apng_store_rows(canvas, width, &frame, row,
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
                &canvas_view, &overlay, (int32_t)frame.x_offset,
                (int32_t)frame.y_offset, NULL);
            qwimage_pixels_release(&overlay);
            if (status != QW_STATUS_OK) {
                free(saved);
                free(canvas);
                return status;
            }
        }
        if (frame_index < target) {
            if (frame.dispose_op == QW_PNG_APNG_DISPOSE_BACKGROUND) {
                for (row = 0u; row < frame_h; ++row) {
                    size_t offset = ((size_t)frame.y_offset + row) * width +
                                    (size_t)frame.x_offset;
                    memset(canvas + offset * 4u, 0, frame_w * 4u);
                }
            } else if (frame.dispose_op == QW_PNG_APNG_DISPOSE_PREVIOUS) {
                for (row = 0u; row < frame_h; ++row) {
                    apng_store_rows(canvas, width, &frame, row,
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

int qwimage_apng_probe(const void *data, size_t size)
{
    return qwpng_apng_probe(data, size);
}

int qwimage_apng_frame_count(const uint8_t *data, size_t size,
                             size_t *out_count)
{
    QwPngApng *apng = NULL;
    QwPngApngInfo info;
    QwStatus status;
    if (out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (data == NULL || size == 0u || !qwpng_apng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    status = qwpng_apng_open(data, size, &apng);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qwpng_apng_info(apng, &info);
    qwpng_apng_close(apng);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    *out_count = info.num_frames;
    return QW_STATUS_OK;
}

int qwimage_apng_timing(const uint8_t *data, size_t size, size_t frame_index,
                        uint32_t *out_delay_ms, uint32_t *out_loop_count,
                        int *out_has_loop)
{
    QwPngApng *apng = NULL;
    QwStatus status;
    if (!data || size == 0u || !out_delay_ms || !out_loop_count ||
        !out_has_loop) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_delay_ms = 0u;
    *out_loop_count = 0u;
    *out_has_loop = 0;
    if (!qwpng_apng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    status = qwpng_apng_open(data, size, &apng);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    status = qwpng_apng_timing(apng, frame_index, out_delay_ms,
                               out_loop_count, out_has_loop);
    qwpng_apng_close(apng);
    return (int)status;
}

int qwimage_apng_decode_frame(const void *data, size_t size, size_t index,
                              QwPageImage *out_page)
{
    QwPngApng *apng = NULL;
    QwPngApngInfo info;
    uint8_t *canvas = NULL;
    QwImagePixelFormat output_format;
    QwStatus status;
    int rc;

    if (out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
    if (data == NULL || size == 0u || !qwpng_apng_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    status = qwpng_apng_open((const uint8_t *)data, size, &apng);
    if (status != QW_STATUS_OK) {
        return (int)status;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qwpng_apng_info(apng, &info);
    if (status != QW_STATUS_OK) {
        qwpng_apng_close(apng);
        return (int)status;
    }
    if (index >= (size_t)info.num_frames) {
        qwpng_apng_close(apng);
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = apng_compose(apng, &info, index, &canvas);
    qwpng_apng_close(apng);
    if (status != QW_STATUS_OK) {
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
    rc = (int)status;
    return rc;
}
