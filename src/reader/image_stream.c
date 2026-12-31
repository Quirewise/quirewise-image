/* Positional streaming decode sessions and cost plans for Image.
 *
 * This file owns the Image-level session/plan contract and the formats whose
 * streaming paths live inside Image (BMP; PNG is delegated to the PNG
 * package's checkpointed session).  Other formats report an explicit fallback
 * through the plan; they never silently full-decode from this path.
 *
 * Costs (also documented in pixels.h):
 *   working_bytes      per-call transient peak; cold and warm are identical
 *   session_bytes      fixed overhead of an ImagePixelsStreamSession
 *   index_limit_bytes  hard cap for the growable index (0 when stateless)
 *   index_bytes        current index usage (informational)
 *   output_bytes       out_width * out_height * 4
 *   fallback_*         estimates for a caller-chosen full-decode fallback
 */
#include "quirewise/image/pixels.h"

#if QWIMAGE_ENABLE_FORMAT_PNG
#include "quirewise/png/png.h"
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
#include "quirewise/tiff/tiff.h"
/* Oriented streaming requires the TIFF stream flags added in M8-A.  Fail the
 * build loudly if an older installed tiff.h shadows the candidate header,
 * instead of silently compiling the orientation paths out. */
#if !defined(QW_TIFF_STREAM_FLAG_STORED_ORIENTATION) || \
    !defined(QW_TIFF_STREAM_FLAG_DISPLAY_RATIONAL)
#error "quirewise-image requires the M8-A quirewise-tiff headers with STORED_ORIENTATION and DISPLAY_RATIONAL stream flags"
#endif
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
#include "quirewise/jpeg/jpeg.h"
#endif
#include "image_format_stubs.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define IMGS_SESSION_OVERHEAD 1024u
#define IMGS_BMP_PROBE_BYTES 64u
#define IMGS_BMP_OVERHEAD 8192u
#define IMGS_FULL_PROBE_PREFIX 8u

enum ImgStreamFormat {
    IMGS_FORMAT_OTHER = 0,
    IMGS_FORMAT_PNG = 1,
    IMGS_FORMAT_BMP = 2,
    IMGS_FORMAT_JPEG = 3,
    IMGS_FORMAT_TIFF = 4
};

typedef struct ImgBmpHeader {
    uint32_t width, height;
    uint32_t pixel_offset;
    uint64_t row_stride;
    uint32_t bit_count;
    uint32_t compression;
    int top_down;
    int streamable;      /* uncompressed 24/32-bit BI_RGB */
} ImgBmpHeader;

struct QwImagePixelsStreamSession {
    QwImagePixelsReader reader;   /* copy; read_at/context/size must stay valid */
    QwImagePixelsInfo info;
#if QWIMAGE_ENABLE_FORMAT_PNG
    QwPngStreamSession *png;
    QwPngStreamProbe png_probe;
    int have_png_probe;
    uint32_t png_fallback;        /* fallback when png == NULL */
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    ImgBmpHeader bmp;
    int have_bmp;
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    QwTiffStreamSession *tiff;
    QwTiffStreamProbe tiff_probe;
    int have_tiff_probe;
    uint32_t tiff_probe_page;
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    QwJpegStreamSession *jpeg;
    QwJpegStreamProbe jpeg_probe;
    int have_jpeg_probe;
#endif
    uint32_t format;
    uint64_t fixed_bytes;
};

/* ------------------------------------------------------------ helpers ---- */

static void imgs_plan_reset(QwImagePixelsStreamPlan *plan)
{
    if (plan != NULL) {
        memset(plan, 0, sizeof(*plan));
        plan->struct_size = sizeof(*plan);
    }
}

static void imgs_info_reset(QwImagePixelsStreamInfo *info)
{
    if (info != NULL) {
        memset(info, 0, sizeof(*info));
        info->struct_size = sizeof(*info);
    }
}

static void imgs_stats_reset(QwImagePixelsStats *stats)
{
    if (stats != NULL) {
        memset(stats, 0, sizeof(*stats));
        stats->struct_size = sizeof(*stats);
    }
}

static int imgs_reader_valid(const QwImagePixelsReader *reader)
{
    return reader != NULL && reader->read_at != NULL && reader->size != 0u &&
           reader->size <= (uint64_t)SIZE_MAX &&
           (reader->struct_size == 0u ||
            reader->struct_size == sizeof(QwImagePixelsReader));
}

static int imgs_request_valid(const QwImagePixelsStreamRequest *request)
{
    if (request == NULL || request->struct_size != sizeof(*request) ||
        request->width == 0u || request->height == 0u ||
        request->flags != 0u || request->reserved[0] != 0u ||
        request->reserved[1] != 0u || request->sampling > 2u) {
        return 0;
    }
    if (request->orientation != QWIMAGE_ORIENTATION_POLICY_RAW &&
        request->orientation != QWIMAGE_ORIENTATION_POLICY_AUTO) {
        return 0;
    }
    if (request->sampling == 2u &&
        (request->scale_num == 0u || request->scale_den == 0u)) {
        return 0;
    }
    return 1;
}

/* Strict positional read on the Image reader, updating its counters.  Short
 * reads inside the declared range are I/O errors; a short read that reaches
 * the declared end is corruption. */
static QwStatus imgs_read_exact(QwImagePixelsReader *reader, uint64_t offset,
                                uint8_t *dst, size_t size)
{
    if (size == 0u) {
        return QW_STATUS_OK;
    }
    if (offset > reader->size || (uint64_t)size > reader->size - offset) {
        return QW_STATUS_ERR_FORMAT;
    }
    for (;;) {
        size_t got = 0u;
        QwStatus st;
        reader->bytes_requested += (uint64_t)size;
        st = reader->read_at(reader->context, offset, dst, size, &got);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (got > size) {
            return QW_STATUS_ERR_IO;
        }
        reader->bytes_read += (uint64_t)got;
        if (got == size) {
            return QW_STATUS_OK;
        }
        if (offset + (uint64_t)got == reader->size ||
            offset + (uint64_t)size == reader->size) {
            return QW_STATUS_ERR_FORMAT;
        }
        return QW_STATUS_ERR_IO;
    }
}

/* Read for a cost probe without touching reader counters (plan must have no
 * observable side effects besides host reads). */
static QwStatus imgs_probe_read(QwImagePixelsReader *reader, uint64_t offset,
                                uint8_t *dst, size_t size)
{
    size_t got = 0u;
    QwStatus st;
    if (offset > reader->size || (uint64_t)size > reader->size - offset) {
        return QW_STATUS_ERR_FORMAT;
    }
    st = reader->read_at(reader->context, offset, dst, size, &got);
    if (st != QW_STATUS_OK) {
        return st;
    }
    if (got != size) {
        return offset + (uint64_t)size >= reader->size ? QW_STATUS_ERR_FORMAT
                                                       : QW_STATUS_ERR_IO;
    }
    return QW_STATUS_OK;
}

