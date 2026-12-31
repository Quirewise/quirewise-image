/*
 * M6 read-only pixel helpers: whole-image resampling, EXIF orientation and the
 * thumbnail entry point.  All functions are pure pixel operations on top of
 * the existing decoders and the private Quirewise Pixel adapter; no metadata
 * or colour management is claimed beyond what is documented in pixels.h.
 */

#include "quirewise/image/pixels.h"

#include "image_internal.h"
#include "image_format_stubs.h"
#include "image_pixel_adapter.h"


#include <math.h>
#include <stdlib.h>
#include <string.h>

static int browse_channels(int format)
{
    switch (format) {
    case QWIMAGE_PIXEL_GRAY8: return 1;
    case QWIMAGE_PIXEL_RGB24: return 3;
    case QWIMAGE_PIXEL_RGBA32: return 4;
    default: return 0;
    }
}

static uint8_t browse_luma(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint8_t)((77u * (unsigned)r + 150u * (unsigned)g +
                      29u * (unsigned)b + 128u) >> 8);
}

/* ------------------------------------------------------------- resample --- */

void qwimage_pixels_resample_options_init(QwImagePixelsResampleOptions *options)
{
    if (!options) return;
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

static void nearest_pixel(uint8_t *dst, const uint8_t *src, int sformat,
                          int dformat)
{
    switch (sformat) {
    case QWIMAGE_PIXEL_GRAY8:
        if (dformat == QWIMAGE_PIXEL_GRAY8) {
            dst[0] = src[0];
        } else if (dformat == QWIMAGE_PIXEL_RGB24) {
            dst[0] = dst[1] = dst[2] = src[0];
        } else {
            dst[0] = dst[1] = dst[2] = src[0];
            dst[3] = 255u;
        }
        break;
    case QWIMAGE_PIXEL_RGB24:
        if (dformat == QWIMAGE_PIXEL_GRAY8) {
            dst[0] = browse_luma(src[0], src[1], src[2]);
        } else if (dformat == QWIMAGE_PIXEL_RGB24) {
            memcpy(dst, src, 3u);
        } else {
            memcpy(dst, src, 3u);
            dst[3] = 255u;
        }
        break;
    default: /* RGBA32: destination must be RGBA32 (checked by caller). */
        memcpy(dst, src, 4u);
        break;
    }
}

QwStatus qwimage_pixels_resample(const QwImagePixels *src, uint32_t width,
                                 uint32_t height, QwImagePixelFormat format,
                                 const QwImagePixelsResampleOptions *options,
                                 QwImagePixels *out)
{
    size_t s_ch, d_ch, dst_size;
    int mode = QWIMAGE_SAMPLE_NEAREST;
    int edge = QWIMAGE_EDGE_CLAMP;
    int sformat, dformat;
    size_t max_pixels = QWIMAGE_PIXELS_MAX_DECODED_PIXELS;
    size_t max_bytes;
    QwImagePixelsCancelFn cancel = NULL;
    void *cancel_context = NULL;

    if (out) memset(out, 0, sizeof(*out));
    if (!src || !out) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (!qwimage_pixel_adapter_validate(src))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    d_ch = (size_t)browse_channels((int)format);
    if (d_ch == 0u || width == 0u || height == 0u)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    s_ch = (size_t)browse_channels((int)src->format);
    if (options) {
        if (options->struct_size != 0u &&
            options->struct_size != sizeof(*options))
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        if (options->mode != 0) {
            mode = options->mode;
            if (mode != QWIMAGE_SAMPLE_NEAREST &&
                mode != QWIMAGE_SAMPLE_BILINEAR &&
                mode != QWIMAGE_SAMPLE_AREA)
                return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        if (options->edge != 0) {
            edge = options->edge;
            if (edge != QWIMAGE_EDGE_CLAMP &&
                edge != QWIMAGE_EDGE_TRANSPARENT)
                return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        if (options->max_pixels) max_pixels = options->max_pixels;
        cancel = options->cancel;
        cancel_context = options->cancel_context;
    }
    if (options && options->max_bytes) {
        max_bytes = options->max_bytes;
    } else if (max_pixels <= SIZE_MAX / 4u) {
        max_bytes = max_pixels * 4u;
    } else {
        max_bytes = SIZE_MAX;
    }
    if ((uint64_t)width * (uint64_t)height > (uint64_t)max_pixels)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    if ((uint64_t)width * (uint64_t)height > SIZE_MAX / d_ch)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    dst_size = (size_t)width * (size_t)height * d_ch;
    if (dst_size > max_bytes) return QW_STATUS_ERR_RESOURCE_LIMIT;
    if (src->format == QWIMAGE_PIXEL_RGBA32 &&
        format != QWIMAGE_PIXEL_RGBA32)
        return QW_STATUS_ERR_UNSUPPORTED;
    if (cancel && cancel(cancel_context)) return QW_STATUS_ERR_CANCELLED;

    sformat = (int)src->format;
    dformat = (int)format;
    if (mode == QWIMAGE_SAMPLE_NEAREST) {
        uint8_t *dst = (uint8_t *)malloc(dst_size ? dst_size : 1u);
        uint32_t dy;
        if (!dst) return QW_STATUS_ERR_OUT_OF_MEMORY;
        for (dy = 0u; dy < height; ++dy) {
            uint64_t sy64 = ((uint64_t)(2u * dy + 1u) * src->height) /
                            ((uint64_t)2u * height);
            uint32_t sy = (uint32_t)(sy64 >= src->height ? src->height - 1u
                                                         : sy64);
            const uint8_t *srow = src->pixels + (size_t)sy * src->stride;
            uint8_t *drow = dst + (size_t)dy * (size_t)width * d_ch;
            uint32_t dx;
            if (cancel && cancel(cancel_context)) {
                free(dst);
                return QW_STATUS_ERR_CANCELLED;
            }
            for (dx = 0u; dx < width; ++dx) {
                uint64_t sx64 = ((uint64_t)(2u * dx + 1u) * src->width) /
                                ((uint64_t)2u * width);
                uint32_t sx = (uint32_t)(sx64 >= src->width ? src->width - 1u
                                                             : sx64);
                nearest_pixel(drow + (size_t)dx * d_ch,
                              srow + (size_t)sx * s_ch, sformat, dformat);
            }
        }
        out->pixels = dst;
        out->size = dst_size;
        out->stride = (size_t)width * d_ch;
        out->width = width;
        out->height = height;
        out->format = format;
        return QW_STATUS_OK;
    } else {
        QwImagePixelAffine affine;
        QwImagePixelSamplingOptions sopts;
        QwStatus st;
        memset(&affine, 0, sizeof(affine));
        affine.m00 = (double)src->width / (double)width;
        affine.m02 = 0.5 * affine.m00;
        affine.m11 = (double)src->height / (double)height;
        affine.m12 = 0.5 * affine.m11;
        memset(&sopts, 0, sizeof(sopts));
        sopts.struct_size = sizeof(sopts);
        sopts.policy = mode == QWIMAGE_SAMPLE_BILINEAR
                           ? QWIMAGE_PIXEL_SAMPLING_BILINEAR
                           : QWIMAGE_PIXEL_SAMPLING_EQUIVALENT;
        sopts.edge = edge == QWIMAGE_EDGE_TRANSPARENT
                         ? QWIMAGE_PIXEL_EDGE_TRANSPARENT
                         : QWIMAGE_PIXEL_EDGE_CLAMP;
        sopts.max_pixels = max_pixels;
        sopts.max_bytes = max_bytes;
        sopts.cancel = cancel;
        sopts.cancel_context = cancel_context;
        st = qwimage_pixel_adapter_sample(src, &affine, width, height, format,
                                          &sopts, out);
        return st;
    }
}

/* ------------------------------------------------------------ orientation --- */

QwStatus qwimage_pixels_apply_orientation(QwImagePixels *image,
                                          uint32_t exif_orientation)
{
    uint32_t w, h, dw, dh, x, y;
    size_t ch, new_stride, new_size;
    uint8_t *dst;
    uint32_t q = exif_orientation;

    if (!image || !image->pixels) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (!qwimage_pixel_adapter_validate(image))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (q == 0u || q == 1u) return QW_STATUS_OK;
    if (q > 8u) return QW_STATUS_ERR_INVALID_ARGUMENT;
    w = image->width;
    h = image->height;
    ch = (size_t)browse_channels((int)image->format);
    if (ch == 0u) return QW_STATUS_ERR_INVALID_ARGUMENT;
    dw = q >= 5u ? h : w;
    dh = q >= 5u ? w : h;
    new_stride = (size_t)dw * ch;
    new_size = new_stride * (size_t)dh;
    dst = (uint8_t *)malloc(new_size ? new_size : 1u);
    if (!dst) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (y = 0u; y < dh; ++y) {
        for (x = 0u; x < dw; ++x) {
            uint32_t sx, sy;
            switch (q) {
            case 2u: sx = w - 1u - x; sy = y; break;
            case 3u: sx = w - 1u - x; sy = h - 1u - y; break;
            case 4u: sx = x; sy = h - 1u - y; break;
            case 5u: sx = y; sy = x; break;
            case 6u: sx = y; sy = h - 1u - x; break;
            case 7u: sx = w - 1u - y; sy = h - 1u - x; break;
            case 8u: sx = w - 1u - y; sy = x; break;
            default: sx = x; sy = y; break;
            }
            memcpy(dst + (size_t)y * new_stride + (size_t)x * ch,
                   image->pixels + (size_t)sy * image->stride + (size_t)sx * ch,
                   ch);
        }
    }
    free(image->pixels);
    image->pixels = dst;
    image->size = new_size;
    image->stride = new_stride;
    image->width = dw;
    image->height = dh;
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------- thumbnail --- */

static void thumb_fill_info(QwImagePixelsThumbnailInfo *info, uint32_t source,
                            uint32_t width, uint32_t height,
                            uint32_t source_width, uint32_t source_height,
                            uint32_t orientation_applied)
{
    if (!info) return;
    memset(info, 0, sizeof(*info));
    info->struct_size = sizeof(*info);
    info->source = source;
    info->width = width;
    info->height = height;
    info->source_width = source_width;
    info->source_height = source_height;
    info->orientation_applied = orientation_applied;
    info->colour_policy = 0u;
}

static void thumb_fill_stats(QwImagePixelsStats *stats, size_t input_size,
                             uint64_t decoded_pixels, uint64_t decoded_bytes,
                             const QwImagePixels *out, uint64_t composed_frames)
{
    if (!stats) return;
    memset(stats, 0, sizeof(*stats));
    stats->struct_size = sizeof(*stats);
    stats->flags = QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN;
    stats->input_bytes_total = (uint64_t)input_size;
    stats->input_bytes_requested = (uint64_t)input_size;
    stats->input_bytes_read = (uint64_t)input_size;
    stats->output_pixels = (uint64_t)out->width * (uint64_t)out->height;
    stats->output_bytes = (uint64_t)out->size;
    stats->decoded_pixels = decoded_pixels;
    stats->decoded_bytes = decoded_bytes;
    stats->composed_frames = composed_frames;
    stats->decode_calls = 1u;
    stats->peak_scratch_bytes = UINT64_MAX;
}

QwStatus qwimage_pixels_decode_thumbnail_stats(
    const void *data, size_t size, const QwImagePixelsThumbnailOptions *options,
    QwImagePixels *out_image, QwImagePixelsThumbnailInfo *out_info,
    QwImagePixelsStats *out_stats)
{
    QwImagePixelsInfo info;
    QwImagePixels img;
    QwStatus st;
    QwImagePixelsDecodeOptions decopts;
    QwImagePixelsResampleOptions ropts;
    uint32_t sampling, orientation_policy;
    int auto_orientation;
    uint32_t dw, dh, dst_w, dst_h, applied = 0u;
    uint64_t decoded_pixels = 0u, decoded_bytes = 0u, composed = 0u;
    size_t box_w, box_h;
    double f;

    if (out_image) memset(out_image, 0, sizeof(*out_image));
    if (out_info) thumb_fill_info(out_info, 0u, 0u, 0u, 0u, 0u, 0u);
    if (out_stats) memset(out_stats, 0, sizeof(*out_stats));
    if (!out_image || !options) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (options->struct_size != 0u &&
        options->struct_size != sizeof(*options))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (options->box_width == 0u || options->box_height == 0u)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    sampling = options->sampling ? options->sampling : QWIMAGE_SAMPLE_NEAREST;
    if (sampling != QWIMAGE_SAMPLE_NEAREST &&
        sampling != QWIMAGE_SAMPLE_BILINEAR &&
        sampling != QWIMAGE_SAMPLE_AREA)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    orientation_policy = options->orientation;
    if (orientation_policy != QWIMAGE_THUMBNAIL_ORIENTATION_AUTO &&
        orientation_policy != QWIMAGE_THUMBNAIL_ORIENTATION_RAW)
        return QW_STATUS_ERR_INVALID_ARGUMENT;

    st = qwimage_pixels_info(data, size, &info);
    if (st != QW_STATUS_OK) return st;
    if (info.detect == QWIMAGE_DETECT_UNKNOWN ||
        info.detect == QWIMAGE_DETECT_KNOWN_UNSUPPORTED)
        return QW_STATUS_ERR_UNSUPPORTED;
    if (info.detect != QWIMAGE_DETECT_SUPPORTED)
        return QW_STATUS_ERR_FORMAT;
    if (options->frame_index != QWIMAGE_PIXELS_DEFAULT_FRAME &&
        (uint64_t)options->frame_index >= info.frame_count)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (options->cancel && options->cancel(options->cancel_context))
        return QW_STATUS_ERR_CANCELLED;

    memset(&img, 0, sizeof(img));
    qwimage_pixels_decode_options_init(&decopts);
    decopts.max_decoded_bytes = options->max_decoded_bytes;
    /* M7 browse fallback: a caller that sets a decoded-byte budget (for
     * example the view's total native budget) must not be capped by the M6
     * edit-oriented max_pixels default.  Express the byte budget as a pixel
     * cap (4 bytes per RGBA pixel, the conservative case).  Explicit
     * max_decoded_bytes=0 keeps the historical default. */
    if (options->max_decoded_bytes != 0u) {
        uint64_t cap = (uint64_t)options->max_decoded_bytes / 4u;
        if (cap == 0u) cap = 1u;
        decopts.max_pixels = cap > (uint64_t)SIZE_MAX ? SIZE_MAX
                                                      : (size_t)cap;
    }
    decopts.cancel = options->cancel;
    decopts.cancel_context = options->cancel_context;
    if (options->frame_index == QWIMAGE_PIXELS_DEFAULT_FRAME) {
        st = qwimage_pixels_decode_ex(data, size, &img, &decopts);
    } else {
        st = qwimage_pixels_decode_frame_ex(data, size, options->frame_index,
                                            &img, &decopts);
    }
    if (st != QW_STATUS_OK) return st;
    decoded_pixels = (uint64_t)img.width * (uint64_t)img.height;
    decoded_bytes = (uint64_t)img.size;
    composed = qwimage_decode_accounting_composed_count();

    auto_orientation =
        orientation_policy == QWIMAGE_THUMBNAIL_ORIENTATION_AUTO;
    if (auto_orientation && info.orientation >= 2u &&
        !info.orientation_applied) {
        st = qwimage_pixels_apply_orientation(&img, info.orientation);
        if (st != QW_STATUS_OK) {
            qwimage_pixels_release(&img);
            return st;
        }
    }
    if (auto_orientation && info.orientation != 0u)
        applied = info.orientation;
    dw = img.width;
    dh = img.height;

    box_w = options->box_width;
    box_h = options->box_height;
    if ((size_t)dw <= box_w && (size_t)dh <= box_h) {
        dst_w = dw;
        dst_h = dh;
    } else {
        f = (double)box_w / (double)dw;
        if ((double)box_h / (double)dh < f) f = (double)box_h / (double)dh;
        dst_w = (uint32_t)floor((double)dw * f + 0.5);
        dst_h = (uint32_t)floor((double)dh * f + 0.5);
        if (dst_w == 0u) dst_w = 1u;
        if (dst_h == 0u) dst_h = 1u;
    }

    memset(&ropts, 0, sizeof(ropts));
    ropts.struct_size = sizeof(ropts);
    ropts.mode = (int32_t)sampling;
    ropts.edge = QWIMAGE_EDGE_CLAMP;
    ropts.max_pixels = options->max_pixels;
    ropts.max_bytes = options->max_bytes;
    ropts.cancel = options->cancel;
    ropts.cancel_context = options->cancel_context;
    st = qwimage_pixels_resample(&img, dst_w, dst_h, QWIMAGE_PIXEL_RGBA32,
                                 &ropts, out_image);
    if (st != QW_STATUS_OK) {
        qwimage_pixels_release(&img);
        return st;
    }
    qwimage_pixels_release(&img);
    thumb_fill_info(out_info, QWIMAGE_THUMBNAIL_FULL_DECODE_SAMPLED, dst_w,
                    dst_h, dw, dh, applied);
    thumb_fill_stats(out_stats, size, decoded_pixels, decoded_bytes, out_image,
                     composed);
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels_decode_thumbnail(
    const void *data, size_t size, const QwImagePixelsThumbnailOptions *options,
    QwImagePixels *out_image, QwImagePixelsThumbnailInfo *out_info)
{
    return qwimage_pixels_decode_thumbnail_stats(data, size, options,
                                                  out_image, out_info, NULL);
}

/* ---------------------------------------------------------------- region --- */

void qwimage_pixels_region_request_init(QwImagePixelsRegionRequest *request)
{
    if (!request) return;
    memset(request, 0, sizeof(*request));
    request->struct_size = sizeof(*request);
    request->orientation = QWIMAGE_ORIENTATION_POLICY_RAW;
}

static void region_reset_stats(QwImagePixelsStats *stats)
{
    if (!stats) return;
    memset(stats, 0, sizeof(*stats));
    stats->struct_size = sizeof(*stats);
    stats->flags = QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN;
    stats->peak_scratch_bytes = UINT64_MAX;
}

static void region_reset_info(QwImagePixelsRegionInfo *info)
{
    if (!info) return;
    memset(info, 0, sizeof(*info));
    info->struct_size = sizeof(*info);
}

static void region_set_input_stats(QwImagePixelsStats *stats, size_t size)
{
    if (!stats) return;
    stats->input_bytes_total = (uint64_t)size;
    stats->input_bytes_requested = (uint64_t)size;
    stats->input_bytes_read = (uint64_t)size;
}

static QwStatus region_core(const uint8_t *data, size_t size,
                            const QwImagePixelsRegionRequest *request,
                            QwImagePixels *out_image,
                            QwImagePixelsRegionInfo *out_info,
                            QwImagePixelsStats *out_stats)
{
    QwImagePixelsInfo info;
    QwImagePixelsFrameInfo fi;
    QwStatus st;
    int is_default;
    uint32_t policy;
    uint32_t dim_w, dim_h, decoded_w = 0u, decoded_h = 0u;
    uint64_t pixels, out_pixels;
    size_t channels, decoded_est_bytes, out_bytes;
    QwImagePixels frame;
    uint32_t applied = 0u;
    int use_display;
    size_t decoded_bytes = 0u;
    uint64_t decoded_pixels = 0u;
    uint64_t composed_measured = 0u;
    size_t x, row;
    uint8_t *dst;
    size_t dst_stride;
    QwImagePixelsDecodeOptions decopts;

    if (!out_image || !request) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (request->struct_size != 0u &&
        request->struct_size != sizeof(*request))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (request->width == 0u || request->height == 0u)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    policy = request->orientation;
    if (policy != QWIMAGE_ORIENTATION_POLICY_RAW &&
        policy != QWIMAGE_ORIENTATION_POLICY_AUTO)
        return QW_STATUS_ERR_INVALID_ARGUMENT;

    st = qwimage_pixels_info(data, size, &info);
    if (st != QW_STATUS_OK) return st;
    if (info.detect == QWIMAGE_DETECT_UNKNOWN ||
        info.detect == QWIMAGE_DETECT_KNOWN_UNSUPPORTED)
        return QW_STATUS_ERR_UNSUPPORTED;
    if (info.detect != QWIMAGE_DETECT_SUPPORTED)
        return QW_STATUS_ERR_FORMAT;
    is_default = request->frame_index == QWIMAGE_PIXELS_DEFAULT_FRAME;
    if (!is_default && (uint64_t)request->frame_index >= info.frame_count)
        return QW_STATUS_ERR_INVALID_ARGUMENT;

    memset(&fi, 0, sizeof(fi));
    st = qwimage_pixels_frame_info(
        data, size,
        is_default ? (size_t)QWIMAGE_PIXELS_DEFAULT_FRAME
                   : (size_t)request->frame_index,
        &fi);
    if (st != QW_STATUS_OK) return st;

    use_display = policy == QWIMAGE_ORIENTATION_POLICY_AUTO ||
                  info.orientation_applied != 0u;
    if (use_display) {
        dim_w = fi.width;
        dim_h = fi.height;
    } else {
        dim_w = fi.stored_width;
        dim_h = fi.stored_height;
    }
    if (dim_w == 0u || dim_h == 0u) return QW_STATUS_ERR_UNSUPPORTED;

    /* strict rectangle: nonempty (already checked) and inside, no clipping */
    if (request->x >= dim_w || request->y >= dim_h ||
        request->width > dim_w - request->x ||
        request->height > dim_h - request->y)
        return QW_STATUS_ERR_INVALID_ARGUMENT;

    channels = (size_t)browse_channels((int)info.out_format);
    if (channels == 0u) channels = 4u;
    pixels = (uint64_t)dim_w * (uint64_t)dim_h;
    if (pixels > UINT64_MAX / (uint64_t)channels)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    decoded_est_bytes = (size_t)(pixels * (uint64_t)channels);
    out_pixels = (uint64_t)request->width * (uint64_t)request->height;
    if (out_pixels > (uint64_t)SIZE_MAX / 4u)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    out_bytes = (size_t)(out_pixels * 4u);

    /* Pre-flight: reject from header/frame info before any codec
     * allocation or decode call. */
    if ((request->max_dimension != 0u &&
         (dim_w > request->max_dimension || dim_h > request->max_dimension)) ||
        (request->max_pixels != 0u && pixels > (uint64_t)request->max_pixels) ||
        (request->max_decoded_bytes != 0u &&
         (uint64_t)decoded_est_bytes > (uint64_t)request->max_decoded_bytes) ||
        (request->max_output_bytes != 0u &&
         (uint64_t)out_bytes > (uint64_t)request->max_output_bytes))
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    if (request->cancel && request->cancel(request->cancel_context))
        return QW_STATUS_ERR_CANCELLED;

    memset(&frame, 0, sizeof(frame));
    qwimage_pixels_decode_options_init(&decopts);
    decopts.max_width = request->max_dimension;
    decopts.max_height = request->max_dimension;
    decopts.max_pixels = request->max_pixels;
    /* M7 browse fallback: derive a pixel cap from an explicit decoded-byte
     * budget when the caller did not set max_pixels, so large interlaced /
     * non-streamable samples are bounded by the session budget rather than
     * the M6 edit default. */
    if (request->max_pixels == 0u && request->max_decoded_bytes != 0u) {
        uint64_t cap = (uint64_t)request->max_decoded_bytes / 4u;
        if (cap == 0u) cap = 1u;
        decopts.max_pixels = cap > (uint64_t)SIZE_MAX ? SIZE_MAX
                                                      : (size_t)cap;
    }
    decopts.max_decoded_bytes = request->max_decoded_bytes;
    decopts.cancel = request->cancel;
    decopts.cancel_context = request->cancel_context;
    if (is_default) {
        st = qwimage_pixels_decode_ex(data, size, &frame, &decopts);
    } else {
        st = qwimage_pixels_decode_frame_ex(data, size, request->frame_index,
                                            &frame, &decopts);
    }
    if (st != QW_STATUS_OK) return st;
    composed_measured = qwimage_decode_accounting_composed_count();
    decoded_w = frame.width;
    decoded_h = frame.height;
    decoded_pixels = (uint64_t)decoded_w * (uint64_t)decoded_h;
    decoded_bytes = frame.size;

    if (policy == QWIMAGE_ORIENTATION_POLICY_AUTO && info.orientation >= 2u &&
        info.orientation_applied == 0u) {
        st = qwimage_pixels_apply_orientation(&frame, info.orientation);
        if (st != QW_STATUS_OK) {
            qwimage_pixels_release(&frame);
            return st;
        }
    }
    if (policy == QWIMAGE_ORIENTATION_POLICY_AUTO && info.orientation != 0u)
        applied = info.orientation;
    if (frame.width != dim_w || frame.height != dim_h) {
        qwimage_pixels_release(&frame);
        return QW_STATUS_ERR_INTERNAL;
    }

    dst = (uint8_t *)malloc(out_bytes ? out_bytes : 1u);
    if (!dst) {
        qwimage_pixels_release(&frame);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    dst_stride = (size_t)request->width * 4u;
    for (row = 0u; row < request->height; ++row) {
        const uint8_t *srow = frame.pixels +
                              (size_t)(request->y + (uint32_t)row) * frame.stride;
        uint8_t *drow = dst + row * dst_stride;
        if (request->cancel && request->cancel(request->cancel_context)) {
            free(dst);
            qwimage_pixels_release(&frame);
            return QW_STATUS_ERR_CANCELLED;
        }
        for (x = 0u; x < request->width; ++x) {
            uint32_t sx = request->x + (uint32_t)x;
            uint8_t *d = drow + x * 4u;
            if (frame.format == QWIMAGE_PIXEL_RGBA32) {
                memcpy(d, srow + (size_t)sx * 4u, 4u);
            } else if (frame.format == QWIMAGE_PIXEL_RGB24) {
                memcpy(d, srow + (size_t)sx * 3u, 3u);
                d[3] = 255u;
            } else {
                d[0] = d[1] = d[2] = srow[sx];
                d[3] = 255u;
            }
        }
    }
    qwimage_pixels_release(&frame);
    out_image->pixels = dst;
    out_image->size = out_bytes;
    out_image->stride = dst_stride;
    out_image->width = request->width;
    out_image->height = request->height;
    out_image->format = QWIMAGE_PIXEL_RGBA32;

    if (out_info) {
        region_reset_info(out_info);
        out_info->path = (uint32_t)QWIMAGE_REGION_PATH_FULL_DECODE_THEN_CROP;
        out_info->frame_index = request->frame_index;
        out_info->width = request->width;
        out_info->height = request->height;
        out_info->source_width = dim_w;
        out_info->source_height = dim_h;
        out_info->orientation_applied = applied;
        out_info->colour_policy = 0u;
    }
    if (out_stats) {
        out_stats->output_pixels = out_pixels;
        out_stats->output_bytes = (uint64_t)out_bytes;
        out_stats->decoded_pixels = decoded_pixels;
        out_stats->decoded_bytes = (uint64_t)decoded_bytes;
        out_stats->decode_calls = 1u;
        out_stats->composed_frames = composed_measured;
        out_stats->flags = QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN;
        out_stats->peak_scratch_bytes = UINT64_MAX;
        region_set_input_stats(out_stats, size);
    }
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels_decode_region_ex(
    const void *data, size_t size, const QwImagePixelsRegionRequest *request,
    QwImagePixels *out_image, QwImagePixelsRegionInfo *out_info,
    QwImagePixelsStats *out_stats)
{
    if (out_image) memset(out_image, 0, sizeof(*out_image));
    region_reset_info(out_info);
    region_reset_stats(out_stats);
    if (!out_image || !request) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out_stats) region_set_input_stats(out_stats, size);
    if (out_info) out_info->struct_size = sizeof(*out_info);
    return region_core((const uint8_t *)data, size, request, out_image,
                       out_info, out_stats);
}

QwStatus qwimage_pixels_decode_region(
    const void *data, size_t size, const QwImagePixelsRegionRequest *request,
    QwImagePixels *out_image, QwImagePixelsRegionInfo *out_info)
{
    return qwimage_pixels_decode_region_ex(data, size, request, out_image,
                                           out_info, NULL);
}

QwStatus qwimage_pixels_decode_region_from(
    QwImagePixelsReader *reader, const QwImagePixelsRegionRequest *request,
    QwImagePixels *out_image, QwImagePixelsRegionInfo *out_info,
    QwImagePixelsStats *out_stats)
{
    uint8_t *buf = NULL;
    size_t size = 0u;
    QwStatus st;
    uint64_t requested, read;

    if (out_image) memset(out_image, 0, sizeof(*out_image));
    region_reset_info(out_info);
    region_reset_stats(out_stats);
    if (!out_image || !request) return QW_STATUS_ERR_INVALID_ARGUMENT;
    st = qwimage_pixels_reader_read_all(reader, &buf, &size);
    if (st != QW_STATUS_OK) return st;
    requested = reader->bytes_requested;
    read = reader->bytes_read;
    st = region_core(buf, size, request, out_image, out_info, out_stats);
    if (out_stats) {
        out_stats->input_bytes_total = (uint64_t)size;
        out_stats->input_bytes_requested = requested;
        out_stats->input_bytes_read = read;
        out_stats->flags |= QWIMAGE_PIXELS_STATS_INPUT_EXACT;
    }
    free(buf);
    return st;
}

/* ---------------------------------------------------- streaming region --- */

void qwimage_pixels_stream_request_init(QwImagePixelsStreamRequest *request)
{
    if (!request) return;
    memset(request, 0, sizeof(*request));
    request->struct_size = sizeof(*request);
    request->frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;
    request->orientation = QWIMAGE_ORIENTATION_POLICY_RAW;
    request->sampling = QWIMAGE_SAMPLE_NEAREST;
}

/* Compatibility entry: stateless streaming decode.  It creates a short-lived
 * session (so a PNG call still parses the header and builds a local index),
 * decodes once and releases it.  Persistent callers should hold a
 * QwImagePixelsStreamSession so the checkpoint index is reused across calls;
 * see image_stream.c. */
QwStatus qwimage_pixels_decode_stream_from(
    QwImagePixelsReader *reader, const QwImagePixelsStreamRequest *request,
    QwImagePixels *out_image, QwImagePixelsStreamInfo *out_info,
    QwImagePixelsStats *out_stats)
{
    QwImagePixelsStreamSession *session = NULL;
    QwStatus st;

    if (out_image) memset(out_image, 0, sizeof(*out_image));
    if (out_info) {
        memset(out_info, 0, sizeof(*out_info));
        out_info->struct_size = sizeof(*out_info);
    }
    if (out_stats) {
        memset(out_stats, 0, sizeof(*out_stats));
        out_stats->struct_size = sizeof(*out_stats);
    }
    if (reader == NULL || request == NULL || out_image == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    st = qwimage_pixels_stream_session_create(reader, &session);
    if (st != QW_STATUS_OK) {
        return st;
    }
    st = qwimage_pixels_stream_session_decode(session, request, out_image,
                                              out_info, out_stats);
    qwimage_pixels_stream_session_release(session);
    return st;
}
