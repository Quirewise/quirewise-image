/*
 * M6 per-frame description without decoding pixels.
 *
 * qwimage_pixels_frame_info() reports the display dimensions and animation
 * facts of one addressable frame/page.  It never calls a pixel decoder: PNG/
 * APNG/WebP/GIF facts come from their container headers, TIFF facts from the
 * IFD chain through the TIFF package's page-info API.
 */

#include "quirewise/image/pixels.h"

#include "image_internal.h"
#include "image_sequence.h"
#include "image_format_stubs.h"

#if QWIMAGE_ENABLE_FORMAT_TIFF
#include "quirewise/tiff/tiff.h"
#endif

#include <stdlib.h>
#include <string.h>

static uint32_t finfo_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void frame_info_reset(QwImagePixelsFrameInfo *fi)
{
    memset(fi, 0, sizeof(*fi));
    fi->struct_size = sizeof(*fi);
}

/* Bounding rectangle of APNG animation frame `index` from its fcTL chunk. */
static int apng_frame_rect(const uint8_t *d, size_t n, size_t index,
                           uint32_t *out_x, uint32_t *out_y, uint32_t *out_w,
                           uint32_t *out_h)
{
    size_t pos = 8u;
    size_t fc = 0u;
    while (pos + 12u <= n) {
        uint32_t len = finfo_be32(d + pos);
        const uint8_t *type = d + pos + 4u;
        const uint8_t *p = d + pos + 8u;
        if ((size_t)len > n - pos - 12u) return 0;
        if (memcmp(type, "fcTL", 4u) == 0 && len >= 26u) {
            if (fc == index) {
                *out_w = finfo_be32(p + 4u);
                *out_h = finfo_be32(p + 8u);
                *out_x = finfo_be32(p + 12u);
                *out_y = finfo_be32(p + 16u);
                return 1;
            }
            ++fc;
        }
        if (memcmp(type, "IEND", 4u) == 0) break;
        pos += 12u + (size_t)len;
    }
    return 0;
}

/* TIFF reader adapter for positional page info (keeps Image reader counters). */
#if QWIMAGE_ENABLE_FORMAT_TIFF
static QwStatus finfo_tiff_read(void *context, uint64_t offset, uint8_t *dst,
                                size_t len, size_t *got)
{
    QwImagePixelsReader *reader = (QwImagePixelsReader *)context;
    size_t g = 0u;
    QwStatus st;
    *got = 0u;
    if (offset > reader->size || (uint64_t)len > reader->size - offset) {
        return QW_STATUS_ERR_FORMAT;
    }
    reader->bytes_requested += (uint64_t)len;
    st = reader->read_at(reader->context, offset, dst, len, &g);
    if (st != QW_STATUS_OK) return st;
    if (g > len) return QW_STATUS_ERR_IO;
    reader->bytes_read += (uint64_t)g;
    *got = g;
    return QW_STATUS_OK;
}
#endif /* QWIMAGE_ENABLE_FORMAT_TIFF */

/* GIF frame rectangle (Image descriptor) for `index`; 0 when unavailable. */
static int gif_frame_rect(const uint8_t *d, size_t n, size_t index,
                          uint32_t *out_x, uint32_t *out_y, uint32_t *out_w,
                          uint32_t *out_h)
{
    return qwimage_gif_frame_rect(d, n, index, out_x, out_y, out_w, out_h) ==
           QW_STATUS_OK;
}