/* PNG package read adapter: keeps Image reader byte counters current. */
static QwStatus imgs_png_read(void *user, uint64_t offset, uint8_t *dst,
                              size_t size, size_t *out_read)
{
    QwImagePixelsReader *reader = (QwImagePixelsReader *)user;
    size_t got = 0u;
    QwStatus st;
    *out_read = 0u;
    if (offset > reader->size || (uint64_t)size > reader->size - offset) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (size != 0u) {
        reader->bytes_requested += (uint64_t)size;
        st = reader->read_at(reader->context, offset, dst, size, &got);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (got > size) {
            return QW_STATUS_ERR_IO;
        }
        reader->bytes_read += (uint64_t)got;
    }
    *out_read = got;
    return QW_STATUS_OK;
}

static QwStatus imgs_png_probe_read(void *user, uint64_t offset, uint8_t *dst,
                                    size_t size, size_t *out_read)
{
    QwImagePixelsReader *reader = (QwImagePixelsReader *)user;
    size_t got = 0u;
    QwStatus st;
    *out_read = 0u;
    if (offset > reader->size || (uint64_t)size > reader->size - offset) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    st = reader->read_at(reader->context, offset, dst, size, &got);
    if (st != QW_STATUS_OK) {
        return st;
    }
    if (got > size) {
        return QW_STATUS_ERR_IO;
    }
    *out_read = got;
    return QW_STATUS_OK;
}

#if QWIMAGE_ENABLE_FORMAT_PNG
static void imgs_png_options(QwPngStreamOptions *o,
                             QwImagePixelsReader *reader, int probe)
{
    memset(o, 0, sizeof(*o));
    o->struct_size = sizeof(*o);
    o->read_at = probe ? imgs_png_probe_read : imgs_png_read;
    o->user = reader;
    o->total_size = reader->size;
}
#endif

#if QWIMAGE_ENABLE_FORMAT_TIFF
static void imgs_tiff_options(QwTiffStreamOptions *o,
                              QwImagePixelsReader *reader, int probe)
{
    memset(o, 0, sizeof(*o));
    o->struct_size = sizeof(*o);
    o->read_at = probe ? imgs_png_probe_read : imgs_png_read;
    o->user = reader;
    o->total_size = reader->size;
#ifdef QW_TIFF_STREAM_FLAG_STORED_ORIENTATION
    /* Image owns display->stored mapping and upright tile output; ask TIFF
     * for stored-coordinate streaming on otherwise-streamable oriented pages. */
    o->flags |= QW_TIFF_STREAM_FLAG_STORED_ORIENTATION;
#endif
}

static uint32_t imgs_tiff_page(const QwImagePixelsStreamRequest *request)
{
    return request->frame_index == QWIMAGE_PIXELS_DEFAULT_FRAME
               ? 0u
               : request->frame_index;
}

static uint32_t imgs_tiff_fallback(uint32_t fallback)
{
    switch (fallback) {
    case QW_TIFF_STREAM_FALLBACK_ORIENTATION:
        return QWIMAGE_STREAM_FALLBACK_ORIENTATION;
    case QW_TIFF_STREAM_FALLBACK_BUDGET_WORKING:
        return QWIMAGE_STREAM_FALLBACK_BUDGET_WORKING;
    case QW_TIFF_STREAM_FALLBACK_BUDGET_OUTPUT:
        return QWIMAGE_STREAM_FALLBACK_BUDGET_OUTPUT;
    case QW_TIFF_STREAM_FALLBACK_NONE:
        return QWIMAGE_STREAM_FALLBACK_NONE;
    default:
        return QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE;
    }
}
#endif

#if QWIMAGE_ENABLE_FORMAT_JPG
static void imgs_jpeg_options(QwJpegStreamOptions *o,
                              QwImagePixelsReader *reader, int probe)
{
    memset(o, 0, sizeof(*o));
    o->struct_size = sizeof(*o);
    o->read_at = probe ? imgs_png_probe_read : imgs_png_read;
    o->user = reader;
    o->total_size = reader->size;
}

static uint32_t imgs_jpeg_fallback(uint32_t fallback)
{
    return fallback == QW_JPEG_STREAM_FALLBACK_NONE
               ? QWIMAGE_STREAM_FALLBACK_NONE
               : QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE;
}
#endif

static uint64_t imgs_scaled_dim(uint32_t source, uint32_t num, uint32_t den)
{
    uint64_t v = ((uint64_t)source * (uint64_t)num + den / 2u) / den;
    return v == 0u ? 1u : v;
}

static uint32_t imgs_rational_source(int64_t scaled, uint32_t source_len,
                                     uint32_t scaled_limit, uint32_t num,
                                     uint32_t den)
{
    uint64_t value;
    if (scaled < 0 || (uint64_t)scaled >= (uint64_t)scaled_limit) {
        return source_len - 1u;
    }
    (void)num;
    (void)den;
    /* M7 canonical mapping uses the rounded scaled content size for this
     * axis: floor((2*scaled+1)*source_len / (2*scaled_limit)). */
    value = ((uint64_t)2u * (uint64_t)scaled + 1u) *
            (uint64_t)source_len /
            ((uint64_t)2u * (uint64_t)scaled_limit);
    if (value >= source_len) {
        value = source_len - 1u;
    }
    return (uint32_t)value;
}

static uint32_t imgs_window_index(uint32_t index, uint32_t window,
                                  uint32_t target, uint32_t origin)
{
    uint64_t product = ((uint64_t)2u * index + 1u) * (uint64_t)window;
    uint64_t value = product / ((uint64_t)2u * target);
    if (value >= window) {
        value = window - 1u;
    }
    return origin + (uint32_t)value;
}

/* --------------------------------------------------------- BMP header ---- */

