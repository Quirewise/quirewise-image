/*
 * M6 read-only description and locatable-input helpers.
 *
 * qwimage_pixels_info()/info_from() parse headers and container structure only:
 * no pixel buffer is allocated and no pixel codec runs.  The browse formats
 * are PNG/APNG, JPEG, GIF, WebP and TIFF; every other registered Image format
 * is reported as QWIMAGE_DETECT_KNOWN_UNSUPPORTED (its name is still returned).
 *
 * A positional QwImagePixelsReader is materialised once through its read_at
 * callback (counted in bytes_requested/bytes_read and bounded by reader->size)
 * and then parsed by the same buffer parser.  Short reads follow the contract
 * in pixels.h: in-range short -> IO error; short only at the declared EOF ->
 * a corrupt classification.  The buffer path never copies input.
 */

#include "quirewise/image/pixels.h"

#include "adapters.h"
#include "image_internal.h"
#include "image_format_stubs.h"
#include "image_registry.h"

#if QWIMAGE_ENABLE_FORMAT_JPG
#include "quirewise/jpeg/jpeg.h"
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
#include "quirewise/tiff/tiff.h"
#endif
#if QWIMAGE_ENABLE_FORMAT_WEBP
#include "quirewise/webp/webp.h"
#endif

#include <stdlib.h>
#include <string.h>

#define QWINFO_PNG_SIG  "\x89PNG\r\n\x1A\n"
#define QWINFO_IO_CHUNK ((uint64_t)1u << 20)
/* Small sources are read whole so existing corruption/EOF-short validation
 * is preserved exactly.  Larger sources are parsed positionally with a
 * bounded prefix (below); static PNG stops at the first IDAT. */
#define QWINFO_FULL_READ_LIMIT ((uint64_t)256u * 1024u)
#define QWINFO_TIFF_PREFIX_LIMIT ((uint64_t)1024u * 1024u)

static uint32_t info_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t info_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t info_be16(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8) | (uint32_t)p[1];
}

static uint32_t info_le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static void info_reset(QwImagePixelsInfo *info)
{
    memset(info, 0, sizeof(*info));
    info->struct_size = sizeof(*info);
}

/* ------------------------------------------------------------------ tag --- */

enum {
    INFO_TAG_NONE = 0,
    INFO_TAG_PNG,
    INFO_TAG_JPEG,
    INFO_TAG_GIF,
    INFO_TAG_WEBP,
    INFO_TAG_TIFF,
    INFO_TAG_BMP
};

static int info_prefix_tag(const uint8_t *d, size_t n)
{
#if QWIMAGE_ENABLE_FORMAT_PNG
    if (n >= 8u && memcmp(d, QWINFO_PNG_SIG, 8u) == 0) return INFO_TAG_PNG;
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    if (n >= 2u && d[0] == 0xffu && d[1] == 0xd8u) return INFO_TAG_JPEG;
#endif
#if QWIMAGE_ENABLE_FORMAT_GIF
    if (n >= 4u && memcmp(d, "GIF8", 4u) == 0) return INFO_TAG_GIF;
#endif
#if QWIMAGE_ENABLE_FORMAT_WEBP
    if (n >= 12u && memcmp(d, "RIFF", 4u) == 0 &&
        memcmp(d + 8u, "WEBP", 4u) == 0) return INFO_TAG_WEBP;
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    if (n >= 2u && d[0] == 'B' && d[1] == 'M') return INFO_TAG_BMP;
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (n >= 4u &&
        ((d[0] == 'I' && d[1] == 'I' && d[2] == 42u && d[3] == 0u) ||
         (d[0] == 'M' && d[1] == 'M' && d[2] == 0u && d[3] == 42u) ||
         (d[0] == 'I' && d[1] == 'I' && d[2] == 43u && d[3] == 0u) ||
         (d[0] == 'M' && d[1] == 'M' && d[2] == 0u && d[3] == 43u)))
        return INFO_TAG_TIFF;
#endif
    return INFO_TAG_NONE;
}

/* ---------------------------------------------------------------- PNG ----- */

#if QWIMAGE_ENABLE_FORMAT_PNG
static int png_bit_depth_valid(unsigned bit_depth, unsigned color_type)
{
    switch (color_type) {
    case 0u: return bit_depth == 1u || bit_depth == 2u || bit_depth == 4u ||
                    bit_depth == 8u || bit_depth == 16u;
    case 2u: case 4u: case 6u:
        return bit_depth == 8u || bit_depth == 16u;
    case 3u: return bit_depth == 1u || bit_depth == 2u || bit_depth == 4u ||
                    bit_depth == 8u;
    default: return 0;
    }
}