QwStatus qwimage_pixels_frame_info(const void *data, size_t size,
                                   size_t frame_index,
                                   QwImagePixelsFrameInfo *out_info)
{
    QwImagePixelsInfo info;
    QwStatus st;
    int is_default = frame_index == (size_t)QWIMAGE_PIXELS_DEFAULT_FRAME;
    uint32_t rect_x = 0u, rect_y = 0u, rect_w = 0u, rect_h = 0u;
    uint32_t delay = 0u, loops = 0u;
    int has_loop = 0;

    if (!out_info) return QW_STATUS_ERR_INVALID_ARGUMENT;
    frame_info_reset(out_info);
    st = qwimage_pixels_info(data, size, &info);
    if (st != QW_STATUS_OK) return st;
    if (info.detect == QWIMAGE_DETECT_UNKNOWN ||
        info.detect == QWIMAGE_DETECT_KNOWN_UNSUPPORTED)
        return QW_STATUS_ERR_UNSUPPORTED;
    if (info.detect != QWIMAGE_DETECT_SUPPORTED)
        return QW_STATUS_ERR_FORMAT;
    if (!is_default && (uint64_t)frame_index >= info.frame_count)
        return QW_STATUS_ERR_INVALID_ARGUMENT;

    out_info->width = info.display_width;
    out_info->height = info.display_height;
    out_info->stored_width = info.width;
    out_info->stored_height = info.height;
    out_info->loop_count = info.loop_count;
    out_info->has_loop = info.has_loop;

    if (strcmp(info.format, "png") == 0 || strcmp(info.format, "apng") == 0) {
        const uint8_t *d = (const uint8_t *)data;
        if (strcmp(info.format, "apng") == 0) {
            size_t index = is_default ? 0u : frame_index;
            out_info->kind = is_default && info.has_cover
                                 ? (uint32_t)QWIMAGE_FRAME_COVER
                                 : (uint32_t)QWIMAGE_FRAME_ANIMATION;
            if (!is_default || info.has_cover) {
                if (apng_frame_rect(d, size, index, &rect_x, &rect_y, &rect_w,
                                    &rect_h)) {
                    out_info->offset_x = rect_x;
                    out_info->offset_y = rect_y;
                    out_info->rect_width = rect_w;
                    out_info->rect_height = rect_h;
                } else {
                    out_info->rect_width = out_info->width;
                    out_info->rect_height = out_info->height;
                    if (!is_default) return QW_STATUS_ERR_FORMAT;
                }
            } else {
                out_info->rect_width = out_info->width;
                out_info->rect_height = out_info->height;
            }
            if (!is_default) {
                if (qwimage_pixels_animation_timing(data, size, frame_index,
                                                    &delay, &loops,
                                                    &has_loop) ==
                    QW_STATUS_OK) {
                    out_info->delay_ms = delay;
                    out_info->has_delay = 1u;
                    out_info->loop_count = loops;
                    out_info->has_loop = (uint8_t)(has_loop ? 1 : 0);
                }
            }
        } else {
            out_info->kind = (uint32_t)QWIMAGE_FRAME_DEFAULT;
            out_info->rect_width = out_info->width;
            out_info->rect_height = out_info->height;
        }
        return QW_STATUS_OK;
    }

#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (strcmp(info.format, "tiff") == 0) {
        QwTiffPageInfo page;
        size_t index = is_default ? 0u : frame_index;
        memset(&page, 0, sizeof(page));
        st = qwtiff_page_info((const uint8_t *)data, size, index, &page);
        if (st != QW_STATUS_OK) return QW_STATUS_ERR_FORMAT;
        out_info->kind = (uint32_t)QWIMAGE_FRAME_PAGE;
        out_info->width = page.output_width;
        out_info->height = page.output_height;
        out_info->stored_width = page.width;
        out_info->stored_height = page.height;
        out_info->rect_width = page.output_width;
        out_info->rect_height = page.output_height;
        out_info->has_loop = 0u;
        out_info->loop_count = 0u;
        return QW_STATUS_OK;
    }
#endif

    if (strcmp(info.format, "gif") == 0) {
        int animated = info.animation_frame_count > 0u;
        out_info->kind = animated ? (uint32_t)QWIMAGE_FRAME_ANIMATION
                                  : (uint32_t)QWIMAGE_FRAME_DEFAULT;
        if (animated && !is_default) {
            if (gif_frame_rect((const uint8_t *)data, size, frame_index,
                               &rect_x, &rect_y, &rect_w, &rect_h)) {
                out_info->offset_x = rect_x;
                out_info->offset_y = rect_y;
                out_info->rect_width = rect_w;
                out_info->rect_height = rect_h;
            } else {
                out_info->rect_width = out_info->width;
                out_info->rect_height = out_info->height;
            }
            if (qwimage_pixels_animation_timing(data, size, frame_index,
                                                &delay, &loops, &has_loop) ==
                QW_STATUS_OK) {
                out_info->delay_ms = delay;
                out_info->has_delay = 1u;
                out_info->loop_count = loops;
                out_info->has_loop = (uint8_t)(has_loop ? 1 : 0);
            }
        } else {
            out_info->rect_width = out_info->width;
            out_info->rect_height = out_info->height;
        }
        return QW_STATUS_OK;
    }

    if (strcmp(info.format, "webp") == 0) {
        if (info.animation_frame_count > 0u) {
            out_info->kind = (uint32_t)QWIMAGE_FRAME_ANIMATION;
            if (!is_default) {
                QwImageWebpAnimation *animation = NULL;
                size_t count = 0u;
                QwImageWebpFrameInfo wi;
                memset(&wi, 0, sizeof(wi));
                if (qwimage_webp_animation_create_borrowed(data, size,
                                                            &animation,
                                                            &count) ==
                        QW_STATUS_OK &&
                    frame_index < count &&
                    qwimage_webp_animation_frame_info(
                        animation, frame_index, &wi) == QW_STATUS_OK) {
                    out_info->offset_x = wi.x;
                    out_info->offset_y = wi.y;
                    out_info->rect_width = wi.width;
                    out_info->rect_height = wi.height;
                    out_info->delay_ms = wi.duration_ms;
                    out_info->has_delay = 1u;
                } else {
                    out_info->rect_width = out_info->width;
                    out_info->rect_height = out_info->height;
                }
                qwimage_webp_animation_free(animation);
            } else {
                out_info->rect_width = out_info->width;
                out_info->rect_height = out_info->height;
            }
            if (qwimage_pixels_animation_timing(data, size,
                                                is_default ? 0u : frame_index,
                                                &delay, &loops,
                                                &has_loop) == QW_STATUS_OK) {
                out_info->loop_count = loops;
                out_info->has_loop = (uint8_t)(has_loop ? 1 : 0);
                if (is_default) {
                    out_info->delay_ms = delay;
                    out_info->has_delay = 1u;
                }
            }
        } else {
            out_info->kind = (uint32_t)QWIMAGE_FRAME_DEFAULT;
            out_info->rect_width = out_info->width;
            out_info->rect_height = out_info->height;
        }
        return QW_STATUS_OK;
    }

    if (strcmp(info.format, "jpg") == 0) {
        out_info->kind = (uint32_t)QWIMAGE_FRAME_DEFAULT;
        out_info->rect_width = out_info->width;
        out_info->rect_height = out_info->height;
        return QW_STATUS_OK;
    }

    return QW_STATUS_ERR_UNSUPPORTED;
}