#if QWIMAGE_ENABLE_FORMAT_BMP
static int imgs_bmp_parse_header(const uint8_t *buf, size_t len,
                                 uint64_t file_size, ImgBmpHeader *h)
{
    uint32_t dib_size;
    uint32_t colors_used = 0u;
    uint16_t planes;
    uint64_t row_bits, stride, pixel_bytes;

    memset(h, 0, sizeof(*h));
    if (buf == NULL || len < 26u || buf[0] != 'B' || buf[1] != 'M') {
        return 0;
    }
    h->pixel_offset = (uint32_t)buf[10] | ((uint32_t)buf[11] << 8) |
                      ((uint32_t)buf[12] << 16) | ((uint32_t)buf[13] << 24);
    dib_size = (uint32_t)buf[14] | ((uint32_t)buf[15] << 8) |
               ((uint32_t)buf[16] << 16) | ((uint32_t)buf[17] << 24);
    if (dib_size == 12u) {
        uint32_t w = (uint32_t)buf[18] | ((uint32_t)buf[19] << 8);
        uint32_t oh = (uint32_t)buf[20] | ((uint32_t)buf[21] << 8);
        planes = (uint16_t)(buf[22] | (buf[23] << 8));
        h->bit_count = (uint32_t)buf[24] | ((uint32_t)buf[25] << 8);
        h->width = w;
        h->height = oh;
        h->compression = 0u;
        h->top_down = 0;
        if (h->width == 0u || h->height == 0u || planes != 1u) {
            return 0;
        }
    } else {
        int32_t ws, hs;
        if (len < 54u) {
            return 0;
        }
        ws = (int32_t)((uint32_t)buf[18] | ((uint32_t)buf[19] << 8) |
                       ((uint32_t)buf[20] << 16) | ((uint32_t)buf[21] << 24));
        hs = (int32_t)((uint32_t)buf[22] | ((uint32_t)buf[23] << 8) |
                       ((uint32_t)buf[24] << 16) | ((uint32_t)buf[25] << 24));
        planes = (uint16_t)(buf[26] | (buf[27] << 8));
        h->bit_count = (uint32_t)buf[28] | ((uint32_t)buf[29] << 8);
        h->compression = (uint32_t)buf[30] | ((uint32_t)buf[31] << 8) |
                         ((uint32_t)buf[32] << 16) | ((uint32_t)buf[33] << 24);
        colors_used = (uint32_t)buf[46] | ((uint32_t)buf[47] << 8) |
                      ((uint32_t)buf[48] << 16) | ((uint32_t)buf[49] << 24);
        (void)colors_used;
        if (ws <= 0 || hs == 0 || hs == INT32_MIN || planes != 1u) {
            return 0;
        }
        h->width = (uint32_t)ws;
        h->top_down = hs < 0;
        h->height = (uint32_t)(hs < 0 ? -(int64_t)hs : (int64_t)hs);
        if (dib_size != 40u && dib_size != 52u && dib_size != 56u &&
            dib_size != 108u && dib_size != 124u) {
            return 0;
        }
    }
    if (h->pixel_offset < 14u + dib_size || h->pixel_offset >= file_size) {
        return 0;
    }
    row_bits = (uint64_t)h->width * h->bit_count;
    if (row_bits == 0u || row_bits > (uint64_t)SIZE_MAX - 31u) {
        return 0;
    }
    stride = ((row_bits + 31u) / 32u) * 4u;
    if (stride == 0u || (uint64_t)h->height > UINT64_MAX / stride) {
        return 0;
    }
    pixel_bytes = stride * (uint64_t)h->height;
    if (pixel_bytes > file_size - h->pixel_offset) {
        return 0;
    }
    h->row_stride = stride;
    h->streamable = h->compression == 0u &&
                    (h->bit_count == 24u || h->bit_count == 32u);
    return 1;
}

static QwStatus imgs_bmp_load_header(QwImagePixelsReader *reader,
                                     ImgBmpHeader *h, int probe)
{
    uint8_t buf[IMGS_BMP_PROBE_BYTES];
    size_t want = reader->size < IMGS_BMP_PROBE_BYTES
                      ? (size_t)reader->size
                      : IMGS_BMP_PROBE_BYTES;
    QwStatus st;
    if (want < 26u) {
        return QW_STATUS_ERR_FORMAT;
    }
    st = probe ? imgs_probe_read(reader, 0u, buf, want)
               : imgs_read_exact(reader, 0u, buf, want);
    if (st != QW_STATUS_OK) {
        return st;
    }
    if (!imgs_bmp_parse_header(buf, want, reader->size, h)) {
        return QW_STATUS_ERR_FORMAT;
    }
    return QW_STATUS_OK;
}

/* Determine the source-x byte range a BMP request needs.  Returns 0 when no
 * output pixel maps into the source (all transparent). */
static int imgs_bmp_range(const ImgBmpHeader *h,
                          const QwImagePixelsStreamRequest *request,
                          uint32_t out_w, uint32_t out_h,
                          uint32_t *out_min_x, uint32_t *out_max_x,
                          uint32_t *out_rows)
{
    uint32_t ox;
    if (request->sampling == 2u) {
        uint64_t sw = imgs_scaled_dim(h->width, request->scale_num,
                                      request->scale_den);
        uint64_t sh = imgs_scaled_dim(h->height, request->scale_num,
                                      request->scale_den);
        uint32_t min_x = UINT32_MAX, max_x = 0u;
        int any = 0;
        if (sw > UINT32_MAX || sh > UINT32_MAX) {
            return 0;
        }
        for (ox = 0u; ox < out_w; ++ox) {
            int64_t scaled_x = request->scale_origin_x + (int64_t)ox;
            uint32_t sx;
            if (scaled_x < 0 || (uint64_t)scaled_x >= sw) {
                continue;
            }
            sx = imgs_rational_source(scaled_x, h->width, (uint32_t)sw,
                                      request->scale_num, request->scale_den);
            if (!any || sx < min_x) min_x = sx;
            if (!any || sx > max_x) max_x = sx;
            any = 1;
        }
        if (!any) {
            return 0;
        }
        *out_min_x = min_x;
        *out_max_x = max_x;
        *out_rows = out_h;
        return 1;
    }
    *out_min_x = request->x;
    *out_max_x = request->x + request->width - 1u;
    *out_rows = request->height;
    return 1;
}