static void info_png(const uint8_t *d, size_t n, QwImagePixelsInfo *info)
{
    uint32_t width, height, actl_frames = 0u, actl_plays = 0u;
    unsigned bit_depth, color_type, interlace;
    int have_actl = 0, have_trns = 0, seen_idat = 0, seen_iend = 0;
    int fc_tl_count = 0, first_fctl_before_idat = 0, have_first_fctl = 0;
    size_t pos;
    int bad = 0;

    strcpy(info->format, "png");
    if (n < 33u || memcmp(d, QWINFO_PNG_SIG, 8u) != 0) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    if (info_be32(d + 8u) != 13u || memcmp(d + 12u, "IHDR", 4u) != 0) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    width = info_be32(d + 16u);
    height = info_be32(d + 20u);
    bit_depth = d[24];
    color_type = d[25];
    interlace = d[28];
    if (width == 0u || height == 0u || d[26] != 0u || d[27] != 0u ||
        interlace > 1u || !png_bit_depth_valid(bit_depth, color_type)) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    pos = 8u;
    while (pos + 12u <= n) {
        uint32_t len = info_be32(d + pos);
        const uint8_t *type = d + pos + 4u;
        const uint8_t *payload = d + pos + 8u;
        if ((size_t)len > n - pos - 12u) { bad = 1; break; }
        if (memcmp(type, "acTL", 4u) == 0) {
            if (have_actl || len < 8u) { bad = 1; break; }
            have_actl = 1;
            actl_frames = info_be32(payload);
            actl_plays = info_be32(payload + 4u);
        } else if (memcmp(type, "fcTL", 4u) == 0) {
            if (!have_first_fctl) {
                have_first_fctl = 1;
                first_fctl_before_idat = !seen_idat;
            }
            ++fc_tl_count;
        } else if (memcmp(type, "IDAT", 4u) == 0) {
            seen_idat = 1;
        } else if (memcmp(type, "tRNS", 4u) == 0) {
            have_trns = 1;
        } else if (memcmp(type, "IEND", 4u) == 0) {
            seen_iend = 1;
            break;
        }
        pos += 12u + (size_t)len;
    }
    if (!seen_iend || bad) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }

    info->detect = QWIMAGE_DETECT_SUPPORTED;
    info->width = width;
    info->height = height;
    info->display_width = width;
    info->display_height = height;
    info->bit_depth = (uint8_t)bit_depth;
    switch (color_type) {
    case 0u: info->channels = 1u; break;
    case 2u: info->channels = 3u; break;
    case 3u: info->channels = 1u; break;
    case 4u: info->channels = 2u; break;
    default: info->channels = 4u; break;
    }
    info->alpha = (color_type == 4u || color_type == 6u || have_trns)
                      ? (uint8_t)QWIMAGE_ALPHA_STRAIGHT
                      : (uint8_t)QWIMAGE_ALPHA_NONE;
    info->alpha_preserved = 1u;
    if (color_type == 0u) {
        info->out_format = have_trns ? (uint8_t)QWIMAGE_PIXEL_RGBA32
                                     : (uint8_t)QWIMAGE_PIXEL_GRAY8;
    } else if (color_type == 2u || color_type == 3u) {
        info->out_format = have_trns ? (uint8_t)QWIMAGE_PIXEL_RGBA32
                                     : (uint8_t)QWIMAGE_PIXEL_RGB24;
    } else {
        info->out_format = (uint8_t)QWIMAGE_PIXEL_RGBA32;
    }
    info->operations = QWIMAGE_PIXELS_OP_DECODE;

    if (have_actl && QWIMAGE_ENABLE_FORMAT_APNG) {
        /* An APNG whose acTL/fcTL frame count disagrees (or has no frames)
         * is malformed, never a silent one-page still. */
        if (actl_frames == 0u || (uint64_t)fc_tl_count != actl_frames) {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return;
        }
        strcpy(info->format, "apng");
        info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_ANIMATION;
        info->frame_count = actl_frames;
        info->animation_frame_count = actl_frames;
        info->has_loop = 1u;
        info->loop_count = actl_plays;
        info->has_cover = (uint8_t)(first_fctl_before_idat ? 0 : 1);
        info->default_role = first_fctl_before_idat
                                 ? (uint8_t)QWIMAGE_DEFAULT_ANIMATION_FRAME
                                 : (uint8_t)QWIMAGE_DEFAULT_COVER;
        info->operations |= QWIMAGE_PIXELS_OP_FRAME | QWIMAGE_PIXELS_OP_TIMING;
    } else {
        strcpy(info->format, "png");
        info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_SINGLE;
        info->default_role = (uint8_t)QWIMAGE_DEFAULT_ONLY;
        info->frame_count = 1u;
    }
}
#endif /* QWIMAGE_ENABLE_FORMAT_PNG */

/* --------------------------------------------------------------- JPEG ----- */

#if QWIMAGE_ENABLE_FORMAT_JPG
static int jpeg_is_sof(uint8_t marker)
{
    return marker >= 0xc0u && marker <= 0xcfu && marker != 0xc4u &&
           marker != 0xc8u && marker != 0xccu;
}

