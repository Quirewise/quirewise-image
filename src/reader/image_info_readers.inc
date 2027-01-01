#if QWIMAGE_ENABLE_FORMAT_TIFF
/* TIFF reader -> Image reader adapter that keeps Image byte counters. */
static QwStatus info_tiff_read_cb(void *context, uint64_t offset, uint8_t *dst,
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

/* TIFF/BigTIFF info through the TIFF package's positional page/stream APIs.
 * Pages are never materialised; only header/IFD metadata is read.  A page
 * whose full decode exceeds the M6 whole-page limits is still reported as
 * SUPPORTED when the M7 stream path can read it (the M7 large-page rule). */
static QwStatus info_tiff_reader(QwImagePixelsReader *reader,
                                 QwImagePixelsInfo *info)
{
    QwTiffStreamOptions so;
    QwTiffStreamProbe probe;
    QwTiffReader tr;
    QwTiffPageInfo page0;
    QwStatus st;
    uint32_t count, i;
    int any_alpha = 0, any_associated = 0;
    int page0_decode = 0;

    strcpy(info->format, "tiff");
    memset(&so, 0, sizeof(so));
    so.struct_size = sizeof(so);
    so.read_at = info_tiff_read_cb;
    so.user = reader;
    so.total_size = reader->size;
    so.page_index = 0u;
#ifdef QW_TIFF_STREAM_FLAG_STORED_ORIENTATION
    /* The stream path can read stored-coordinate windows of oriented pages;
     * Image applies the display mapping/orientation for AUTO requests. */
    so.flags |= QW_TIFF_STREAM_FLAG_STORED_ORIENTATION;
#endif
    memset(&probe, 0, sizeof(probe));
    st = qwtiff_stream_probe(&so, &probe);
    if (st != QW_STATUS_OK) {
        if (st == QW_STATUS_ERR_IO || st == QW_STATUS_ERR_CANCELLED ||
            st == QW_STATUS_ERR_OUT_OF_MEMORY) {
            return st;
        }
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    count = probe.page_count != 0u ? probe.page_count : 1u;
    for (i = 0u; i < count && i < 64u; ++i) {
        QwTiffStreamProbe p = probe;
        if (i != 0u) {
            so.page_index = i;
            memset(&p, 0, sizeof(p));
            if (qwtiff_stream_probe(&so, &p) != QW_STATUS_OK) break;
        }
        if (p.extra_sample_type != 0u || p.output_channels == 4u) {
            any_alpha = 1;
            if (p.extra_sample_type == 1u) any_associated = 1;
        }
    }
    memset(&tr, 0, sizeof(tr));
    tr.struct_size = sizeof(tr);
    tr.context = reader;
    tr.size = reader->size;
    tr.read_at = info_tiff_read_cb;
    memset(&page0, 0, sizeof(page0));
    if (qwtiff_page_info_from(&tr, 0u, &page0) == QW_STATUS_OK) {
        page0_decode = page0.decode_supported;
    }
    info->width = probe.width;
    info->height = probe.height;
    info->display_width = probe.output_width != 0u ? probe.output_width
                                                   : probe.width;
    info->display_height = probe.output_height != 0u ? probe.output_height
                                                     : probe.height;
    info->orientation = probe.orientation;
    info->orientation_applied = 1u;
    info->bit_depth = (uint8_t)(probe.bits_per_sample > 255u
                                    ? 255u : probe.bits_per_sample);
    info->channels = (uint8_t)(probe.samples_per_pixel > 255u
                                   ? 255u : probe.samples_per_pixel);
    info->out_format = probe.output_channels == 1u
                           ? (uint8_t)QWIMAGE_PIXEL_GRAY8
                           : (probe.output_channels == 4u
                                  ? (uint8_t)QWIMAGE_PIXEL_RGBA32
                                  : (probe.output_channels == 3u
                                         ? (uint8_t)QWIMAGE_PIXEL_RGB24
                                         : 0u));
    if (any_alpha) {
        info->alpha = any_associated ? (uint8_t)QWIMAGE_ALPHA_ASSOCIATED
                                     : (uint8_t)QWIMAGE_ALPHA_STRAIGHT;
        info->alpha_preserved = 1u;
    } else {
        info->alpha = (uint8_t)QWIMAGE_ALPHA_NONE;
        info->alpha_preserved = 1u;
    }
    info->frame_count = count;
    info->page_count = count;
    info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_PAGES;
    info->default_role = (uint8_t)QWIMAGE_DEFAULT_PAGE;
    info->operations = QWIMAGE_PIXELS_OP_DECODE;
    if (count > 1u) info->operations |= QWIMAGE_PIXELS_OP_FRAME;
    if (probe.orientation >= 2u) {
        info->operations |= QWIMAGE_PIXELS_OP_ORIENTATION;
    }
    info->detect = (probe.stream_supported || page0_decode)
                       ? QWIMAGE_DETECT_SUPPORTED
                       : QWIMAGE_DETECT_KNOWN_UNSUPPORTED;
    if (info->detect == QWIMAGE_DETECT_KNOWN_UNSUPPORTED) {
        info->operations = 0u;
    }
    return QW_STATUS_OK;
}
#endif /* QWIMAGE_ENABLE_FORMAT_TIFF */

#if QWIMAGE_ENABLE_FORMAT_BMP
static QwStatus info_bmp_reader(QwImagePixelsReader *reader,
                                QwImagePixelsInfo *info)
{
    uint8_t buf[64];
    size_t want = reader->size < sizeof(buf) ? (size_t)reader->size
                                             : sizeof(buf);
    QwBmpInfo h;
    int eof = 0;
    QwStatus st;

    strcpy(info->format, "bmp");
    if (want < 26u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    st = info_reader_at(reader, 0u, buf, want, &eof);
    if (st != QW_STATUS_OK) return st;
    if (eof) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    if (qwbmp_info(buf, want, reader->size, &h) != QW_STATUS_OK) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    info_fill_bmp(&h, info);
    return QW_STATUS_OK;
}
#endif /* QWIMAGE_ENABLE_FORMAT_BMP */

#if QWIMAGE_ENABLE_FORMAT_GIF
/* Positional GIF scan: logical screen + block stream.  Image descriptors and
 * extension blocks are read; LZW image data and sub-block payloads are
 * skipped by offset (only the tiny GCE/NETSCAPE metadata is inspected). */
static QwStatus info_gif_skip_subblocks(QwImagePixelsReader *reader,
                                        uint64_t *pos)
{
    for (;;) {
        uint8_t size = 0u;
        int eof = 0;
        QwStatus st;
        if (*pos >= reader->size) return QW_STATUS_ERR_FORMAT;
        st = info_reader_at(reader, *pos, &size, 1u, &eof);
        if (st != QW_STATUS_OK) return st;
        if (eof) return QW_STATUS_ERR_FORMAT;
        (*pos)++;
        if (size == 0u) return QW_STATUS_OK;
        if ((uint64_t)size > reader->size - *pos) return QW_STATUS_ERR_FORMAT;
        *pos += size;
    }
}

static QwStatus info_gif_reader(QwImagePixelsReader *reader,
                                QwImagePixelsInfo *info)
{
    uint8_t head[13];
    uint32_t width, height;
    size_t frames = 0u;
    uint32_t loop_count = 0u;
    int has_loop = 0, has_transparency = 0;
    uint64_t pos, end;
    int eof = 0;
    QwStatus st;
    uint8_t packed, byte;

    strcpy(info->format, "gif");
    st = info_reader_at(reader, 0u, head, sizeof(head), &eof);
    if (st != QW_STATUS_OK) return st;
    if (eof || reader->size < 13u ||
        !(memcmp(head, "GIF87a", 6u) == 0 || memcmp(head, "GIF89a", 6u) == 0)) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    width = info_le16(head + 6u);
    height = info_le16(head + 8u);
    packed = head[10];
    if (width == 0u || height == 0u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    pos = 13u;
    if ((packed & 0x80u) != 0u) {
        uint64_t table = 3u * ((uint64_t)1u << ((packed & 0x07u) + 1u));
        if (table > reader->size - pos) {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return QW_STATUS_OK;
        }
        pos += table;
    }
    end = reader->size;
    while (pos < end) {
        st = info_reader_at(reader, pos, &byte, 1u, &eof);
        if (st != QW_STATUS_OK) return st;
        if (eof) break;
        pos++;
        if (byte == 0x3bu) { /* trailer */
            break;
        }
        if (byte == 0x21u) { /* extension */
            uint8_t label = 0u;
            if (pos >= end) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            st = info_reader_at(reader, pos, &label, 1u, &eof);
            if (st != QW_STATUS_OK) return st;
            pos++;
            if (label == 0xf9u) { /* graphic control: subblock of 4 */
                uint8_t gce[4];
                uint8_t sz = 0u;
                st = info_reader_at(reader, pos, &sz, 1u, &eof);
                if (st != QW_STATUS_OK) return st;
                pos++;
                if (sz == 4u) {
                    st = info_reader_at(reader, pos, gce, 4u, &eof);
                    if (st != QW_STATUS_OK) return st;
                    if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
                    if ((gce[0] & 0x01u) != 0u) has_transparency = 1;
                    pos += 4u;
                } else if (sz != 0u) {
                    if ((uint64_t)sz > end - pos) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
                    pos += sz;
                }
                st = info_gif_skip_subblocks(reader, &pos);
                if (st != QW_STATUS_OK) {
                    if (st == QW_STATUS_ERR_FORMAT) info->detect = QWIMAGE_DETECT_CORRUPT;
                    return st == QW_STATUS_ERR_FORMAT ? QW_STATUS_OK : st;
                }
            } else if (label == 0xffu) { /* application extension */
                uint8_t id[16];
                uint8_t idlen = 0u, sz = 0u;
                size_t got;
                st = info_reader_at(reader, pos, &idlen, 1u, &eof);
                if (st != QW_STATUS_OK) return st;
                pos++;
                got = idlen > sizeof(id) ? sizeof(id) : idlen;
                if (got != 0u) {
                    st = info_reader_at(reader, pos, id, got, &eof);
                    if (st != QW_STATUS_OK) return st;
                    if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
                }
                if ((uint64_t)idlen > end - pos) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
                pos += idlen;
                if (idlen == 11u && memcmp(id, "NETSCAPE2.0", 11u) == 0) {
                    st = info_reader_at(reader, pos, &sz, 1u, &eof);
                    if (st != QW_STATUS_OK) return st;
                    pos++;
                    if (sz >= 3u && (uint64_t)sz <= end - pos) {
                        uint8_t sub[3];
                        st = info_reader_at(reader, pos, sub, 3u, &eof);
                        if (st != QW_STATUS_OK) return st;
                        if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
                        loop_count = info_le16(sub + 1u);
                        has_loop = 1;
                    }
                    if (sz != 0u) {
                        if ((uint64_t)sz > end - pos) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
                        pos += sz;
                    }
                } else if (idlen != 0u) {
                    /* no NETSCAPE block: nothing more to parse */
                }
                st = info_gif_skip_subblocks(reader, &pos);
                if (st != QW_STATUS_OK) {
                    if (st == QW_STATUS_ERR_FORMAT) info->detect = QWIMAGE_DETECT_CORRUPT;
                    return st == QW_STATUS_ERR_FORMAT ? QW_STATUS_OK : st;
                }
            } else {
                st = info_gif_skip_subblocks(reader, &pos);
                if (st != QW_STATUS_OK) {
                    if (st == QW_STATUS_ERR_FORMAT) info->detect = QWIMAGE_DETECT_CORRUPT;
                    return st == QW_STATUS_ERR_FORMAT ? QW_STATUS_OK : st;
                }
            }
        } else if (byte == 0x2cu) { /* image descriptor */
            uint8_t desc[9];
            uint8_t lzw = 0u;
            if (pos + 9u > end) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            st = info_reader_at(reader, pos, desc, 9u, &eof);
            if (st != QW_STATUS_OK) return st;
            if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            pos += 9u;
            frames++;
            if ((desc[8] & 0x80u) != 0u) {
                uint64_t table = 3u * ((uint64_t)1u << ((desc[8] & 0x07u) + 1u));
                if (table > end - pos) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
                pos += table;
            }
            if (pos >= end) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            st = info_reader_at(reader, pos, &lzw, 1u, &eof);
            if (st != QW_STATUS_OK) return st;
            pos++;
            (void)lzw;
            st = info_gif_skip_subblocks(reader, &pos);
            if (st != QW_STATUS_OK) {
                if (st == QW_STATUS_ERR_FORMAT) info->detect = QWIMAGE_DETECT_CORRUPT;
                return st == QW_STATUS_ERR_FORMAT ? QW_STATUS_OK : st;
            }
        } else {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return QW_STATUS_OK;
        }
    }
    if (frames == 0u) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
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
    return QW_STATUS_OK;
}
#endif /* QWIMAGE_ENABLE_FORMAT_GIF */

#if QWIMAGE_ENABLE_FORMAT_WEBP
/* Positional WebP scan: RIFF chunk headers plus only the prefixes needed for
 * VP8X flags/canvas, ANIM loop, ANMF frame/alpha detection, or still VP8/VP8L
 * dimensions.  Image payloads (and any metadata payloads) are skipped. */
static QwStatus info_webp_reader(QwImagePixelsReader *reader,
                                 QwImagePixelsInfo *info)
{
    uint8_t riff[12];
    uint32_t riff_size;
    uint32_t width = 0u, height = 0u;
    size_t frames = 0u;
    uint32_t loop_count = 0u;
    int has_animation = 0, has_alpha = 0, seen_image = 0;
    int seen_vp8x = 0, seen_anim = 0;
    uint64_t pos, end;
    int eof = 0;
    QwStatus st;

    strcpy(info->format, "webp");
    st = info_reader_at(reader, 0u, riff, sizeof(riff), &eof);
    if (st != QW_STATUS_OK) return st;
    if (eof || memcmp(riff, "RIFF", 4u) != 0 ||
        memcmp(riff + 8u, "WEBP", 4u) != 0) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    riff_size = info_le32(riff + 4u);
    if ((uint64_t)riff_size < 4u || (uint64_t)riff_size + 8u > reader->size) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    end = (uint64_t)riff_size + 8u;
    pos = 12u;
    while (pos + 8u <= end) {
        uint8_t ch[8];
        uint32_t csize;
        uint64_t payload;
        st = info_reader_at(reader, pos, ch, 8u, &eof);
        if (st != QW_STATUS_OK) return st;
        if (eof) break;
        csize = info_le32(ch + 4u);
        payload = pos + 8u;
        if ((uint64_t)csize > end - payload) {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return QW_STATUS_OK;
        }
        if (memcmp(ch, "VP8X", 4u) == 0) {
            uint8_t p[10];
            if (csize < 10u) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            st = info_reader_at(reader, payload, p, 10u, &eof);
            if (st != QW_STATUS_OK) return st;
            if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            seen_vp8x = 1;
            width = ((uint32_t)p[4] | ((uint32_t)p[5] << 8) | ((uint32_t)p[6] << 16)) + 1u;
            height = ((uint32_t)p[7] | ((uint32_t)p[8] << 8) | ((uint32_t)p[9] << 16)) + 1u;
            if ((p[0] & 0x10u) != 0u) has_alpha = 1;
            if ((p[0] & 0x02u) != 0u) has_animation = 1;
        } else if (memcmp(ch, "ANIM", 4u) == 0) {
            uint8_t p[6];
            if (csize < 6u) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            st = info_reader_at(reader, payload, p, 6u, &eof);
            if (st != QW_STATUS_OK) return st;
            if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            seen_anim = 1;
            has_animation = 1;
            loop_count = info_le16(p + 4u);
        } else if (memcmp(ch, "ANMF", 4u) == 0) {
            uint8_t p[29];
            size_t want = csize < sizeof(p) ? (size_t)csize : sizeof(p);
            if (want != 0u) {
                st = info_reader_at(reader, payload, p, want, &eof);
                if (st != QW_STATUS_OK) return st;
                if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            }
            if (csize < 16u) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            frames++;
            has_animation = 1;
            seen_image = 1;
            /* First frame sub-chunk starts after the 16-byte ANMF header. */
            if (want >= 16u + 8u + 5u) {
                const uint8_t *sub = p + 16u;
                if (memcmp(sub, "ALPH", 4u) == 0) {
                    has_alpha = 1;
                } else if (memcmp(sub, "VP8L", 4u) == 0 &&
                           sub[8] == 0x2fu) {
                    uint32_t bits = (uint32_t)sub[9] |
                                    ((uint32_t)sub[10] << 8) |
                                    ((uint32_t)sub[11] << 16) |
                                    ((uint32_t)sub[12] << 24);
                    if (((bits >> 28) & 1u) != 0u) has_alpha = 1;
                }
            }
        } else if (memcmp(ch, "VP8 ", 4u) == 0) {
            uint8_t p[10];
            if (csize < 10u) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            st = info_reader_at(reader, payload, p, 10u, &eof);
            if (st != QW_STATUS_OK) return st;
            if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            if (p[3] != 0x9du || p[4] != 0x01u || p[5] != 0x2au) {
                info->detect = QWIMAGE_DETECT_CORRUPT;
                return QW_STATUS_OK;
            }
            if (!seen_vp8x) {
                width = (uint32_t)(info_le16(p + 6u) & 0x3fffu);
                height = (uint32_t)(info_le16(p + 8u) & 0x3fffu);
            }
            seen_image = 1;
        } else if (memcmp(ch, "VP8L", 4u) == 0) {
            uint8_t p[5];
            if (csize < 5u) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            st = info_reader_at(reader, payload, p, 5u, &eof);
            if (st != QW_STATUS_OK) return st;
            if (eof) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            if (p[0] != 0x2fu) { info->detect = QWIMAGE_DETECT_CORRUPT; return QW_STATUS_OK; }
            {
                uint32_t bits = info_le32(p + 1u);
                if (!seen_vp8x) {
                    width = (bits & 0x3fffu) + 1u;
                    height = ((bits >> 14) & 0x3fffu) + 1u;
                }
                if (((bits >> 28) & 1u) != 0u) has_alpha = 1;
            }
            seen_image = 1;
        } else if (memcmp(ch, "ALPH", 4u) == 0) {
            has_alpha = 1;
        }
        pos = payload + (uint64_t)csize + (csize & 1u);
        if (pos > end) pos = end;
    }
    if (width == 0u || height == 0u || frames == 0u) {
        if (has_animation) {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return QW_STATUS_OK;
        }
        if (!seen_image) {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return QW_STATUS_OK;
        }
        frames = 1u;
    }
    if (!has_animation && frames == 0u) frames = 1u;
    info->detect = QWIMAGE_DETECT_SUPPORTED;
    info->width = width;
    info->height = height;
    info->display_width = width;
    info->display_height = height;
    info->bit_depth = 8u;
    info->channels = has_alpha ? 4u : 3u;
    info->out_format = has_alpha ? (uint8_t)QWIMAGE_PIXEL_RGBA32
                                 : (uint8_t)QWIMAGE_PIXEL_RGB24;
    info->alpha = has_alpha ? (uint8_t)QWIMAGE_ALPHA_STRAIGHT
                            : (uint8_t)QWIMAGE_ALPHA_NONE;
    info->alpha_preserved = 1u;
    info->frame_count = frames;
    info->loop_count = has_animation ? loop_count : 0u;
    info->has_loop = (uint8_t)(has_animation && seen_anim ? 1 : 0);
    if (has_animation) {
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
    return QW_STATUS_OK;
}
#endif /* QWIMAGE_ENABLE_FORMAT_WEBP */

#if QWIMAGE_ENABLE_FORMAT_PNG
static QwStatus info_png_reader(QwImagePixelsReader *reader,
                                QwImagePixelsInfo *info)
{
    uint64_t pos = 8u;
    uint32_t width = 0u, height = 0u, actl_frames = 0u, actl_plays = 0u;
    uint8_t bit_depth = 0u, color_type = 0u, interlace = 0u;
    unsigned fc_tl_count = 0u;
    int have_ihdr = 0, have_actl = 0, first_fctl_before_idat = 0;
    int have_first_fctl = 0, seen_idat = 0, seen_iend = 0, have_trns = 0;
    int bad = 0;
    QwStatus st;

    strcpy(info->format, "png");
    while (pos < reader->size) {
        uint8_t header[8];
        uint32_t len;
        int eof_short = 0;
        if (reader->size - pos < 12u) {
            bad = 1;
            break;
        }
        st = info_reader_at(reader, pos, header, 8u, &eof_short);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (eof_short) {
            bad = 1;
            break;
        }
        len = info_be32(header);
        if ((uint64_t)len > reader->size - pos - 12u) {
            bad = 1;
            break;
        }
        if (memcmp(header + 4u, "IHDR", 4u) == 0) {
            uint8_t p[13];
            if (have_ihdr || pos != 8u || len != 13u) {
                bad = 1;
                break;
            }
            st = info_reader_at(reader, pos + 8u, p, 13u, &eof_short);
            if (st != QW_STATUS_OK) {
                return st;
            }
            if (eof_short) {
                bad = 1;
                break;
            }
            width = info_be32(p);
            height = info_be32(p + 4u);
            bit_depth = p[8];
            color_type = p[9];
            interlace = p[12];
            if (width == 0u || height == 0u || p[10] != 0u || p[11] != 0u ||
                interlace > 1u || !png_bit_depth_valid(bit_depth, color_type)) {
                bad = 1;
                break;
            }
            have_ihdr = 1;
        } else if (!have_ihdr) {
            bad = 1;
            break;
        } else if (memcmp(header + 4u, "acTL", 4u) == 0) {
            uint8_t p[8];
            if (have_actl || len < 8u) {
                bad = 1;
                break;
            }
            st = info_reader_at(reader, pos + 8u, p, 8u, &eof_short);
            if (st != QW_STATUS_OK) {
                return st;
            }
            if (eof_short) {
                bad = 1;
                break;
            }
            have_actl = 1;
            actl_frames = info_be32(p);
            actl_plays = info_be32(p + 4u);
        } else if (memcmp(header + 4u, "fcTL", 4u) == 0) {
            if (!have_first_fctl) {
                have_first_fctl = 1;
                first_fctl_before_idat = !seen_idat;
            }
            fc_tl_count++;
        } else if (memcmp(header + 4u, "IDAT", 4u) == 0) {
            seen_idat = 1;
            if (!have_actl && reader->size > QWINFO_FULL_READ_LIMIT) {
                /* Static PNG: nothing after the first IDAT changes the
                 * frame count or geometry.  Remaining chunk/CRC validation
                 * belongs to pixel decoding; stop opening here. */
                seen_iend = 1;
                break;
            }
        } else if (memcmp(header + 4u, "tRNS", 4u) == 0) {
            have_trns = 1;
        } else if (memcmp(header + 4u, "IEND", 4u) == 0) {
            seen_iend = 1;
            break;
        }
        pos += 12u + (uint64_t)len;
    }
    if (!have_ihdr || !seen_iend || bad) {
        info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    info->detect = QWIMAGE_DETECT_SUPPORTED;
    info->width = width;
    info->height = height;
    info->display_width = width;
    info->display_height = height;
    info->bit_depth = bit_depth;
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
        if (actl_frames == 0u || (uint64_t)fc_tl_count != actl_frames) {
            info->detect = QWIMAGE_DETECT_CORRUPT;
            return QW_STATUS_OK;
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
        info->sequence_kind = (uint8_t)QWIMAGE_SEQUENCE_SINGLE;
        info->default_role = (uint8_t)QWIMAGE_DEFAULT_ONLY;
        info->frame_count = 1u;
    }
    return QW_STATUS_OK;
}
#endif /* QWIMAGE_ENABLE_FORMAT_PNG */

QwStatus qwimage_pixels_info_from(QwImagePixelsReader *reader,
                                  QwImagePixelsInfo *out_info)
{
    uint8_t *buf = NULL;
    uint8_t prefix[12];
    QwStatus st;

    if (!out_info) return QW_STATUS_ERR_INVALID_ARGUMENT;
    info_reset(out_info);
    if (!reader) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (reader->struct_size != 0u &&
        reader->struct_size != sizeof(QwImagePixelsReader))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (!reader->read_at) return QW_STATUS_ERR_INVALID_ARGUMENT;
    reader->bytes_requested = 0u;
    reader->bytes_read = 0u;
    if (reader->size == 0u) {
        out_info->detect = QWIMAGE_DETECT_CORRUPT;
        return QW_STATUS_OK;
    }
    if (reader->size > (uint64_t)SIZE_MAX)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    {
        int eof_short = 0;
        int tag;
        st = info_reader_at(reader, 0u, prefix, sizeof(prefix), &eof_short);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (eof_short) {
            tag = info_prefix_tag(prefix, (size_t)reader->bytes_read);
            if (tag == INFO_TAG_PNG) strcpy(out_info->format, "png");
            else if (tag == INFO_TAG_JPEG) strcpy(out_info->format, "jpg");
            else if (tag == INFO_TAG_GIF) strcpy(out_info->format, "gif");
            else if (tag == INFO_TAG_WEBP) strcpy(out_info->format, "webp");
            else if (tag == INFO_TAG_TIFF) strcpy(out_info->format, "tiff");
            out_info->detect = QWIMAGE_DETECT_CORRUPT;
            return QW_STATUS_OK;
        }
        tag = info_prefix_tag(prefix, sizeof(prefix));
#if QWIMAGE_ENABLE_FORMAT_PNG
        if (tag == INFO_TAG_PNG && reader->size > QWINFO_FULL_READ_LIMIT) {
            return info_png_reader(reader, out_info);
        }
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
        if (tag == INFO_TAG_BMP) {
            return info_bmp_reader(reader, out_info);
        }
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
        if (tag == INFO_TAG_JPEG && reader->size > QWINFO_FULL_READ_LIMIT) {
            return info_jpeg_reader(reader, out_info);
        }
#endif
#if QWIMAGE_ENABLE_FORMAT_GIF
        if (tag == INFO_TAG_GIF && reader->size > QWINFO_FULL_READ_LIMIT) {
            return info_gif_reader(reader, out_info);
        }
#endif
#if QWIMAGE_ENABLE_FORMAT_WEBP
        if (tag == INFO_TAG_WEBP && reader->size > QWINFO_FULL_READ_LIMIT) {
            return info_webp_reader(reader, out_info);
        }
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
        if (tag == INFO_TAG_TIFF && reader->size > QWINFO_FULL_READ_LIMIT) {
            return info_tiff_reader(reader, out_info);
        }
#endif
        {
            uint64_t read_limit = reader->size;
            if (reader->size > QWINFO_FULL_READ_LIMIT) {
                read_limit = tag == INFO_TAG_TIFF
                                 ? QWINFO_TIFF_PREFIX_LIMIT
                                 : QWINFO_FULL_READ_LIMIT;
                if (read_limit > reader->size) {
                    read_limit = reader->size;
                }
            }
            buf = (uint8_t *)malloc((size_t)read_limit);
            if (!buf) return QW_STATUS_ERR_OUT_OF_MEMORY;
            {
                size_t have = read_limit < sizeof(prefix)
                                  ? (size_t)read_limit
                                  : sizeof(prefix);
                memcpy(buf, prefix, have);
                if (read_limit > have) {
                    st = info_reader_at(reader, (uint64_t)have, buf + have,
                                        (size_t)(read_limit - have),
                                        &eof_short);
                } else {
                    st = QW_STATUS_OK;
                }
            }
            if (st != QW_STATUS_OK) {
                free(buf);
                return st;
            }
            if (read_limit > sizeof(prefix)) {
                if (eof_short) {
                    int eof_tag = info_prefix_tag(buf, (size_t)reader->bytes_read);
                    if (eof_tag == INFO_TAG_PNG) strcpy(out_info->format, "png");
                    else if (eof_tag == INFO_TAG_JPEG) strcpy(out_info->format, "jpg");
                    else if (eof_tag == INFO_TAG_GIF) strcpy(out_info->format, "gif");
                    else if (eof_tag == INFO_TAG_WEBP) strcpy(out_info->format, "webp");
                    else if (eof_tag == INFO_TAG_TIFF) strcpy(out_info->format, "tiff");
                    out_info->detect = QWIMAGE_DETECT_CORRUPT;
                    free(buf);
                    return QW_STATUS_OK;
                }
            }
            /* Large non-PNG sources are parsed from a bounded prefix; the
             * remaining bytes/IFDs are validated by pixel decoding or the
             * format-specific stream probe. */
            st = qwimage_pixels_info(buf, (size_t)read_limit, out_info);
            free(buf);
            return st;
        }
    }
    return QW_STATUS_ERR_INTERNAL;
}