static QwStatus imgs_bmp_plan(const ImgBmpHeader *h,
                              const QwImagePixelsStreamRequest *request,
                              QwImagePixelsStreamPlan *plan)
{
    uint32_t out_w, out_h, min_x, max_x, rows;
    uint64_t out_bytes, row_range, working;
    uint32_t bpp = h->bit_count / 8u;

    plan->x = request->x;
    plan->y = request->y;
    plan->width = request->width;
    plan->height = request->height;
    plan->out_width = request->out_width != 0u ? request->out_width
                                               : request->width;
    plan->out_height = request->out_height != 0u ? request->out_height
                                                 : request->height;
    if (!h->streamable) {
        return QW_STATUS_OK;
    }
    if (request->x >= h->width || request->y >= h->height ||
        request->width > h->width - request->x ||
        request->height > h->height - request->y) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    out_w = request->out_width != 0u ? request->out_width : request->width;
    out_h = request->out_height != 0u ? request->out_height : request->height;
    if (out_w == 0u || out_h == 0u ||
        (uint64_t)out_h > UINT64_MAX / ((uint64_t)out_w * 4u)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    plan->out_width = out_w;
    plan->out_height = out_h;
    out_bytes = (uint64_t)out_w * out_h * 4u;
    if (out_bytes > (uint64_t)SIZE_MAX) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (request->sampling == 2u) {
        uint64_t sw = imgs_scaled_dim(h->width, request->scale_num,
                                      request->scale_den);
        uint64_t sh = imgs_scaled_dim(h->height, request->scale_num,
                                      request->scale_den);
        if (sw > UINT32_MAX || sh > UINT32_MAX ||
            request->scale_origin_x > INT64_MAX - (int64_t)out_w ||
            request->scale_origin_y > INT64_MAX - (int64_t)out_h ||
            request->scale_origin_x < INT64_MIN + (int64_t)out_w ||
            request->scale_origin_y < INT64_MIN + (int64_t)out_h ||
            request->x != 0u || request->y != 0u) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
    }
    if (!imgs_bmp_range(h, request, out_w, out_h, &min_x, &max_x, &rows)) {
        plan->supported = 1u;
        plan->path = QWIMAGE_REGION_PATH_NATIVE_REGION;
        plan->output_bytes = out_bytes;
        plan->working_bytes = IMGS_BMP_OVERHEAD + 64u;
        plan->cold_rows_scanned = 0u;
        plan->warm_rows_scanned = 0u;
        return QW_STATUS_OK;
    }
    row_range = (uint64_t)(max_x - min_x + 1u) * bpp;
    if (row_range > UINT64_MAX - IMGS_BMP_OVERHEAD) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    working = row_range + IMGS_BMP_OVERHEAD;
    plan->supported = 1u;
    plan->path = QWIMAGE_REGION_PATH_NATIVE_REGION;
    plan->output_bytes = out_bytes;
    plan->working_bytes = working;
    plan->cold_rows_scanned = rows;
    plan->warm_rows_scanned = rows;
    return QW_STATUS_OK;
}

#endif /* QWIMAGE_ENABLE_FORMAT_BMP */

/* ------------------------------------------------------ plan: PNG path ---- */

static void imgs_fill_fallback_cost(QwImagePixelsStreamPlan *plan,
                                    uint32_t width, uint32_t height,
                                    uint32_t channels, uint32_t bit_depth,
                                    uint64_t input_bytes);

/* A3/R1: orientation-aware stream requests.  With request->orientation ==
 * QWIMAGE_ORIENTATION_POLICY_AUTO an oriented JPEG/TIFF stored source accepts
 * display-space windows/scaled origins, maps them to stored-space requests for
 * the existing stored-coordinate stream decoders, and the small returned tile
 * is permuted to upright RGBA.  RAW keeps the historical stored-space
 * semantics (orientation fallback for oriented JPEG/TIFF streams). */
typedef struct ImgsOrientCodec {
    uint32_t x, y, width, height;       /* stored-space codec window */
    uint32_t out_width, out_height;     /* stored-space codec output tile */
    uint32_t sampling;
    uint32_t scale_num, scale_den;
    int64_t scale_origin_x, scale_origin_y;
    uint32_t display_width, display_height; /* full display dims */
} ImgsOrientCodec;

static void imgs_orient_display_dims(uint32_t orientation, uint32_t width,
                                     uint32_t height, uint32_t *display_width,
                                     uint32_t *display_height) {
    if (orientation >= 5u && orientation <= 8u) {
        *display_width = height;
        *display_height = width;
    } else {
        *display_width = width;
        *display_height = height;
    }
}

static int imgs_orient_auto(const QwImagePixelsStreamRequest *request,
                            uint32_t orientation, uint32_t width,
                            uint32_t height, ImgsOrientCodec *out) {
    uint32_t display_w, display_h, out_w, out_h;
    memset(out, 0, sizeof(*out));
    if (orientation < 2u || orientation > 8u || width == 0u || height == 0u) {
        return 0;
    }
    imgs_orient_display_dims(orientation, width, height, &display_w,
                             &display_h);
    out_w = request->out_width != 0u ? request->out_width : request->width;
    out_h = request->out_height != 0u ? request->out_height : request->height;
    if (out_w == 0u || out_h == 0u) {
        return 0;
    }
    out->display_width = display_w;
    out->display_height = display_h;
    if (request->sampling == 2u) {
        int64_t sw_s = (int64_t)imgs_scaled_dim(width, request->scale_num,
                                                request->scale_den);
        int64_t sh_s = (int64_t)imgs_scaled_dim(height, request->scale_num,
                                                request->scale_den);
        int64_t ox = request->scale_origin_x;
        int64_t oy = request->scale_origin_y;
        int64_t ow = (int64_t)out_w;
        int64_t oh = (int64_t)out_h;
        int64_t sx, sy, tw, th;
        if (request->x != 0u || request->y != 0u ||
            request->width != display_w || request->height != display_h ||
            request->scale_num == 0u || request->scale_den == 0u) {
            return 0;
        }
        switch (orientation) {
            case 2u: sx = sw_s - ox - ow; sy = oy; tw = ow; th = oh; break;
            case 3u: sx = sw_s - ox - ow; sy = sh_s - oy - oh; tw = ow; th = oh; break;
            case 4u: sx = ox; sy = sh_s - oy - oh; tw = ow; th = oh; break;
            case 5u: sx = oy; sy = ox; tw = oh; th = ow; break;
            case 6u: sx = oy; sy = sh_s - ox - ow; tw = oh; th = ow; break;
            case 7u: sx = sw_s - oy - oh; sy = sh_s - ox - ow; tw = oh; th = ow; break;
            case 8u: sx = sw_s - oy - oh; sy = ox; tw = oh; th = ow; break;
            default: return 0;
        }
        if (tw <= 0 || th <= 0 || tw > (int64_t)UINT32_MAX ||
            th > (int64_t)UINT32_MAX) {
            return 0;
        }
        out->x = 0u;
        out->y = 0u;
        out->width = width;
        out->height = height;
        out->out_width = (uint32_t)tw;
        out->out_height = (uint32_t)th;
        out->sampling = 2u;
        out->scale_num = request->scale_num;
        out->scale_den = request->scale_den;
        out->scale_origin_x = sx;
        out->scale_origin_y = sy;
        return 1;
    }
    if (request->sampling != 0u && request->sampling != 1u) {
        return 0;
    }
    if (out_w != request->width || out_h != request->height) {
        return 0;
    }
    {
        uint32_t x = request->x, y = request->y;
        uint32_t w = request->width, h = request->height;
        uint32_t sx, sy, sw, sh;
        if (w == 0u || h == 0u || x >= display_w || y >= display_h ||
            w > display_w - x || h > display_h - y) {
            return 0;
        }
        switch (orientation) {
            case 2u: sx = width - x - w; sy = y; sw = w; sh = h; break;
            case 3u: sx = width - x - w; sy = height - y - h; sw = w; sh = h; break;
            case 4u: sx = x; sy = height - y - h; sw = w; sh = h; break;
            case 5u: sx = y; sy = x; sw = h; sh = w; break;
            case 6u: sx = y; sy = height - x - w; sw = h; sh = w; break;
            case 7u: sx = width - y - h; sy = height - x - w; sw = h; sh = w; break;
            case 8u: sx = width - y - h; sy = x; sw = h; sh = w; break;
            default: return 0;
        }
        out->x = sx;
        out->y = sy;
        out->width = sw;
        out->height = sh;
        out->out_width = sw;
        out->out_height = sh;
        out->sampling = 1u;
        return 1;
    }
}

/* Permute a stored-orientation RGBA tile of sw x sh pixels into upright RGBA
 * (display dims swap for orientations 5..8).  dst must hold the same pixel
 * count; src and dst must not overlap. */
static void imgs_orient_tile(const uint8_t *src, uint32_t sw, uint32_t sh,
                             uint32_t orientation, uint8_t *dst) {
    uint32_t dw = orientation >= 5u ? sh : sw;
    uint32_t dh = orientation >= 5u ? sw : sh;
    uint32_t x, y;
    for (y = 0u; y < dh; y++) {
        for (x = 0u; x < dw; x++) {
            uint32_t sx, sy;
            switch (orientation) {
                case 2u: sx = sw - 1u - x; sy = y; break;
                case 3u: sx = sw - 1u - x; sy = sh - 1u - y; break;
                case 4u: sx = x; sy = sh - 1u - y; break;
                case 5u: sx = y; sy = x; break;
                case 6u: sx = y; sy = sh - 1u - x; break;
                case 7u: sx = sw - 1u - y; sy = sh - 1u - x; break;
                case 8u: sx = sw - 1u - y; sy = x; break;
                default: sx = x; sy = y; break;
            }
            memcpy(dst + ((size_t)y * dw + x) * 4u,
                   src + ((size_t)sy * sw + sx) * 4u, 4u);
        }
    }
}

#if QWIMAGE_ENABLE_FORMAT_TIFF
static QwStatus imgs_tiff_plan(QwImagePixelsReader *reader,
                               QwImagePixelsStreamSession *session,
                               const QwImagePixelsStreamRequest *request,
                               QwImagePixelsStreamPlan *plan)
{
    QwTiffStreamOptions to;
    QwTiffStreamProbe tp;
    uint32_t page = imgs_tiff_page(request);
    uint32_t out_w, out_h;
    uint64_t out_bytes;
    QwStatus st;

    memset(&tp, 0, sizeof(tp));
    if (session != NULL && session->have_tiff_probe &&
        page == session->tiff_probe_page) {
        tp = session->tiff_probe;
    } else {
        imgs_tiff_options(&to, reader, 1);
        to.page_index = page;
        st = qwtiff_stream_probe(&to, &tp);
        if (st != QW_STATUS_OK) {
            return st;
        }
    }
    if (request->orientation == QWIMAGE_ORIENTATION_POLICY_AUTO &&
        tp.orientation >= 2u) {
        ImgsOrientCodec oc;
        uint64_t rows;
        uint64_t stored_tile_bytes;
        if (!imgs_orient_auto(request, tp.orientation, tp.width, tp.height,
                              &oc)) {
            plan->supported = 0u;
            plan->path = 0u;
            plan->fallback = QWIMAGE_STREAM_FALLBACK_ORIENTATION;
            return QW_STATUS_OK;
        }
        out_w = request->out_width != 0u ? request->out_width : request->width;
        out_h = request->out_height != 0u ? request->out_height
                                          : request->height;
        if (out_w == 0u || out_h == 0u ||
            (uint64_t)out_h > UINT64_MAX / ((uint64_t)out_w * 4u)) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        out_bytes = (uint64_t)out_w * out_h * 4u;
        if (out_bytes > (uint64_t)SIZE_MAX) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        stored_tile_bytes = (uint64_t)oc.out_width * oc.out_height * 4u;
        if (stored_tile_bytes == 0u ||
            stored_tile_bytes > (uint64_t)SIZE_MAX) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        plan->source_width = oc.display_width;
        plan->source_height = oc.display_height;
        plan->x = request->x;
        plan->y = request->y;
        plan->width = request->width;
        plan->height = request->height;
        plan->out_width = out_w;
        plan->out_height = out_h;
        plan->orientation_applied = tp.orientation;
        plan->colour_policy = 0u;
        imgs_fill_fallback_cost(plan, tp.width, tp.height,
                                tp.samples_per_pixel != 0u
                                    ? tp.samples_per_pixel
                                    : 4u,
                                tp.bits_per_sample != 0u
                                    ? tp.bits_per_sample
                                    : 8u,
                                reader->size);
        if (!tp.stream_supported) {
            plan->supported = 0u;
            plan->path = 0u;
            plan->fallback = imgs_tiff_fallback(tp.fallback);
            return QW_STATUS_OK;
        }
        plan->supported = 1u;
        plan->path = QWIMAGE_REGION_PATH_NATIVE_REGION;
        plan->fallback = QWIMAGE_STREAM_FALLBACK_NONE;
        plan->working_bytes = tp.working_bytes + stored_tile_bytes;
        plan->session_bytes = qwtiff_stream_session_fixed_bytes() +
                              IMGS_SESSION_OVERHEAD;
        plan->index_limit_bytes = qwtiff_stream_index_limit_bytes();
        plan->index_bytes = (session != NULL && session->tiff != NULL)
                                ? qwtiff_stream_session_index_bytes(session->tiff)
                                : 0u;
        plan->output_bytes = out_bytes;
        if (request->sampling == 2u) {
            rows = tp.height;
        } else {
            uint64_t block_rows = tp.tiled ? (uint64_t)tp.tile_length
                                           : (uint64_t)tp.rows_per_strip;
            uint64_t first, last, end;
            if (block_rows == 0u || block_rows > tp.height) {
                block_rows = tp.height;
            }
            first = (uint64_t)oc.y / block_rows;
            last = ((uint64_t)oc.y + oc.height - 1u) / block_rows;
            end = (last + 1u) * block_rows;
            if (end > tp.height) {
                end = tp.height;
            }
            rows = end - first * block_rows;
        }
        plan->cold_rows_scanned = rows;
        plan->warm_rows_scanned = rows;
        return QW_STATUS_OK;
    }
    if (request->sampling == 2u &&
        (request->x != 0u || request->y != 0u)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (request->x >= tp.width || request->y >= tp.height ||
        request->width > tp.width - request->x ||
        request->height > tp.height - request->y) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    out_w = request->out_width != 0u ? request->out_width : request->width;
    out_h = request->out_height != 0u ? request->out_height : request->height;
    if (out_w == 0u || out_h == 0u ||
        (uint64_t)out_h > UINT64_MAX / ((uint64_t)out_w * 4u)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    out_bytes = (uint64_t)out_w * out_h * 4u;
    if (out_bytes > (uint64_t)SIZE_MAX) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    plan->source_width = tp.width;
    plan->source_height = tp.height;
    plan->x = request->x;
    plan->y = request->y;
    plan->width = request->width;
    plan->height = request->height;
    plan->out_width = out_w;
    plan->out_height = out_h;
    plan->orientation_applied = 0u;
    plan->colour_policy = 0u;
    imgs_fill_fallback_cost(plan, tp.width, tp.height,
                            tp.samples_per_pixel != 0u
                                ? tp.samples_per_pixel
                                : 4u,
                            tp.bits_per_sample != 0u ? tp.bits_per_sample : 8u,
                            reader->size);
    if (!tp.stream_supported) {
        plan->supported = 0u;
        plan->path = 0u;
        plan->fallback = imgs_tiff_fallback(tp.fallback);
        return QW_STATUS_OK;
    }
    plan->supported = 1u;
    plan->path = QWIMAGE_REGION_PATH_NATIVE_REGION;
    plan->fallback = QWIMAGE_STREAM_FALLBACK_NONE;
    plan->working_bytes = tp.working_bytes;
    plan->session_bytes = qwtiff_stream_session_fixed_bytes() +
                          IMGS_SESSION_OVERHEAD;
    plan->index_limit_bytes = qwtiff_stream_index_limit_bytes();
    plan->index_bytes = (session != NULL && session->tiff != NULL)
                            ? qwtiff_stream_session_index_bytes(session->tiff)
                            : 0u;
    plan->output_bytes = out_bytes;
    {
        uint64_t block_rows = tp.tiled ? (uint64_t)tp.tile_length
                                       : (uint64_t)tp.rows_per_strip;
        uint64_t rows;
        if (request->sampling == 2u) {
            rows = tp.height;
        } else {
            uint64_t first, last, end;
            if (block_rows == 0u || block_rows > tp.height) {
                block_rows = tp.height;
            }
            first = (uint64_t)request->y / block_rows;
            last = ((uint64_t)request->y + request->height - 1u) / block_rows;
            end = (last + 1u) * block_rows;
            if (end > tp.height) {
                end = tp.height;
            }
            rows = end - first * block_rows;
        }
        plan->cold_rows_scanned = rows;
        plan->warm_rows_scanned = rows;
    }
    return QW_STATUS_OK;
}

#endif /* QWIMAGE_ENABLE_FORMAT_TIFF */

#if QWIMAGE_ENABLE_FORMAT_JPG
static QwStatus imgs_jpeg_plan(QwImagePixelsReader *reader,
                               QwImagePixelsStreamSession *session,
                               const QwImagePixelsStreamRequest *request,
                               QwImagePixelsStreamPlan *plan)
{
    QwJpegStreamOptions jo;
    QwJpegStreamProbe jp;
    uint32_t out_w, out_h;
    uint64_t out_bytes;
    QwStatus st;

    memset(&jp, 0, sizeof(jp));
    if (request->orientation == QWIMAGE_ORIENTATION_POLICY_AUTO &&
        session != NULL && session->jpeg != NULL &&
        session->info.orientation >= 2u &&
        session->info.orientation_applied == 0u) {
        ImgsOrientCodec oc;
        uint32_t ow, oh;
        QwStatus ast;
        if (!imgs_orient_auto(request, session->info.orientation,
                              session->info.width, session->info.height,
                              &oc)) {
            plan->supported = 0u;
            plan->path = 0u;
            plan->fallback = QWIMAGE_STREAM_FALLBACK_ORIENTATION;
            return QW_STATUS_OK;
        }
        memset(&jo, 0, sizeof(jo));
        jo.struct_size = sizeof(jo);
        jo.x = oc.x;
        jo.y = oc.y;
        jo.width = oc.width;
        jo.height = oc.height;
        jo.out_width = oc.out_width;
        jo.out_height = oc.out_height;
        jo.sampling = oc.sampling;
        jo.scale_num = oc.scale_num;
        jo.scale_den = oc.scale_den;
        jo.scale_origin_x = oc.scale_origin_x;
        jo.scale_origin_y = oc.scale_origin_y;
        ast = qwjpeg_stream_session_plan(session->jpeg, &jo, &jp);
        if (ast != QW_STATUS_OK) {
            return ast;
        }
        ow = request->out_width != 0u ? request->out_width : request->width;
        oh = request->out_height != 0u ? request->out_height
                                       : request->height;
        if (ow == 0u || oh == 0u ||
            (uint64_t)oh > UINT64_MAX / ((uint64_t)ow * 4u)) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        out_bytes = (uint64_t)ow * oh * 4u;
        if (out_bytes > (uint64_t)SIZE_MAX) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        plan->source_width = oc.display_width;
        plan->source_height = oc.display_height;
        plan->x = request->x;
        plan->y = request->y;
        plan->width = request->width;
        plan->height = request->height;
        plan->out_width = ow;
        plan->out_height = oh;
        plan->orientation_applied = session->info.orientation;
        plan->colour_policy = 0u;
        imgs_fill_fallback_cost(plan, session->info.width,
                                session->info.height,
                                session->info.channels != 0u
                                    ? session->info.channels
                                    : 3u,
                                8u, reader->size);
        if (!jp.supported) {
            plan->supported = 0u;
            plan->path = 0u;
            plan->fallback = imgs_jpeg_fallback(jp.fallback);
            return QW_STATUS_OK;
        }
        if (jp.working_bytes == 0u) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        plan->supported = 1u;
        plan->path = QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN;
        plan->fallback = QWIMAGE_STREAM_FALLBACK_NONE;
        plan->working_bytes = jp.working_bytes + out_bytes;
        plan->session_bytes = qwjpeg_stream_session_fixed_bytes() +
                              IMGS_SESSION_OVERHEAD;
        plan->index_limit_bytes = qwjpeg_stream_index_limit_bytes();
        plan->index_bytes = qwjpeg_stream_session_index_bytes(session->jpeg);
        plan->output_bytes = out_bytes;
        plan->cold_rows_scanned = jp.rows_scanned_estimate;
        plan->warm_rows_scanned = jp.rows_scanned_estimate;
        return QW_STATUS_OK;
    }
    /* With a session, use the package's zero-read session plan computed from
     * the cached header (no host read_at calls, no allocation).  Without a
     * session, fall back to the non-allocating header probe (which reads only
     * the JPEG header up to SOS). */
    if (session != NULL && session->jpeg != NULL) {
        memset(&jo, 0, sizeof(jo));
        jo.struct_size = sizeof(jo);
    } else {
        imgs_jpeg_options(&jo, reader, 1);
    }
    jo.x = request->x;
    jo.y = request->y;
    jo.width = request->width;
    jo.height = request->height;
    jo.out_width = request->out_width;
    jo.out_height = request->out_height;
    jo.sampling = request->sampling;
    jo.scale_num = request->scale_num;
    jo.scale_den = request->scale_den;
    jo.scale_origin_x = request->scale_origin_x;
    jo.scale_origin_y = request->scale_origin_y;
    if (session != NULL && session->jpeg != NULL) {
        st = qwjpeg_stream_session_plan(session->jpeg, &jo, &jp);
    } else {
        st = qwjpeg_stream_probe(&jo, &jp);
    }
    if (st != QW_STATUS_OK) {
        return st;
    }
    out_w = jp.out_width != 0u ? jp.out_width
                               : (request->out_width != 0u ? request->out_width
                                                           : request->width);
    out_h = jp.out_height != 0u ? jp.out_height
                                : (request->out_height != 0u
                                       ? request->out_height
                                       : request->height);
    if (out_w == 0u || out_h == 0u ||
        (uint64_t)out_h > UINT64_MAX / ((uint64_t)out_w * 4u)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    out_bytes = (uint64_t)out_w * out_h * 4u;
    if (out_bytes > (uint64_t)SIZE_MAX) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    plan->source_width = jp.width;
    plan->source_height = jp.height;
    plan->x = request->x;
    plan->y = request->y;
    plan->width = request->width;
    plan->height = request->height;
    plan->out_width = out_w;
    plan->out_height = out_h;
    plan->orientation_applied = 0u;
    plan->colour_policy = 0u;
    imgs_fill_fallback_cost(plan, jp.width, jp.height,
                            jp.components != 0u ? jp.components : 3u, 8u,
                            reader->size);
    if (session != NULL &&
        (session->info.orientation >= 2u ||
         session->info.orientation_applied != 0u)) {
        plan->supported = 0u;
        plan->path = 0u;
        plan->fallback = QWIMAGE_STREAM_FALLBACK_ORIENTATION;
        return QW_STATUS_OK;
    }
    if (!jp.supported) {
        plan->supported = 0u;
        plan->path = 0u;
        plan->fallback = imgs_jpeg_fallback(jp.fallback);
        return QW_STATUS_OK;
    }
    if (jp.working_bytes == 0u) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    plan->supported = 1u;
    plan->path = QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN;
    plan->fallback = QWIMAGE_STREAM_FALLBACK_NONE;
    plan->working_bytes = jp.working_bytes;
    plan->session_bytes = qwjpeg_stream_session_fixed_bytes() +
                          IMGS_SESSION_OVERHEAD;
    plan->index_limit_bytes = qwjpeg_stream_index_limit_bytes();
    plan->index_bytes = (session != NULL && session->jpeg != NULL)
                            ? qwjpeg_stream_session_index_bytes(session->jpeg)
                            : 0u;
    plan->output_bytes = out_bytes;
    plan->cold_rows_scanned = jp.rows_scanned_estimate;
    plan->warm_rows_scanned = jp.rows_scanned_estimate;
    return QW_STATUS_OK;
}

#endif /* QWIMAGE_ENABLE_FORMAT_JPG */

static void imgs_fill_fallback_cost(QwImagePixelsStreamPlan *plan,
                                    uint32_t width, uint32_t height,
                                    uint32_t channels, uint32_t bit_depth,
                                    uint64_t input_bytes)
{
    uint64_t native;
    uint64_t output = (uint64_t)width * height * 4u;
    uint64_t bytes_per_sample = bit_depth > 8u ? 2u : 1u;
    if (channels == 0u) channels = 4u;
    native = (uint64_t)width * height * channels * bytes_per_sample;
    plan->fallback_input_bytes = input_bytes;
    plan->fallback_native_bytes = native;
    plan->fallback_output_bytes = output;
    plan->fallback_peak_bytes = input_bytes + native + output;
}

#if QWIMAGE_ENABLE_FORMAT_PNG
static uint64_t imgs_png_pass_rows(uint32_t width, uint32_t height)
{
    static const uint32_t start_x[7] = {0u, 4u, 0u, 2u, 0u, 1u, 0u};
    static const uint32_t start_y[7] = {0u, 0u, 4u, 0u, 2u, 0u, 1u};
    static const uint32_t step_x[7] = {8u, 8u, 4u, 4u, 2u, 2u, 1u};
    static const uint32_t step_y[7] = {8u, 8u, 8u, 4u, 4u, 2u, 2u};
    uint64_t rows = 0u;
    unsigned pass;
    for (pass = 0u; pass < 7u; ++pass) {
        uint64_t pw = width > start_x[pass]
                          ? ((uint64_t)width - start_x[pass] +
                             step_x[pass] - 1u) /
                                step_x[pass]
                          : 0u;
        uint64_t ph = height > start_y[pass]
                          ? ((uint64_t)height - start_y[pass] +
                             step_y[pass] - 1u) /
                                step_y[pass]
                          : 0u;
        if (pw != 0u && ph != 0u) {
            rows += ph;
        }
    }
    return rows;
}

static QwStatus imgs_png_plan(QwImagePixelsReader *reader,
                              QwImagePixelsStreamSession *session,
                              const QwPngStreamProbe *probe,
                              const QwImagePixelsInfo *info,
                              const QwImagePixelsStreamRequest *request,
                              QwImagePixelsStreamPlan *plan)
{
    uint32_t out_w, out_h;
    uint32_t texel_channels = probe->channels;
    int streamable = 1;
    uint32_t fallback = QWIMAGE_STREAM_FALLBACK_NONE;

    if (request->sampling == 2u &&
        (request->x != 0u || request->y != 0u)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (request->x >= probe->width || request->y >= probe->height ||
        request->width > probe->width - request->x ||
        request->height > probe->height - request->y) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    out_w = request->out_width != 0u ? request->out_width : request->width;
    out_h = request->out_height != 0u ? request->out_height : request->height;
    if (out_w == 0u || out_h == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    plan->source_width = probe->width;
    plan->source_height = probe->height;
    plan->x = request->x;
    plan->y = request->y;
    plan->width = request->width;
    plan->height = request->height;
    plan->out_width = out_w;
    plan->out_height = out_h;
    plan->orientation_applied = 0u;
    plan->colour_policy = 0u;
    imgs_fill_fallback_cost(plan, probe->width, probe->height,
                            texel_channels, probe->bit_depth, reader->size);

    /* A session without a PNG stream handle means the linked PNG package
     * refused it (for example an older PNG package on an interlaced source,
     * or an animated APNG source).  Report that explicit fallback rather than
     * claiming a native path this session cannot execute. */
    if (session != NULL && session->png == NULL) {
        plan->supported = 0u;
        plan->path = 0u;
        plan->fallback = session->png_fallback != 0u
                             ? session->png_fallback
                             : (probe->animated
                                    ? QWIMAGE_STREAM_FALLBACK_FRAME_KIND
                                    : QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE);
        return QW_STATUS_OK;
    }
    if (probe->animated) {
        streamable = 0;
        fallback = QWIMAGE_STREAM_FALLBACK_FRAME_KIND;
    } else if (info != NULL) {
        if (info->frame_count != 1u ||
            info->sequence_kind != (uint8_t)QWIMAGE_SEQUENCE_SINGLE ||
            (request->frame_index != QWIMAGE_PIXELS_DEFAULT_FRAME &&
             request->frame_index != 0u)) {
            streamable = 0;
            fallback = QWIMAGE_STREAM_FALLBACK_FRAME_KIND;
        } else if (info->orientation >= 2u || info->orientation_applied != 0u) {
            streamable = 0;
            fallback = QWIMAGE_STREAM_FALLBACK_ORIENTATION;
        }
    }
    if (!streamable) {
        plan->supported = 0u;
        plan->fallback = fallback;
        plan->path = 0u;
        return QW_STATUS_OK;
    }
    if (request->sampling == 2u) {
        uint64_t sw = imgs_scaled_dim(probe->width, request->scale_num,
                                      request->scale_den);
        uint64_t sh = imgs_scaled_dim(probe->height, request->scale_num,
                                      request->scale_den);
        if (sw > UINT32_MAX || sh > UINT32_MAX ||
            request->scale_origin_x > INT64_MAX - (int64_t)out_w ||
            request->scale_origin_y > INT64_MAX - (int64_t)out_h ||
            request->scale_origin_x < INT64_MIN + (int64_t)out_w ||
            request->scale_origin_y < INT64_MIN + (int64_t)out_h) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
    }
    plan->supported = 1u;
    plan->path = QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN;
    plan->fallback = QWIMAGE_STREAM_FALLBACK_NONE;
    plan->working_bytes = probe->working_bytes;
    plan->session_bytes = qwpng_stream_session_fixed_bytes() +
                          IMGS_SESSION_OVERHEAD;
    plan->index_limit_bytes = qwpng_stream_index_limit_bytes();
    plan->index_bytes = (session != NULL && session->png != NULL)
                            ? qwpng_stream_session_index_bytes(session->png)
                            : 0u;
    plan->output_bytes = (uint64_t)out_w * out_h * 4u;
    plan->cold_rows_scanned =
        probe->interlace != 0u
            ? imgs_png_pass_rows(probe->width, probe->height)
            : (request->sampling == 2u
                   ? probe->height
                   : (uint64_t)request->y + request->height);
    plan->warm_rows_scanned = plan->cold_rows_scanned;
    if (session != NULL && session->png != NULL) {
        QwPngStreamOptions popts;
        uint64_t cold = 0u, warm = 0u;
        imgs_png_options(&popts, reader, 1);
        popts.x = request->x;
        popts.y = request->y;
        popts.width = request->width;
        popts.height = request->height;
        popts.out_width = out_w;
        popts.out_height = out_h;
        popts.sampling = request->sampling == 2u ? 2u : 1u;
        popts.scale_num = request->scale_num;
        popts.scale_den = request->scale_den;
        popts.scale_origin_x = request->scale_origin_x;
        popts.scale_origin_y = request->scale_origin_y;
        if (qwpng_stream_session_plan(session->png, &popts, &cold, &warm) ==
            QW_STATUS_OK) {
            plan->cold_rows_scanned = cold;
            plan->warm_rows_scanned = warm;
        }
    }
    return QW_STATUS_OK;
}

#endif /* QWIMAGE_ENABLE_FORMAT_PNG */

/* ----------------------------------------------------- PNG decode path ---- */

static QwStatus imgs_map_status(QwStatus st, uint32_t *fallback,
                                const QwImagePixelsStreamRequest *request,
                                uint64_t working, uint64_t output)
{
    if (st == QW_STATUS_ERR_UNSUPPORTED) {
        /* Static Adam7 PNG is a native stream path now; an unsupported decode
         * layout here is a non-native format/layout fallback, not interlace. */
        *fallback = QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE;
    } else if (st == QW_STATUS_ERR_RESOURCE_LIMIT) {
        if (request->max_output_bytes != 0u &&
            output > request->max_output_bytes) {
            *fallback = QWIMAGE_STREAM_FALLBACK_BUDGET_OUTPUT;
        } else {
            *fallback = QWIMAGE_STREAM_FALLBACK_BUDGET_WORKING;
        }
    }
    (void)working;
    return st;
}

static QwStatus imgs_finish_stream(QwImagePixelsReader *reader,
                                   uint64_t base_req, uint64_t base_read,
                                   const QwImagePixelsStreamInfo *src,
                                   QwImagePixelsStreamInfo *out_info,
                                   QwImagePixelsStats *out_stats)
{
    uint64_t req = reader->bytes_requested - base_req;
    uint64_t read = reader->bytes_read - base_read;
    if (out_info != NULL) {
        uint64_t keep = src->working_bytes;
        *out_info = *src;
        out_info->struct_size = sizeof(*out_info);
        out_info->bytes_requested = req;
        out_info->bytes_read = read;
        out_info->working_bytes = keep;
    }
    if (out_stats != NULL) {
        imgs_stats_reset(out_stats);
        out_stats->flags = QWIMAGE_PIXELS_STATS_INPUT_EXACT |
                           QWIMAGE_PIXELS_STATS_NATIVE_STREAM |
                           QWIMAGE_PIXELS_STATS_SCRATCH_EXACT;
        out_stats->input_bytes_total = reader->size;
        out_stats->input_bytes_requested = req;
        out_stats->input_bytes_read = read;
        out_stats->output_pixels = src->out_width != 0u
                                       ? (uint64_t)src->out_width * src->out_height
                                       : 0u;
        out_stats->output_bytes = src->output_bytes;
        out_stats->decoded_pixels = src->source_pixels_scanned;
        out_stats->decoded_bytes = 0u;
        out_stats->composed_frames = 0u;
        out_stats->decode_calls = 1u;
        out_stats->peak_scratch_bytes = src->working_bytes;
    }
    return QW_STATUS_OK;
}

#include "image_stream_decode.inc"