static uint32_t info_exif_orientation(const uint8_t *exif, size_t n)
{
    const uint8_t *t;
    size_t tn;
    int le;
    uint32_t ifd;
    uint32_t count, i;

    if (n < 14u || memcmp(exif, "Exif\0\0", 6u) != 0) return 0u;
    t = exif + 6u;
    tn = n - 6u;
    if (t[0] == 'I' && t[1] == 'I') le = 1;
    else if (t[0] == 'M' && t[1] == 'M') le = 0;
    else return 0u;
    if ((le ? info_le16(t + 2u) : info_be16(t + 2u)) != 42u) return 0u;
    ifd = le ? (uint32_t)t[4] | ((uint32_t)t[5] << 8) |
                   ((uint32_t)t[6] << 16) | ((uint32_t)t[7] << 24)
             : info_be32(t + 4u);
    if ((size_t)ifd > tn || tn - ifd < 2u) return 0u;
    count = le ? info_le16(t + ifd) : info_be16(t + ifd);
    for (i = 0u; i < count; ++i) {
        size_t e = (size_t)ifd + 2u + (size_t)i * 12u;
        uint32_t tag, type, cnt, value;
        if (e + 12u > tn) return 0u;
        tag = le ? info_le16(t + e) : info_be16(t + e);
        type = le ? info_le16(t + e + 2u) : info_be16(t + e + 2u);
        cnt = le ? (uint32_t)t[e + 4u] | ((uint32_t)t[e + 5u] << 8) |
                       ((uint32_t)t[e + 6u] << 16) | ((uint32_t)t[e + 7u] << 24)
                 : info_be32(t + e + 4u);
        if (tag != 0x0112u || cnt < 1u) continue;
        if (type == 3u) {
            value = le ? info_le16(t + e + 8u) : info_be16(t + e + 8u);
        } else if (type == 4u) {
            value = le ? (uint32_t)t[e + 8u] | ((uint32_t)t[e + 9u] << 8) |
                             ((uint32_t)t[e + 10u] << 16) |
                             ((uint32_t)t[e + 11u] << 24)
                       : info_be32(t + e + 8u);
        } else {
            continue;
        }
        return value >= 1u && value <= 8u ? value : 0u;
    }
    return 0u;
}

static void info_fill_jpeg(QwImagePixelsInfo *info, uint32_t width,
                           uint32_t height, uint32_t orientation,
                           unsigned precision, unsigned comps, int detect)
{
    info->detect = detect;
    info->width = width;
    info->height = height;
    info->orientation = orientation;
    info->orientation_applied = 0u;
    info->display_width = (orientation >= 5u && orientation <= 8u) ? height
                                                                   : width;
    info->display_height = (orientation >= 5u && orientation <= 8u) ? width
                                                                    : height;
    info->bit_depth = (uint8_t)precision;
    info->channels = (uint8_t)comps;
    info->out_format = comps == 1u ? (uint8_t)QWIMAGE_PIXEL_GRAY8
                                   : (uint8_t)QWIMAGE_PIXEL_RGB24;
    info->alpha = (uint8_t)QWIMAGE_ALPHA_NONE;
    info->alpha_preserved = 1u;
    info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_SINGLE;
    info->default_role = (uint8_t)QWIMAGE_DEFAULT_ONLY;
    info->frame_count = 1u;
    info->operations = QWIMAGE_PIXELS_OP_DECODE | QWIMAGE_PIXELS_OP_REDUCED_SCALE;
    if (orientation >= 2u) info->operations |= QWIMAGE_PIXELS_OP_ORIENTATION;
    if (detect == QWIMAGE_DETECT_KNOWN_UNSUPPORTED) info->operations = 0u;
}

static void info_jpeg(const uint8_t *d, size_t n, QwImagePixelsInfo *info)
{
    size_t pos = 2u;
    uint32_t width = 0u, height = 0u, orientation = 0u;
    unsigned precision = 0u, comps = 0u;
    int have_sof = 0, have_sos = 0, bad = 0;
    QwStatus parsed;
    uint32_t vw = 0u, vh = 0u;

    strcpy(info->format, "jpg");
    while (pos < n) {
        uint8_t marker;
        uint16_t len;
        const uint8_t *p;
        size_t plen;
        if (d[pos] != 0xffu) { bad = 1; break; }
        while (pos < n && d[pos] == 0xffu) ++pos;
        if (pos >= n) { bad = 1; break; }
        marker = d[pos++];
        if (marker == 0xd9u) break;                 /* EOI */
        if (marker == 0x00u) { bad = 1; break; }
        if (marker == 0xd8u || marker == 0x01u ||
            (marker >= 0xd0u && marker <= 0xd7u)) continue;
        if (pos + 2u > n) { bad = 1; break; }
        len = (uint16_t)info_be16(d + pos);
        if (len < 2u || (size_t)len > n - pos) { bad = 1; break; }
        p = d + pos + 2u;
        plen = (size_t)len - 2u;
        if (jpeg_is_sof(marker)) {
            if (plen >= 6u) {
                precision = p[0];
                height = info_be16(p + 1u);
                width = info_be16(p + 3u);
                comps = p[5];
                have_sof = 1;
            }
        } else if (marker == 0xe1u) {
            orientation = info_exif_orientation(p, plen);
        } else if (marker == 0xdau) {
            have_sos = 1;
            break;
        }
        pos += len;
    }
    if (bad || !have_sof || !have_sos || width == 0u || height == 0u ||
        comps == 0u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }

    parsed = qwjpeg_parse_dimensions(d, n, &vw, &vh);
    if (parsed == QW_STATUS_ERR_FORMAT) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    info_fill_jpeg(info, width, height, orientation, precision, comps,
                   parsed == QW_STATUS_ERR_UNSUPPORTED
                       ? QWIMAGE_DETECT_KNOWN_UNSUPPORTED
                       : QWIMAGE_DETECT_SUPPORTED);
}
#endif /* QWIMAGE_ENABLE_FORMAT_JPG */