QwStatus qwimage_pixels_frame_info_from(QwImagePixelsReader *reader,
                                        size_t frame_index,
                                        QwImagePixelsFrameInfo *out_info)
{
    uint8_t *buf = NULL;
    size_t size = 0u;
    QwImagePixelsInfo info;
    QwStatus st;
    int is_default;
    if (!out_info || !reader) return QW_STATUS_ERR_INVALID_ARGUMENT;
    frame_info_reset(out_info);
    is_default = frame_index == (size_t)QWIMAGE_PIXELS_DEFAULT_FRAME;
    /* M7: resolve the format and geometry positionally first.  TIFF/BigTIFF
     * page facts come from the IFD through the TIFF package's positional
     * page-info API; static PNG/JPEG/BMP need only the bounded header parse.
     * Only formats whose frame rectangles/timings require scanning the
     * container (animated PNG/GIF/WebP) fall back to the whole-buffer path. */
    st = qwimage_pixels_info_from(reader, &info);
    if (st != QW_STATUS_OK) return st;
    if (info.detect == QWIMAGE_DETECT_UNKNOWN ||
        info.detect == QWIMAGE_DETECT_KNOWN_UNSUPPORTED) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (info.detect != QWIMAGE_DETECT_SUPPORTED) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (!is_default && (uint64_t)frame_index >= info.frame_count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (strcmp(info.format, "tiff") == 0) {
        QwTiffReader tr;
        QwTiffPageInfo page;
        size_t index = is_default ? 0u : frame_index;
        memset(&tr, 0, sizeof(tr));
        tr.struct_size = sizeof(tr);
        tr.context = reader;
        tr.size = reader->size;
        tr.read_at = finfo_tiff_read;
        memset(&page, 0, sizeof(page));
        st = qwtiff_page_info_from(&tr, index, &page);
        if (st != QW_STATUS_OK) return QW_STATUS_ERR_FORMAT;
        out_info->kind = (uint32_t)QWIMAGE_FRAME_PAGE;
        out_info->width = page.output_width;
        out_info->height = page.output_height;
        out_info->stored_width = page.width;
        out_info->stored_height = page.height;
        out_info->rect_width = page.output_width;
        out_info->rect_height = page.output_height;
        out_info->has_loop = 0u;
        out_info->loop_count = 0u;
        return QW_STATUS_OK;
    }
#endif
    if (strcmp(info.format, "jpg") == 0 || strcmp(info.format, "bmp") == 0 ||
        (strcmp(info.format, "png") == 0 && info.frame_count == 1u)) {
        out_info->kind = (uint32_t)QWIMAGE_FRAME_DEFAULT;
        out_info->width = info.display_width;
        out_info->height = info.display_height;
        out_info->stored_width = info.width;
        out_info->stored_height = info.height;
        out_info->rect_width = info.display_width;
        out_info->rect_height = info.display_height;
        out_info->loop_count = info.loop_count;
        out_info->has_loop = info.has_loop;
        return QW_STATUS_OK;
    }
    st = qwimage_pixels_reader_read_all(reader, &buf, &size);
    if (st != QW_STATUS_OK) return st;
    st = qwimage_pixels_frame_info(buf, size, frame_index, out_info);
    free(buf);
    return st;
}