/* ---------------------------------------------------------------- GIF ----- */

#if QWIMAGE_ENABLE_FORMAT_GIF
static void info_gif(const uint8_t *d, size_t n, QwImagePixelsInfo *info)
{
    uint32_t width, height, loop_count = 0u;
    size_t frames = 0u;
    int has_loop = 0, has_transparency = 0;
    int rc;

    if (n >= 4u && memcmp(d, "GIF8", 4u) == 0) strcpy(info->format, "gif");
    if (n < 13u ||
        !(memcmp(d, "GIF87a", 6u) == 0 || memcmp(d, "GIF89a", 6u) == 0)) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    width = info_le16(d + 6u);
    height = info_le16(d + 8u);
    if (width == 0u || height == 0u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    strcpy(info->format, "gif");
    if ((d[10] & 0x80u) != 0u) {
        size_t entries = (size_t)1u << ((d[10] & 0x07u) + 1u);
        if (13u + entries * 3u > n) {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return;
        }
    }
    rc = qwimage_gif_info(d, n, &frames, &loop_count, &has_loop,
                          &has_transparency);
    if (rc == QW_STATUS_ERR_FORMAT) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    if (rc != QW_STATUS_OK) {
        info->detect = QWIMAGE_DETECT_KNOWN_UNSUPPORTED;
        info->width = width;
        info->height = height;
        info->display_width = width;
        info->display_height = height;
        return;
    }
    info->detect = QWIMAGE_DETECT_SUPPORTED;
    info->width = width;
    info->height = height;
    info->display_width = width;
    info->display_height = height;
    info->bit_depth = 8u;
    info->channels = 1u;
    info->alpha = has_transparency ? (uint8_t)QWIMAGE_ALPHA_STRAIGHT
                                   : (uint8_t)QWIMAGE_ALPHA_NONE;
    /* GIF transparency is preserved as straight alpha: the decoder returns
     * RGBA32 when any composited pixel is non-opaque (RGB24 otherwise). */
    info->alpha_preserved = 1u;
    info->out_format = has_transparency ? (uint8_t)QWIMAGE_PIXEL_RGBA32
                                        : (uint8_t)QWIMAGE_PIXEL_RGB24;
    info->frame_count = frames;
    info->has_loop = (uint8_t)(has_loop ? 1 : 0);
    info->loop_count = loop_count;
    if (frames > 1u) {
        info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_ANIMATION;
        info->animation_frame_count = frames;
        info->default_role = (uint8_t)QWIMAGE_DEFAULT_ANIMATION_FRAME;
        info->operations = QWIMAGE_PIXELS_OP_DECODE | QWIMAGE_PIXELS_OP_FRAME |
                           QWIMAGE_PIXELS_OP_TIMING;
    } else {
        info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_SINGLE;
        info->default_role = (uint8_t)QWIMAGE_DEFAULT_ONLY;
        info->operations = QWIMAGE_PIXELS_OP_DECODE;
    }
}
#endif /* QWIMAGE_ENABLE_FORMAT_GIF */

/* --------------------------------------------------------------- WebP ----- */

#if QWIMAGE_ENABLE_FORMAT_WEBP
static void info_webp(const uint8_t *d, size_t n, QwImagePixelsInfo *info)
{
    QwWebPInfo wi;
    QwWebPStatus st;
    strcpy(info->format, "webp");
    memset(&wi, 0, sizeof(wi));
    st = qwwebp_parse(d, n, &wi);
    if (st == QW_WEBP_ERR_FORMAT) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    if (st == QW_WEBP_ERR_RESOURCE_LIMIT) {
        info->detect = QWIMAGE_DETECT_KNOWN_UNSUPPORTED;
        strcpy(info->format, "webp");
        /* Dimensions/frame counts are not available from a failed parse. */
        return;
    }
    if (st != QW_WEBP_OK) {
        info->detect = QWIMAGE_DETECT_KNOWN_UNSUPPORTED;
        strcpy(info->format, "webp");
        return;
    }
    strcpy(info->format, "webp");
    info->detect = QWIMAGE_DETECT_SUPPORTED;
    info->width = wi.width;
    info->height = wi.height;
    info->display_width = wi.width;
    info->display_height = wi.height;
    info->bit_depth = 8u;
    info->channels = wi.has_alpha ? 4u : 3u;
    info->out_format = wi.has_alpha ? (uint8_t)QWIMAGE_PIXEL_RGBA32
                                    : (uint8_t)QWIMAGE_PIXEL_RGB24;
    info->alpha = wi.has_alpha ? (uint8_t)QWIMAGE_ALPHA_STRAIGHT
                               : (uint8_t)QWIMAGE_ALPHA_NONE;
    info->alpha_preserved = 1u;
    info->frame_count = wi.frame_count ? wi.frame_count : 1u;
    info->loop_count = wi.loop_count;
    info->has_loop = (uint8_t)(wi.has_animation ? 1 : 0);
    if (wi.has_animation) {
        info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_ANIMATION;
        info->animation_frame_count = info->frame_count;
        info->default_role = (uint8_t)QWIMAGE_DEFAULT_ANIMATION_FRAME;
        info->operations = QWIMAGE_PIXELS_OP_DECODE | QWIMAGE_PIXELS_OP_FRAME |
                           QWIMAGE_PIXELS_OP_TIMING;
    } else {
        info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_SINGLE;
        info->default_role = (uint8_t)QWIMAGE_DEFAULT_ONLY;
        info->operations = QWIMAGE_PIXELS_OP_DECODE;
    }
}
#endif /* QWIMAGE_ENABLE_FORMAT_WEBP */

/* --------------------------------------------------------------- TIFF ----- */

#if QWIMAGE_ENABLE_FORMAT_TIFF
static void info_tiff(const uint8_t *d, size_t n, QwImagePixelsInfo *info)
{
    size_t count = 0u;
    QwTiffPageInfo page;
    QwStatus st;
    memset(&page, 0, sizeof(page));

    strcpy(info->format, "tiff");
    if (!qwtiff_probe(d, n)) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    st = qwtiff_page_count(d, n, &count);
    if (st != QW_STATUS_OK || count == 0u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    st = qwtiff_page_info(d, n, 0u, &page);
    if (st != QW_STATUS_OK) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    info->width = page.width;
    info->height = page.height;
    info->display_width = page.output_width;
    info->display_height = page.output_height;
    info->orientation = page.orientation;
    info->orientation_applied = 1u;
    info->bit_depth = (uint8_t)(page.bits_per_sample > 255u ? 255u
                                                            : page.bits_per_sample);
    info->channels = (uint8_t)(page.samples_per_pixel > 255u
                                   ? 255u : page.samples_per_pixel);
    info->out_format = page.decode_supported
                           ? (page.output_channels == 1u
                                  ? (uint8_t)QWIMAGE_PIXEL_GRAY8
                                  : (page.output_channels == 4u
                                         ? (uint8_t)QWIMAGE_PIXEL_RGBA32
                                         : (uint8_t)QWIMAGE_PIXEL_RGB24))
                           : 0u;
    {
        /* The limitation is source-level: if ANY page carries an extra
         * sample that the TIFF decoder flattens, the source reports alpha
         * as not preserved.  Per-page sizes come from frame_info. */
        int any_alpha = 0;
        int any_associated = 0;
        size_t page_index;
        for (page_index = 0u; page_index < count; ++page_index) {
            QwTiffPageInfo other;
            memset(&other, 0, sizeof(other));
            if (page_index == 0u) {
                other = page;
            } else if (qwtiff_page_info(d, n, page_index, &other) !=
                       QW_STATUS_OK) {
                info->detect = QWIMAGE_DETECT_CORRUPT;
                return;
            }
            if (other.has_alpha) {
                any_alpha = 1;
                if (other.extra_sample_type == 1u) any_associated = 1;
            }
        }
        if (any_alpha) {
            info->alpha = any_associated
                          ? (uint8_t)QWIMAGE_ALPHA_ASSOCIATED
                          : (uint8_t)QWIMAGE_ALPHA_STRAIGHT;
            /* M7: ExtraSamples=1 is de-premultiplied to straight RGBA32 and
             * ExtraSamples=2 is straight; both preserve the alpha channel.
             * The source alpha association is still reported for callers. */
            info->alpha_preserved = 1u;
        } else {
            info->alpha = (uint8_t)QWIMAGE_ALPHA_NONE;
            info->alpha_preserved = 1u;
        }
    }
    info->frame_count = count;
    info->page_count = count;
    info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_PAGES;
    info->default_role = (uint8_t)QWIMAGE_DEFAULT_PAGE;
    info->operations = QWIMAGE_PIXELS_OP_DECODE;
    if (count > 1u) info->operations |= QWIMAGE_PIXELS_OP_FRAME;
    if (page.orientation >= 2u) info->operations |= QWIMAGE_PIXELS_OP_ORIENTATION;
    info->detect = page.decode_supported ? QWIMAGE_DETECT_SUPPORTED
                                         : QWIMAGE_DETECT_KNOWN_UNSUPPORTED;
}
#endif /* QWIMAGE_ENABLE_FORMAT_TIFF */

/* ---------------------------------------------------------------- BMP ----- */

#if QWIMAGE_ENABLE_FORMAT_BMP
typedef struct InfoBmpHeader {
    uint32_t width;
    uint32_t height;
    uint32_t bit_count;
    uint32_t compression;
    int top_down;
    int supported;
} InfoBmpHeader;

/* Parses a BMP/DIB header from a bounded prefix.  The header is at most 54
 * bytes (OS/2 2.x: 26); large files are not read whole.  Pixel payload
 * validity is checked against the declared total size for uncompressed
 * layouts; compressed payloads are validated by decoding. */
static int info_bmp_header(const uint8_t *d, size_t n, uint64_t total_size,
                           InfoBmpHeader *h)
{
    uint32_t dib_size, compression = 0u, pixel_offset;
    uint16_t planes;
    uint64_t row_bits, row_stride, pixel_bytes;
    int top_down = 0;

    memset(h, 0, sizeof(*h));
    if (d == NULL || n < 26u || d[0] != 'B' || d[1] != 'M') {
        return 0;
    }
    pixel_offset = info_le32(d + 10u);
    dib_size = info_le32(d + 14u);
    if (dib_size == 12u) {
        h->width = info_le16(d + 18u);
        h->height = info_le16(d + 20u);
        planes = (uint16_t)info_le16(d + 22u);
        h->bit_count = info_le16(d + 24u);
        if (h->bit_count != 1u && h->bit_count != 4u &&
            h->bit_count != 8u && h->bit_count != 24u) {
            h->supported = 0;
        }
    } else {
        int32_t ws, hs;
        if (n < 54u) {
            return 0;
        }
        if (dib_size != 40u && dib_size != 52u && dib_size != 56u &&
            dib_size != 108u && dib_size != 124u) {
            return 0;
        }
        ws = (int32_t)info_le32(d + 18u);
        hs = (int32_t)info_le32(d + 22u);
        planes = (uint16_t)info_le16(d + 26u);
        h->bit_count = info_le16(d + 28u);
        compression = info_le32(d + 30u);
        if (ws <= 0 || hs == 0 || hs == INT32_MIN) {
            return 0;
        }
        h->width = (uint32_t)ws;
        top_down = hs < 0;
        h->height = (uint32_t)(hs < 0 ? -(int64_t)hs : (int64_t)hs);
    }
    if (planes != 1u || h->width == 0u || h->height == 0u) {
        return 0;
    }
    if (pixel_offset < 14u + dib_size || (uint64_t)pixel_offset >= total_size) {
        return 0;
    }
    row_bits = (uint64_t)h->width * h->bit_count;
    if (row_bits == 0u || row_bits > (uint64_t)SIZE_MAX - 31u) {
        return 0;
    }
    row_stride = ((row_bits + 31u) / 32u) * 4u;
    if (row_stride == 0u ||
        (uint64_t)h->height > UINT64_MAX / row_stride) {
        return 0;
    }
    pixel_bytes = row_stride * (uint64_t)h->height;
    h->compression = compression;
    h->top_down = top_down;
    h->supported = 1;
    if (compression == 0u) {
        if (pixel_bytes > total_size - (uint64_t)pixel_offset) {
            return 0;
        }
    } else if (compression == 1u) {
        if (h->bit_count != 8u || top_down) {
            h->supported = 0;
        }
    } else if (compression == 2u) {
        if (h->bit_count != 4u || top_down) {
            h->supported = 0;
        }
    } else if (compression == 3u || compression == 6u) {
        if ((h->bit_count != 16u && h->bit_count != 32u)) {
            h->supported = 0;
        }
        if (compression == 6u && dib_size < 56u) {
            h->supported = 0;
        }
    } else {
        h->supported = 0;
    }
    if (top_down && compression != 0u && compression != 3u) {
        h->supported = 0;
    }
    return 1;
}

static void info_fill_bmp(const InfoBmpHeader *h, QwImagePixelsInfo *info)
{
    strcpy(info->format, "bmp");
    info->width = h->width;
    info->height = h->height;
    info->display_width = h->width;
    info->display_height = h->height;
    info->orientation = 0u;
    info->orientation_applied = 0u;
    info->bit_depth = (uint8_t)(h->bit_count > 255u ? 255u : h->bit_count);
    info->channels = (uint8_t)(h->bit_count <= 8u ? 1u
                               : h->bit_count == 24u ? 3u
                               : 4u);
    info->out_format = (uint8_t)QWIMAGE_PIXEL_RGB24;
    info->alpha = (uint8_t)QWIMAGE_ALPHA_NONE;
    info->alpha_preserved = 1u;
    info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_SINGLE;
    info->default_role = (uint8_t)QWIMAGE_DEFAULT_ONLY;
    info->frame_count = 1u;
    info->operations = QWIMAGE_PIXELS_OP_DECODE;
    info->detect = h->supported ? QWIMAGE_DETECT_SUPPORTED
                                : QWIMAGE_DETECT_KNOWN_UNSUPPORTED;
    if (!h->supported) {
        info->operations = 0u;
    }
}

static void info_bmp(const uint8_t *d, size_t n, QwImagePixelsInfo *info)
{
    InfoBmpHeader h;
    strcpy(info->format, "bmp");
    if (!info_bmp_header(d, n, n, &h)) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return;
    }
    info_fill_bmp(&h, info);
}
#endif /* QWIMAGE_ENABLE_FORMAT_BMP */

/* ------------------------------------------------------ generic fallback --- */

static void info_generic_detect(const uint8_t *d, size_t n,
                                QwImagePixelsInfo *info)
{
    const QwImageReadCodec *codecs = NULL;
    size_t count = 0u, i;
    codecs = qwimage_read_codecs(&count);
    for (i = 0u; i < count; ++i) {
        if ((codecs[i].flags & QWIMAGE_CODEC_REGISTERED) == 0u ||
            codecs[i].probe == NULL)
            continue;
        if (codecs[i].probe(d, n)) {
            info->detect = QWIMAGE_DETECT_KNOWN_UNSUPPORTED;
            if (strlen(codecs[i].format) < sizeof(info->format))
                strcpy(info->format, codecs[i].format);
            return;
        }
    }
    info->detect = QWIMAGE_DETECT_UNKNOWN;
}

/* --------------------------------------------------------------- public --- */

QwStatus qwimage_pixels_info(const void *data, size_t size,
                             QwImagePixelsInfo *out_info)
{
    const uint8_t *d = (const uint8_t *)data;
    int tag;

    if (!out_info) return QW_STATUS_ERR_INVALID_ARGUMENT;
    info_reset(out_info);
    if (!d) {
        if (size != 0u) return QW_STATUS_ERR_INVALID_ARGUMENT;
        out_info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    if (size == 0u) {
        out_info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    tag = info_prefix_tag(d, size);
    switch (tag) {
#if QWIMAGE_ENABLE_FORMAT_PNG
    case INFO_TAG_PNG: info_png(d, size, out_info); break;
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    case INFO_TAG_JPEG: info_jpeg(d, size, out_info); break;
#endif
#if QWIMAGE_ENABLE_FORMAT_GIF
    case INFO_TAG_GIF: info_gif(d, size, out_info); break;
#endif
#if QWIMAGE_ENABLE_FORMAT_WEBP
    case INFO_TAG_WEBP: info_webp(d, size, out_info); break;
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    case INFO_TAG_TIFF: info_tiff(d, size, out_info); break;
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    case INFO_TAG_BMP: info_bmp(d, size, out_info); break;
#endif
    default: info_generic_detect(d, size, out_info); break;
    }
    /* A parser may leave detect 0 without having recognised its prefix;
     * treat that as corrupt rather than unknown for a recognised prefix. */
    if (tag != INFO_TAG_NONE && out_info->detect == QWIMAGE_DETECT_UNKNOWN)
        out_info->detect = QWIMAGE_DETECT_CORRUPT;
    return QW_STATUS_OK;
}

/* Fill `dst[0..total)` from reader.  Returns OK, QW_STATUS_ERR_IO for a host
 * failure or in-range short read, or a positive internal marker 1 for an
 * EOF-short (declared bytes missing at the end): *out_eof_short is set. */
static QwStatus info_reader_fill(QwImagePixelsReader *reader, uint8_t *dst,
                                 uint64_t total, int *out_eof_short)
{
    uint64_t offset = 0u;
    *out_eof_short = 0;
    while (offset < total) {
        uint64_t remaining = total - offset;
        size_t want = remaining > QWINFO_IO_CHUNK ? (size_t)QWINFO_IO_CHUNK
                                                  : (size_t)remaining;
        size_t got = 0u;
        QwStatus st;
        st = reader->read_at(reader->context, offset, dst + offset, want, &got);
        reader->bytes_requested += want;
        if (st != QW_STATUS_OK) return st;
        if (got > want) return QW_STATUS_ERR_IO;
        reader->bytes_read += got;
        if (got < want) {
            if (offset + want >= total) {
                *out_eof_short = 1;
                return QW_STATUS_OK;
            }
            return QW_STATUS_ERR_IO;
        }
        offset += got;
    }
    return QW_STATUS_OK;
}

QwStatus qwimage_pixels_reader_read_all(QwImagePixelsReader *reader,
                                        uint8_t **out_data, size_t *out_size)
{
    uint8_t *buf;
    QwStatus st;
    int eof_short = 0;

    if (out_data) *out_data = NULL;
    if (out_size) *out_size = 0u;
    if (!reader || !out_data || !out_size || !reader->read_at)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (reader->struct_size != 0u &&
        reader->struct_size != sizeof(QwImagePixelsReader))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    reader->bytes_requested = 0u;
    reader->bytes_read = 0u;
    if (reader->size > (uint64_t)SIZE_MAX)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    buf = (uint8_t *)malloc(reader->size ? (size_t)reader->size : 1u);
    if (!buf) return QW_STATUS_ERR_OUT_OF_MEMORY;
    st = info_reader_fill(reader, buf, reader->size, &eof_short);
    if (st != QW_STATUS_OK) {
        free(buf);
        return st;
    }
    if (eof_short) {
        free(buf);
        return QW_STATUS_ERR_FORMAT;
    }
    *out_data = buf;
    *out_size = (size_t)reader->size;
    return QW_STATUS_OK;
}

/* Read exactly `total` bytes at an explicit offset, accumulating the reader
 * counters.  A short read before the declared end is an I/O failure; a short
 * read that reaches the declared end sets *out_eof_short. */
static QwStatus info_reader_at(QwImagePixelsReader *reader, uint64_t offset,
                               uint8_t *dst, size_t total, int *out_eof_short)
{
    size_t done = 0u;
    *out_eof_short = 0;
    while (done < total) {
        uint64_t remaining = (uint64_t)(total - done);
        size_t want = remaining > QWINFO_IO_CHUNK ? (size_t)QWINFO_IO_CHUNK
                                                  : (size_t)remaining;
        size_t got = 0u;
        QwStatus st;
        if (offset > reader->size || (uint64_t)want > reader->size - offset) {
            return QW_STATUS_ERR_FORMAT;
        }
        st = reader->read_at(reader->context, offset, dst + done, want, &got);
        reader->bytes_requested += (uint64_t)want;
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (got > want) {
            return QW_STATUS_ERR_IO;
        }
        reader->bytes_read += (uint64_t)got;
        if (got < want) {
            if (offset + (uint64_t)want >= reader->size) {
                *out_eof_short = 1;
                return QW_STATUS_OK;
            }
            return QW_STATUS_ERR_IO;
        }
        offset += (uint64_t)got;
        done += got;
    }
    return QW_STATUS_OK;
}

/* ------------------------------------------------- large-source readers --- */

#if QWIMAGE_ENABLE_FORMAT_JPG
/* Read a JPEG header positionally: marker segments are read individually and
 * payloads that are not needed (APPn, COM, DQT, DHT, ...) are skipped by
 * offset.  Opening a multi-megabyte JPEG therefore reads only its headers up
 * to the first SOS; truncation after that point belongs to pixel decoding. */
static QwStatus info_jpeg_reader(QwImagePixelsReader *reader,
                                 QwImagePixelsInfo *info)
{
    uint64_t pos = 2u;
    uint32_t width = 0u, height = 0u, orientation = 0u;
    unsigned precision = 0u, comps = 0u;
    int have_sof = 0, have_sos = 0, bad = 0;
    uint8_t sig[2];
    int eof = 0;
    QwStatus st;

    strcpy(info->format, "jpg");
    if (reader->size < 4u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    st = info_reader_at(reader, 0u, sig, 2u, &eof);
    if (st != QW_STATUS_OK) return st;
    if (eof || sig[0] != 0xffu || sig[1] != 0xd8u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    while (pos < reader->size && !bad) {
        uint8_t byte = 0u, marker = 0u;
        int have_marker = 0;
        /* Find the next 0xFF-prefixed marker (fill bytes allowed). */
        while (!have_marker) {
            if (pos >= reader->size) {
                bad = 1;
                break;
            }
            st = info_reader_at(reader, pos++, &byte, 1u, &eof);
            if (st != QW_STATUS_OK) return st;
            if (eof) {
                bad = 1;
                break;
            }
            if (byte == 0xffu) {
                do {
                    if (pos >= reader->size) {
                        bad = 1;
                        break;
                    }
                    st = info_reader_at(reader, pos++, &byte, 1u, &eof);
                    if (st != QW_STATUS_OK) return st;
                    if (eof) {
                        bad = 1;
                        break;
                    }
                } while (byte == 0xffu);
                if (bad) break;
                marker = byte;
                have_marker = 1;
            } else if (byte != 0x00u) {
                bad = 1;
                break;
            }
        }
        if (bad || !have_marker) break;
        if (marker == 0xd9u) break; /* EOI before SOS */
        if (marker == 0x00u || marker == 0xd8u || marker == 0x01u ||
            (marker >= 0xd0u && marker <= 0xd7u)) {
            if (marker == 0x00u) {
                bad = 1;
                break;
            }
            continue;
        }
        {
            uint8_t lenb[2];
            uint16_t len;
            uint64_t plen;
            if (pos + 2u > reader->size) {
                bad = 1;
                break;
            }
            st = info_reader_at(reader, pos, lenb, 2u, &eof);
            if (st != QW_STATUS_OK) return st;
            if (eof) {
                bad = 1;
                break;
            }
            pos += 2u;
            len = (uint16_t)info_be16(lenb);
            if (len < 2u || (uint64_t)(len - 2u) > reader->size - pos) {
                bad = 1;
                break;
            }
            plen = (uint64_t)(len - 2u);
            if (jpeg_is_sof(marker)) {
                uint8_t p[6];
                if (plen < 6u) {
                    bad = 1;
                    break;
                }
                st = info_reader_at(reader, pos, p, 6u, &eof);
                if (st != QW_STATUS_OK) return st;
                if (eof) {
                    bad = 1;
                    break;
                }
                precision = p[0];
                height = info_be16(p + 1u);
                width = info_be16(p + 3u);
                comps = p[5];
                have_sof = 1;
            } else if (marker == 0xe1u && orientation == 0u && plen > 0u) {
                size_t want = plen > 65533u ? 65533u : (size_t)plen;
                uint8_t *tmp = (uint8_t *)malloc(want);
                if (tmp != NULL) {
                    st = info_reader_at(reader, pos, tmp, want, &eof);
                    if (st != QW_STATUS_OK) {
                        free(tmp);
                        return st;
                    }
                    if (eof) {
                        free(tmp);
                        bad = 1;
                        break;
                    }
                    orientation = info_exif_orientation(tmp, want);
                    free(tmp);
                }
            } else if (marker == 0xdau) {
                have_sos = 1;
                break;
            }
            pos += plen;
        }
    }
    if (bad || !have_sof || !have_sos || width == 0u || height == 0u ||
        comps == 0u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    info_fill_jpeg(info, width, height, orientation, precision, comps,
                   (precision == 8u && (comps == 1u || comps == 3u ||
                                        comps == 4u))
                       ? QWIMAGE_DETECT_SUPPORTED
                       : QWIMAGE_DETECT_KNOWN_UNSUPPORTED);
    return QW_STATUS_OK;
}
#endif /* QWIMAGE_ENABLE_FORMAT_JPG */

#include "image_info_readers.inc"
