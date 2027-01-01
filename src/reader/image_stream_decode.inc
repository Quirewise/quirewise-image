#if QWIMAGE_ENABLE_FORMAT_PNG
static QwStatus imgs_png_decode(QwImagePixelsStreamSession *session,
                                const QwImagePixelsStreamRequest *request,
                                const QwImagePixelsStreamPlan *plan,
                                QwImagePixels *out_image,
                                QwImagePixelsStreamInfo *out_info,
                                QwImagePixelsStats *out_stats)
{
    QwPngStreamOptions popts;
    QwPngStreamStats pstats;
    uint8_t *out = NULL;
    uint64_t base_req = session->reader.bytes_requested;
    uint64_t base_read = session->reader.bytes_read;
    size_t out_bytes = (size_t)plan->output_bytes;
    QwStatus st;

    imgs_png_options(&popts, &session->reader, 0);
    popts.x = request->x;
    popts.y = request->y;
    popts.width = request->width;
    popts.height = request->height;
    popts.out_width = plan->out_width;
    popts.out_height = plan->out_height;
    popts.sampling = request->sampling == 2u ? 2u : 1u;
    popts.scale_num = request->scale_num;
    popts.scale_den = request->scale_den;
    popts.scale_origin_x = request->scale_origin_x;
    popts.scale_origin_y = request->scale_origin_y;
    popts.max_output_bytes = request->max_output_bytes;
    popts.max_working_bytes = request->max_working_bytes;
    popts.cancel = request->cancel;
    popts.cancel_user = request->cancel_context;

    out = (uint8_t *)malloc(out_bytes != 0u ? out_bytes : 1u);
    if (out == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(&pstats, 0, sizeof(pstats));
    st = qwpng_stream_session_decode(session->png, &popts, out, out_bytes,
                                     &pstats);
    if (st != QW_STATUS_OK) {
        free(out);
        if (out_info != NULL) {
            out_info->fallback = session->png_fallback;
        }
        return st;
    }
    out_image->pixels = out;
    out_image->width = plan->out_width;
    out_image->height = plan->out_height;
    out_image->stride = (size_t)plan->out_width * 4u;
    out_image->size = out_bytes;
    out_image->format = QWIMAGE_PIXEL_RGBA32;

    {
        QwImagePixelsStreamInfo info;
        memset(&info, 0, sizeof(info));
        info.path = QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN;
        info.fallback = QWIMAGE_STREAM_FALLBACK_NONE;
        info.source_width = plan->source_width;
        info.source_height = plan->source_height;
        info.x = request->x;
        info.y = request->y;
        info.width = request->width;
        info.height = request->height;
        info.out_width = plan->out_width;
        info.out_height = plan->out_height;
        info.orientation_applied = 0u;
        info.colour_policy = 0u;
        info.rows_scanned = pstats.source_rows_scanned;
        info.source_pixels_scanned = pstats.source_pixels_scanned;
        info.working_bytes = pstats.peak_work_bytes;
        info.output_bytes = pstats.output_bytes;
        info.index_bytes = pstats.index_bytes;
        info.index_limit_bytes = pstats.index_limit_bytes;
        info.session_bytes = qwpng_stream_session_fixed_bytes() +
                             IMGS_SESSION_OVERHEAD;
        info.resume_first_row = pstats.resume_first_row;
        info.resumed = pstats.resumed;
        info.checkpoints = pstats.checkpoints;
        return imgs_finish_stream(&session->reader, base_req, base_read, &info,
                                  out_info, out_stats);
    }
}

#endif /* QWIMAGE_ENABLE_FORMAT_PNG */

/* ----------------------------------------------------- BMP decode path ---- */

#if QWIMAGE_ENABLE_FORMAT_BMP
static QwStatus imgs_bmp_decode(QwImagePixelsStreamSession *session,
                                const QwImagePixelsStreamRequest *request,
                                const QwImagePixelsStreamPlan *plan,
                                QwImagePixels *out_image,
                                QwImagePixelsStreamInfo *out_info,
                                QwImagePixelsStats *out_stats)
{
    const QwBmpStreamInfo *h = &session->bmp;
    uint64_t base_req = session->reader.bytes_requested;
    uint64_t base_read = session->reader.bytes_read;
    uint32_t out_w = plan->out_width, out_h = plan->out_height;
    uint32_t min_x, max_x, rows;
    uint32_t bpp = h->bytes_per_pixel;
    size_t out_bytes = (size_t)plan->output_bytes;
    size_t row_cap;
    uint8_t *out = NULL, *row = NULL, *rgba = NULL;
    uint32_t oy;
    uint32_t last_sy = UINT32_MAX;
    uint32_t last_min_x = 0u;
    uint32_t rows_read = 0;
    uint64_t pixels_read = 0;
    QwStatus st = QW_STATUS_OK;
    uint64_t scaled_w = 0u, scaled_h = 0u;

    if (!imgs_bmp_range(h, request, out_w, out_h, &min_x, &max_x, &rows)) {
        /* No output pixel maps into the source: all transparent. */
        out = (uint8_t *)calloc(out_bytes != 0u ? out_bytes : 1u, 1u);
        if (out == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        out_image->pixels = out;
        out_image->width = out_w;
        out_image->height = out_h;
        out_image->stride = (size_t)out_w * 4u;
        out_image->size = out_bytes;
        out_image->format = QWIMAGE_PIXEL_RGBA32;
        {
            QwImagePixelsStreamInfo info;
            memset(&info, 0, sizeof(info));
            info.path = QWIMAGE_REGION_PATH_NATIVE_REGION;
            info.fallback = QWIMAGE_STREAM_FALLBACK_NONE;
            info.source_width = h->width;
            info.source_height = h->height;
            info.x = request->x;
            info.y = request->y;
            info.width = request->width;
            info.height = request->height;
            info.out_width = out_w;
            info.out_height = out_h;
            info.working_bytes = plan->working_bytes;
            info.output_bytes = plan->output_bytes;
            return imgs_finish_stream(&session->reader, base_req, base_read,
                                      &info, out_info, out_stats);
        }
    }
    if (request->sampling == 2u) {
        scaled_w = imgs_scaled_dim(h->width, request->scale_num,
                                   request->scale_den);
        scaled_h = imgs_scaled_dim(h->height, request->scale_num,
                                   request->scale_den);
    }
    row_cap = (size_t)(max_x - min_x + 1u) * bpp;
    if (row_cap > SIZE_MAX - IMGS_BMP_OVERHEAD) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    out = (uint8_t *)calloc(out_bytes != 0u ? out_bytes : 1u, 1u);
    row = (uint8_t *)malloc(row_cap != 0u ? row_cap : 1u);
    rgba = (uint8_t *)malloc((size_t)(max_x - min_x + 1u) * 4u);
    if (out == NULL || row == NULL || rgba == NULL) {
        free(out);
        free(row);
        free(rgba);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (oy = 0u; oy < out_h; ++oy) {
        uint32_t sy;
        uint64_t file_off;
        uint32_t ox;
        if (request->cancel != NULL &&
            request->cancel(request->cancel_context) != 0) {
            st = QW_STATUS_ERR_CANCELLED;
            break;
        }
        if (request->sampling == 2u) {
            int64_t scaled_y = request->scale_origin_y + (int64_t)oy;
            if (scaled_y < 0 || (uint64_t)scaled_y >= scaled_h) {
                continue;
            }
            sy = imgs_rational_source(scaled_y, h->height, (uint32_t)scaled_h,
                                      request->scale_num, request->scale_den);
        } else {
            sy = imgs_window_index(oy, request->height, out_h, request->y);
        }
        if (sy != last_sy || min_x != last_min_x) {
            st = qwbmp_stream_row_offset(h, sy, min_x, &file_off);
            if (st != QW_STATUS_OK) {
                break;
            }
            st = imgs_read_exact(&session->reader, file_off, row, row_cap);
            if (st != QW_STATUS_OK) {
                break;
            }
            st = qwbmp_stream_row_rgba(h, row, row_cap, min_x,
                                       max_x - min_x + 1u, rgba,
                                       (size_t)(max_x - min_x + 1u) * 4u);
            if (st != QW_STATUS_OK) {
                break;
            }
            last_sy = sy;
            last_min_x = min_x;
            rows_read++;
            pixels_read += (uint64_t)(max_x - min_x + 1u);
        }
        for (ox = 0u; ox < out_w; ++ox) {
            uint32_t sx;
            const uint8_t *src;
            uint8_t *dst;
            if (request->sampling == 2u) {
                int64_t scaled_x = request->scale_origin_x + (int64_t)ox;
                if (scaled_x < 0 || (uint64_t)scaled_x >= scaled_w) {
                    continue;
                }
                sx = imgs_rational_source(scaled_x, h->width,
                                          (uint32_t)scaled_w,
                                          request->scale_num,
                                          request->scale_den);
            } else {
                sx = imgs_window_index(ox, request->width, out_w, request->x);
            }
            src = rgba + (size_t)(sx - min_x) * 4u;
            dst = out + ((size_t)oy * out_w + ox) * 4u;
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = src[3];
        }
    }
    if (st != QW_STATUS_OK) {
        free(out);
        free(row);
        free(rgba);
        return st;
    }
    free(row);
    free(rgba);
    out_image->pixels = out;
    out_image->width = out_w;
    out_image->height = out_h;
    out_image->stride = (size_t)out_w * 4u;
    out_image->size = out_bytes;
    out_image->format = QWIMAGE_PIXEL_RGBA32;
    {
        QwImagePixelsStreamInfo info;
        memset(&info, 0, sizeof(info));
        info.path = QWIMAGE_REGION_PATH_NATIVE_REGION;
        info.fallback = QWIMAGE_STREAM_FALLBACK_NONE;
        info.source_width = h->width;
        info.source_height = h->height;
        info.x = request->x;
        info.y = request->y;
        info.width = request->width;
        info.height = request->height;
        info.out_width = out_w;
        info.out_height = out_h;
        info.rows_scanned = rows_read;
        info.source_pixels_scanned = pixels_read;
        info.working_bytes = plan->working_bytes;
        info.output_bytes = plan->output_bytes;
        (void)rows;
        return imgs_finish_stream(&session->reader, base_req, base_read, &info,
                                  out_info, out_stats);
    }
}

#endif /* QWIMAGE_ENABLE_FORMAT_BMP */

/* ----------------------------------------------------- TIFF decode path --- */

#if QWIMAGE_ENABLE_FORMAT_TIFF
static QwStatus imgs_tiff_decode(QwImagePixelsStreamSession *session,
                                 const QwImagePixelsStreamRequest *request,
                                 const QwImagePixelsStreamPlan *plan,
                                 QwImagePixels *out_image,
                                 QwImagePixelsStreamInfo *out_info,
                                 QwImagePixelsStats *out_stats)
{
    QwTiffStreamOptions to;
    QwTiffStreamStats ts;
    uint64_t base_req = session->reader.bytes_requested;
    uint64_t base_read = session->reader.bytes_read;
    size_t out_bytes = (size_t)plan->output_bytes;
    uint8_t *out;
    QwStatus st;

    if (request->orientation == QWIMAGE_ORIENTATION_POLICY_AUTO &&
        session->tiff != NULL && plan->orientation_applied >= 2u) {
        QwTiffStreamProbe tp;
        uint32_t orientation;
        ImgsOrientCodec oc;
        uint32_t page = imgs_tiff_page(request);
        size_t stored_bytes;
        uint8_t *stored;
        uint8_t *display;
        memset(&tp, 0, sizeof(tp));
        if (session->have_tiff_probe && page == session->tiff_probe_page) {
            tp = session->tiff_probe;
        } else {
            QwTiffStreamOptions po;
            imgs_tiff_options(&po, &session->reader, 1);
            po.page_index = page;
            if (qwtiff_stream_probe(&po, &tp) != QW_STATUS_OK) {
                return QW_STATUS_ERR_FORMAT;
            }
        }
        orientation = tp.orientation;
        if (orientation < 2u ||
            !imgs_orient_auto(request, orientation, tp.width, tp.height,
                              &oc)) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        stored_bytes = (size_t)oc.out_width * (size_t)oc.out_height * 4u;
        if (stored_bytes == 0u) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        stored = (uint8_t *)malloc(stored_bytes);
        if (stored == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        imgs_tiff_options(&to, &session->reader, 0);
        /* In rational AUTO mode the reversed axes need display-space
         * nearest tie-breaking so orienting the stored tile matches the
         * display-nearest reference exactly. */
#ifdef QW_TIFF_STREAM_FLAG_DISPLAY_RATIONAL
        if (oc.sampling == 2u) {
            to.flags |= QW_TIFF_STREAM_FLAG_DISPLAY_RATIONAL;
        }
#endif
        to.page_index = page;
        to.x = oc.x;
        to.y = oc.y;
        to.width = oc.width;
        to.height = oc.height;
        to.out_width = oc.out_width;
        to.out_height = oc.out_height;
        to.sampling = oc.sampling;
        to.scale_num = oc.scale_num;
        to.scale_den = oc.scale_den;
        to.scale_origin_x = oc.scale_origin_x;
        to.scale_origin_y = oc.scale_origin_y;
        to.max_output_bytes = request->max_output_bytes;
        to.max_working_bytes = request->max_working_bytes;
        to.cancel = request->cancel;
        to.cancel_user = request->cancel_context;
        memset(&ts, 0, sizeof(ts));
        st = qwtiff_stream_session_decode(session->tiff, &to, stored,
                                          stored_bytes, &ts);
        if (st != QW_STATUS_OK) {
            free(stored);
            if (out_info != NULL) {
                out_info->fallback = imgs_tiff_fallback(ts.fallback);
            }
            return st;
        }
        out_bytes = (size_t)plan->output_bytes;
        display = (uint8_t *)malloc(out_bytes != 0u ? out_bytes : 1u);
        if (display == NULL) {
            free(stored);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        imgs_orient_tile(stored, oc.out_width, oc.out_height, orientation,
                         display);
        free(stored);
        out_image->pixels = display;
        out_image->width = plan->out_width;
        out_image->height = plan->out_height;
        out_image->stride = (size_t)plan->out_width * 4u;
        out_image->size = out_bytes;
        out_image->format = QWIMAGE_PIXEL_RGBA32;
        {
            QwImagePixelsStreamInfo info;
            memset(&info, 0, sizeof(info));
            info.path = ts.path != 0u ? ts.path
                                      : QWIMAGE_REGION_PATH_NATIVE_REGION;
            info.fallback = QWIMAGE_STREAM_FALLBACK_NONE;
            info.source_width = oc.display_width;
            info.source_height = oc.display_height;
            info.x = request->x;
            info.y = request->y;
            info.width = request->width;
            info.height = request->height;
            info.out_width = plan->out_width;
            info.out_height = plan->out_height;
            info.orientation_applied = orientation;
            info.colour_policy = 0u;
            info.rows_scanned = ts.source_rows_scanned;
            info.source_pixels_scanned = ts.source_pixels_scanned;
            info.working_bytes = ts.working_bytes + out_bytes;
            info.output_bytes = out_bytes;
            info.index_bytes = ts.index_bytes;
            info.index_limit_bytes = qwtiff_stream_index_limit_bytes();
            info.session_bytes = qwtiff_stream_session_fixed_bytes() +
                                 IMGS_SESSION_OVERHEAD;
            return imgs_finish_stream(&session->reader, base_req, base_read,
                                      &info, out_info, out_stats);
        }
    }

    imgs_tiff_options(&to, &session->reader, 0);
    to.page_index = imgs_tiff_page(request);
    to.x = request->x;
    to.y = request->y;
    to.width = request->width;
    to.height = request->height;
    to.out_width = plan->out_width;
    to.out_height = plan->out_height;
    to.sampling = request->sampling == 2u ? 2u : 1u;
    to.scale_num = request->scale_num;
    to.scale_den = request->scale_den;
    to.scale_origin_x = request->scale_origin_x;
    to.scale_origin_y = request->scale_origin_y;
    to.max_output_bytes = request->max_output_bytes;
    to.max_working_bytes = request->max_working_bytes;
    to.cancel = request->cancel;
    to.cancel_user = request->cancel_context;

    out = (uint8_t *)malloc(out_bytes != 0u ? out_bytes : 1u);
    if (out == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(&ts, 0, sizeof(ts));
    if (session->tiff != NULL) {
        st = qwtiff_stream_session_decode(session->tiff, &to, out, out_bytes,
                                          &ts);
    } else {
        st = qwtiff_decode_region_stream(to.page_index, &to, out, out_bytes,
                                         &ts);
    }
    if (st != QW_STATUS_OK) {
        free(out);
        if (out_info != NULL) {
            out_info->fallback = imgs_tiff_fallback(ts.fallback);
        }
        return st;
    }
    out_image->pixels = out;
    out_image->width = ts.output_width != 0u ? ts.output_width
                                             : plan->out_width;
    out_image->height = ts.output_height != 0u ? ts.output_height
                                               : plan->out_height;
    out_image->stride = (size_t)out_image->width * 4u;
    out_image->size = out_bytes;
    out_image->format = QWIMAGE_PIXEL_RGBA32;
    {
        QwImagePixelsStreamInfo info;
        memset(&info, 0, sizeof(info));
        info.path = ts.path != 0u ? ts.path
                                  : QWIMAGE_REGION_PATH_NATIVE_REGION;
        info.fallback = QWIMAGE_STREAM_FALLBACK_NONE;
        info.source_width = ts.source_width;
        info.source_height = ts.source_height;
        info.x = request->x;
        info.y = request->y;
        info.width = request->width;
        info.height = request->height;
        info.out_width = out_image->width;
        info.out_height = out_image->height;
        info.orientation_applied = 0u;
        info.colour_policy = 0u;
        info.rows_scanned = ts.source_rows_scanned;
        info.source_pixels_scanned = ts.source_pixels_scanned;
        info.working_bytes = ts.working_bytes;
        info.output_bytes = ts.output_bytes;
        info.index_bytes = ts.index_bytes;
        info.index_limit_bytes = qwtiff_stream_index_limit_bytes();
        info.session_bytes = qwtiff_stream_session_fixed_bytes() +
                             IMGS_SESSION_OVERHEAD;
        return imgs_finish_stream(&session->reader, base_req, base_read, &info,
                                  out_info, out_stats);
    }
}

#endif /* QWIMAGE_ENABLE_FORMAT_TIFF */

/* ----------------------------------------------------- JPEG decode path --- */

#if QWIMAGE_ENABLE_FORMAT_JPG
static QwStatus imgs_jpeg_decode(QwImagePixelsStreamSession *session,
                                 const QwImagePixelsStreamRequest *request,
                                 const QwImagePixelsStreamPlan *plan,
                                 QwImagePixels *out_image,
                                 QwImagePixelsStreamInfo *out_info,
                                 QwImagePixelsStats *out_stats)
{
    QwJpegStreamOptions jo;
    QwJpegStreamStats js;
    uint64_t base_req = session->reader.bytes_requested;
    uint64_t base_read = session->reader.bytes_read;
    size_t out_bytes = (size_t)plan->output_bytes;
    uint8_t *out;
    QwStatus st;

    if (request->orientation == QWIMAGE_ORIENTATION_POLICY_AUTO &&
        session->jpeg != NULL && session->info.orientation >= 2u &&
        session->info.orientation_applied == 0u) {
        ImgsOrientCodec oc;
        uint32_t orientation = session->info.orientation;
        size_t stored_bytes;
        uint8_t *stored;
        uint8_t *display;
        if (!imgs_orient_auto(request, orientation, session->info.width,
                              session->info.height, &oc)) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        stored_bytes = (size_t)oc.out_width * (size_t)oc.out_height * 4u;
        if (stored_bytes == 0u) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        stored = (uint8_t *)malloc(stored_bytes);
        if (stored == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        imgs_jpeg_options(&jo, &session->reader, 0);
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
        jo.max_output_bytes = request->max_output_bytes;
        jo.max_working_bytes = request->max_working_bytes;
        jo.cancel = request->cancel;
        jo.cancel_user = request->cancel_context;
        memset(&js, 0, sizeof(js));
        st = qwjpeg_stream_session_decode(session->jpeg, &jo, stored,
                                          stored_bytes, &js);
        if (st != QW_STATUS_OK) {
            free(stored);
            if (out_info != NULL) {
                out_info->fallback = imgs_jpeg_fallback(js.fallback);
            }
            return st;
        }
        out_bytes = (size_t)plan->output_bytes;
        display = (uint8_t *)malloc(out_bytes != 0u ? out_bytes : 1u);
        if (display == NULL) {
            free(stored);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        imgs_orient_tile(stored, oc.out_width, oc.out_height, orientation,
                         display);
        free(stored);
        out_image->pixels = display;
        out_image->width = plan->out_width;
        out_image->height = plan->out_height;
        out_image->stride = (size_t)plan->out_width * 4u;
        out_image->size = out_bytes;
        out_image->format = QWIMAGE_PIXEL_RGBA32;
        {
            QwImagePixelsStreamInfo info;
            memset(&info, 0, sizeof(info));
            info.path = QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN;
            info.fallback = QWIMAGE_STREAM_FALLBACK_NONE;
            info.source_width = oc.display_width;
            info.source_height = oc.display_height;
            info.x = request->x;
            info.y = request->y;
            info.width = request->width;
            info.height = request->height;
            info.out_width = plan->out_width;
            info.out_height = plan->out_height;
            info.orientation_applied = orientation;
            info.colour_policy = 0u;
            info.rows_scanned = js.source_rows_scanned;
            info.source_pixels_scanned = js.source_pixels_scanned;
            info.working_bytes = js.working_bytes + out_bytes;
            info.output_bytes = out_bytes;
            info.index_bytes = js.index_bytes;
            info.index_limit_bytes = qwjpeg_stream_index_limit_bytes();
            info.session_bytes = qwjpeg_stream_session_fixed_bytes() +
                                 IMGS_SESSION_OVERHEAD;
            info.resume_first_row = js.resume_first_row;
            info.resumed = js.resumed;
            info.checkpoints = js.checkpoints;
            return imgs_finish_stream(&session->reader, base_req, base_read,
                                      &info, out_info, out_stats);
        }
    }

    imgs_jpeg_options(&jo, &session->reader, 0);
    jo.x = request->x;
    jo.y = request->y;
    jo.width = request->width;
    jo.height = request->height;
    jo.out_width = plan->out_width;
    jo.out_height = plan->out_height;
    jo.sampling = request->sampling == 2u ? 2u : 1u;
    jo.scale_num = request->scale_num;
    jo.scale_den = request->scale_den;
    jo.scale_origin_x = request->scale_origin_x;
    jo.scale_origin_y = request->scale_origin_y;
    jo.max_output_bytes = request->max_output_bytes;
    jo.max_working_bytes = request->max_working_bytes;
    jo.cancel = request->cancel;
    jo.cancel_user = request->cancel_context;

    out = (uint8_t *)malloc(out_bytes != 0u ? out_bytes : 1u);
    if (out == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(&js, 0, sizeof(js));
    if (session->jpeg != NULL) {
        st = qwjpeg_stream_session_decode(session->jpeg, &jo, out, out_bytes,
                                          &js);
    } else {
        st = qwjpeg_decode_region_stream(&jo, out, out_bytes, &js);
    }
    if (st != QW_STATUS_OK) {
        free(out);
        if (out_info != NULL) {
            out_info->fallback = imgs_jpeg_fallback(js.fallback);
        }
        return st;
    }
    out_image->pixels = out;
    out_image->width = js.out_width != 0u ? js.out_width : plan->out_width;
    out_image->height = js.out_height != 0u ? js.out_height
                                            : plan->out_height;
    out_image->stride = (size_t)out_image->width * 4u;
    out_image->size = out_bytes;
    out_image->format = QWIMAGE_PIXEL_RGBA32;
    {
        QwImagePixelsStreamInfo info;
        memset(&info, 0, sizeof(info));
        info.path = QWIMAGE_REGION_PATH_SEQUENTIAL_SCAN;
        info.fallback = QWIMAGE_STREAM_FALLBACK_NONE;
        info.source_width = js.source_width;
        info.source_height = js.source_height;
        info.x = request->x;
        info.y = request->y;
        info.width = request->width;
        info.height = request->height;
        info.out_width = out_image->width;
        info.out_height = out_image->height;
        info.orientation_applied = 0u;
        info.colour_policy = 0u;
        info.rows_scanned = js.source_rows_scanned;
        info.source_pixels_scanned = js.source_pixels_scanned;
        info.working_bytes = js.working_bytes;
        info.output_bytes = js.output_bytes;
        info.index_bytes = js.index_bytes;
        info.index_limit_bytes = qwjpeg_stream_index_limit_bytes();
        info.session_bytes = qwjpeg_stream_session_fixed_bytes() +
                             IMGS_SESSION_OVERHEAD;
        info.resume_first_row = js.resume_first_row;
        info.resumed = js.resumed;
        info.checkpoints = js.checkpoints;
        return imgs_finish_stream(&session->reader, base_req, base_read, &info,
                                  out_info, out_stats);
    }
}

#endif /* QWIMAGE_ENABLE_FORMAT_JPG */

/* -------------------------------------------------------- public plan ----- */

static QwStatus imgs_plan_other(const QwImagePixelsStreamPlan *plan,
                                uint32_t fallback,
                                QwImagePixelsStreamPlan *out)
{
    *out = *plan;
    out->struct_size = sizeof(*out);
    out->supported = 0u;
    out->fallback = fallback;
    out->path = 0u;
    out->working_bytes = 0u;
    out->session_bytes = 0u;
    out->index_limit_bytes = 0u;
    out->index_bytes = 0u;
    out->output_bytes = 0u;
    return QW_STATUS_OK;
}

void qwimage_pixels_stream_plan_init(QwImagePixelsStreamPlan *plan)
{
    imgs_plan_reset(plan);
}

QwStatus qwimage_pixels_stream_plan_from(
    QwImagePixelsReader *reader, QwImagePixelsStreamSession *session,
    const QwImagePixelsStreamRequest *request,
    QwImagePixelsStreamPlan *out_plan)
{
    QwImagePixelsReader *r;
    QwImagePixelsStreamPlan plan;
    uint32_t format;
    uint32_t fallback = QWIMAGE_STREAM_FALLBACK_NONE;

    if (out_plan == NULL || !imgs_request_valid(request)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    imgs_plan_reset(out_plan);
    imgs_plan_reset(&plan);
    if (session != NULL) {
        r = &session->reader;
        format = session->format;
    } else {
        uint8_t prefix[IMGS_FULL_PROBE_PREFIX];
        if (!imgs_reader_valid(reader)) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        r = reader;
        if (imgs_probe_read(r, 0u, prefix, sizeof(prefix)) != QW_STATUS_OK) {
            return QW_STATUS_ERR_FORMAT;
        }
#if QWIMAGE_ENABLE_FORMAT_PNG
        if (memcmp(prefix, "\x89PNG\r\n\x1a\n", 8u) == 0) {
            format = IMGS_FORMAT_PNG;
        } else
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
        if (prefix[0] == 'B' && prefix[1] == 'M') {
            format = IMGS_FORMAT_BMP;
        } else
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
        if (prefix[0] == 0xffu && prefix[1] == 0xd8u) {
            format = IMGS_FORMAT_JPEG;
        } else
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
        if ((prefix[0] == 'I' && prefix[1] == 'I' &&
                    prefix[2] == 42u && prefix[3] == 0u) ||
                   (prefix[0] == 'M' && prefix[1] == 'M' &&
                    prefix[2] == 0u && prefix[3] == 42u) ||
                   (prefix[0] == 'I' && prefix[1] == 'I' &&
                    prefix[2] == 43u && prefix[3] == 0u) ||
                   (prefix[0] == 'M' && prefix[1] == 'M' &&
                    prefix[2] == 0u && prefix[3] == 43u)) {
            format = IMGS_FORMAT_TIFF;
        } else
#endif
        {
            format = IMGS_FORMAT_OTHER;
        }
    }
#if QWIMAGE_ENABLE_FORMAT_PNG
    if (format == IMGS_FORMAT_PNG) {
        QwPngStreamOptions popts;
        QwPngStreamProbe local_probe;
        const QwPngStreamProbe *probe = NULL;
        const QwImagePixelsInfo *info = NULL;
        QwStatus st;
        if (session != NULL && session->have_png_probe) {
            probe = &session->png_probe;
            info = &session->info;
        } else {
            imgs_png_options(&popts, r, 1);
            memset(&local_probe, 0, sizeof(local_probe));
            st = qwpng_stream_probe(&popts, &local_probe);
            if (st != QW_STATUS_OK) {
                return st;
            }
            probe = &local_probe;
        }
        st = imgs_png_plan(r, session, probe, info, request, &plan);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (!plan.supported) {
            plan.session_bytes = 0u;
            plan.index_limit_bytes = 0u;
            plan.index_bytes = 0u;
            plan.working_bytes = 0u;
            plan.output_bytes = 0u;
            plan.cold_rows_scanned = 0u;
            plan.warm_rows_scanned = 0u;
        }
        *out_plan = plan;
        out_plan->struct_size = sizeof(*out_plan);
        return QW_STATUS_OK;
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    if (format == IMGS_FORMAT_BMP) {
        QwBmpStreamInfo header;
        QwStatus st;
        if (session != NULL && session->have_bmp) {
            header = session->bmp;
        } else {
            st = imgs_bmp_load_header(r, &header, 1);
            if (st != QW_STATUS_OK) {
                return st;
            }
        }
        plan.source_width = header.width;
        plan.source_height = header.height;
        plan.x = request->x;
        plan.y = request->y;
        plan.width = request->width;
        plan.height = request->height;
        imgs_fill_fallback_cost(&plan, header.width, header.height,
                                header.bytes_per_pixel, 8u, r->size);
        if (!header.streamable) {
            return imgs_plan_other(&plan, QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE,
                                   out_plan);
        }
        st = imgs_bmp_plan(&header, request, &plan);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (!plan.supported) {
            return imgs_plan_other(&plan,
                                   QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE,
                                   out_plan);
        }
        *out_plan = plan;
        out_plan->struct_size = sizeof(*out_plan);
        return QW_STATUS_OK;
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (format == IMGS_FORMAT_TIFF) {
        QwStatus st = imgs_tiff_plan(r, session, request, &plan);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (!plan.supported) {
            plan.session_bytes = 0u;
            plan.index_limit_bytes = 0u;
            plan.index_bytes = 0u;
            plan.working_bytes = 0u;
            plan.output_bytes = 0u;
            plan.cold_rows_scanned = 0u;
            plan.warm_rows_scanned = 0u;
        }
        *out_plan = plan;
        out_plan->struct_size = sizeof(*out_plan);
        return QW_STATUS_OK;
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    if (format == IMGS_FORMAT_JPEG) {
        QwStatus st = imgs_jpeg_plan(r, session, request, &plan);
        if (st != QW_STATUS_OK) {
            return st;
        }
        if (!plan.supported) {
            plan.session_bytes = 0u;
            plan.index_limit_bytes = 0u;
            plan.index_bytes = 0u;
            plan.working_bytes = 0u;
            plan.output_bytes = 0u;
            plan.cold_rows_scanned = 0u;
            plan.warm_rows_scanned = 0u;
        }
        *out_plan = plan;
        out_plan->struct_size = sizeof(*out_plan);
        return QW_STATUS_OK;
    }
#endif
    /* Other formats: fallback.  With a session the header metadata is
     * cached; otherwise only the format tag is known. */
    if (session != NULL) {
        plan.source_width = session->info.width;
        plan.source_height = session->info.height;
        if (plan.source_width != 0u && plan.source_height != 0u) {
            imgs_fill_fallback_cost(&plan, plan.source_width,
                                    plan.source_height,
                                    session->info.channels != 0u
                                        ? session->info.channels
                                        : 4u,
                                    session->info.bit_depth != 0u
                                        ? session->info.bit_depth
                                        : 8u,
                                    r->size);
        }
        if (session->info.frame_count != 1u ||
            session->info.orientation >= 2u) {
            fallback = session->info.orientation >= 2u
                           ? QWIMAGE_STREAM_FALLBACK_ORIENTATION
                           : QWIMAGE_STREAM_FALLBACK_FRAME_KIND;
        } else {
            fallback = QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE;
        }
    } else {
        fallback = QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE;
    }
    return imgs_plan_other(&plan, fallback, out_plan);
}

/* ------------------------------------------------------- public session --- */

uint64_t qwimage_pixels_stream_session_bytes(
    const QwImagePixelsStreamSession *session)
{
    if (session == NULL) {
        return 0u;
    }
    return session->fixed_bytes;
}

QwStatus qwimage_pixels_stream_session_create(
    QwImagePixelsReader *reader, QwImagePixelsStreamSession **out_session)
{
    QwImagePixelsStreamSession *s;
    QwStatus st;

    if (out_session == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_session = NULL;
    if (!imgs_reader_valid(reader)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    s = (QwImagePixelsStreamSession *)calloc(1u, sizeof(*s));
    if (s == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    s->reader = *reader;
    s->reader.struct_size = sizeof(QwImagePixelsReader);
    s->fixed_bytes = (uint64_t)((sizeof(*s) + 63u) & ~(size_t)63u);
    st = qwimage_pixels_info_from(&s->reader, &s->info);
    if (st != QW_STATUS_OK) {
        free(s);
        return st;
    }
#if QWIMAGE_ENABLE_FORMAT_PNG
    if (strcmp(s->info.format, "png") == 0 ||
        strcmp(s->info.format, "apng") == 0) {
        s->format = IMGS_FORMAT_PNG;
    } else
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    if (strcmp(s->info.format, "bmp") == 0) {
        s->format = IMGS_FORMAT_BMP;
    } else
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    if (strcmp(s->info.format, "jpg") == 0) {
        s->format = IMGS_FORMAT_JPEG;
    } else
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (strcmp(s->info.format, "tiff") == 0) {
        s->format = IMGS_FORMAT_TIFF;
    } else
#endif
    {
        s->format = IMGS_FORMAT_OTHER;
    }
#if QWIMAGE_ENABLE_FORMAT_PNG
    if (s->format == IMGS_FORMAT_PNG) {
        QwPngStreamOptions popts;
        imgs_png_options(&popts, &s->reader, 0);
        memset(&s->png_probe, 0, sizeof(s->png_probe));
        if (s->info.detect == QWIMAGE_DETECT_SUPPORTED &&
            s->info.frame_count == 1u &&
            s->info.sequence_kind == (uint8_t)QWIMAGE_SEQUENCE_SINGLE &&
            s->info.orientation < 2u && s->info.orientation_applied == 0u) {
            st = qwpng_stream_session_create(&popts, &s->png);
            if (st == QW_STATUS_OK) {
                s->fixed_bytes += qwpng_stream_session_fixed_bytes();
                s->png_probe.width = s->info.width;
                s->png_probe.height = s->info.height;
                s->png_probe.bit_depth = s->info.bit_depth;
                s->png_probe.channels = s->info.channels;
                s->png_probe.working_bytes = qwpng_stream_working_bytes(
                    s->info.width, s->info.height, s->info.channels,
                    s->info.bit_depth);
                s->png_probe.session_fixed_bytes =
                    qwpng_stream_session_fixed_bytes();
                s->png_probe.index_limit_bytes = qwpng_stream_index_limit_bytes();
                s->have_png_probe = 1;
            } else if (st == QW_STATUS_ERR_UNSUPPORTED) {
                QwPngStreamProbe probe;
                imgs_png_options(&popts, &s->reader, 0);
                memset(&probe, 0, sizeof(probe));
                if (qwpng_stream_probe(&popts, &probe) == QW_STATUS_OK) {
                    s->png_probe = probe;
                    s->have_png_probe = 1;
                    s->png_fallback = probe.interlace != 0u
                                          ? QWIMAGE_STREAM_FALLBACK_INTERLACED
                                          : (probe.animated != 0u
                                                 ? QWIMAGE_STREAM_FALLBACK_FRAME_KIND
                                                 : QWIMAGE_STREAM_FALLBACK_UNSUPPORTED);
                } else {
                    s->png_fallback = QWIMAGE_STREAM_FALLBACK_UNSUPPORTED;
                }
            } else {
                free(s);
                return st;
            }
        } else {
            s->png_fallback = (s->info.orientation >= 2u ||
                               s->info.orientation_applied != 0u)
                                  ? QWIMAGE_STREAM_FALLBACK_ORIENTATION
                                  : QWIMAGE_STREAM_FALLBACK_FRAME_KIND;
        }
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    if (s->format == IMGS_FORMAT_BMP) {
        st = imgs_bmp_load_header(&s->reader, &s->bmp, 0);
        if (st == QW_STATUS_OK) {
            s->have_bmp = 1;
        }
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (s->format == IMGS_FORMAT_TIFF) {
        QwTiffStreamOptions to;
        imgs_tiff_options(&to, &s->reader, 0);
        to.page_index = 0u;
        st = qwtiff_stream_session_create(&to, &s->tiff);
        if (st == QW_STATUS_OK && s->tiff != NULL) {
            s->fixed_bytes += qwtiff_stream_session_fixed_bytes();
        } else {
            s->tiff = NULL;
        }
        memset(&s->tiff_probe, 0, sizeof(s->tiff_probe));
        if (qwtiff_stream_probe(&to, &s->tiff_probe) == QW_STATUS_OK) {
            s->have_tiff_probe = 1;
            s->tiff_probe_page = 0u;
        }
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    if (s->format == IMGS_FORMAT_JPEG) {
        QwJpegStreamOptions jo;
        imgs_jpeg_options(&jo, &s->reader, 0);
        st = qwjpeg_stream_session_create(&jo, &s->jpeg);
        if (st == QW_STATUS_OK && s->jpeg != NULL) {
            s->fixed_bytes += qwjpeg_stream_session_fixed_bytes();
        } else {
            s->jpeg = NULL;
        }
        memset(&s->jpeg_probe, 0, sizeof(s->jpeg_probe));
        jo.x = 0u;
        jo.y = 0u;
        jo.width = 1u;
        jo.height = 1u;
        jo.out_width = 1u;
        jo.out_height = 1u;
        jo.sampling = 1u;
        if (qwjpeg_stream_probe(&jo, &s->jpeg_probe) == QW_STATUS_OK) {
            s->have_jpeg_probe = 1;
        }
    }
#endif
    *out_session = s;
    return QW_STATUS_OK;
}

void qwimage_pixels_stream_session_release(QwImagePixelsStreamSession *session)
{
    if (session == NULL) {
        return;
    }
#if QWIMAGE_ENABLE_FORMAT_PNG
    if (session->png != NULL) {
        qwpng_stream_session_close(session->png);
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (session->tiff != NULL) {
        qwtiff_stream_session_close(session->tiff);
    }
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    if (session->jpeg != NULL) {
        qwjpeg_stream_session_close(session->jpeg);
    }
#endif
    free(session);
}

QwStatus qwimage_pixels_stream_session_decode(
    QwImagePixelsStreamSession *session,
    const QwImagePixelsStreamRequest *request, QwImagePixels *out_image,
    QwImagePixelsStreamInfo *out_info, QwImagePixelsStats *out_stats)
{
    QwImagePixelsStreamPlan plan;
    QwStatus st;

    if (out_image != NULL) {
        memset(out_image, 0, sizeof(*out_image));
    }
    imgs_info_reset(out_info);
    imgs_stats_reset(out_stats);
    if (session == NULL || !imgs_request_valid(request) || out_image == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    st = qwimage_pixels_stream_plan_from(&session->reader, session, request,
                                         &plan);
    if (st != QW_STATUS_OK) {
        return st;
    }
    if (!plan.supported) {
        if (out_info != NULL) {
            out_info->fallback = plan.fallback;
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (request->max_working_bytes != 0u &&
        plan.working_bytes > request->max_working_bytes) {
        if (out_info != NULL) {
            out_info->fallback = QWIMAGE_STREAM_FALLBACK_BUDGET_WORKING;
        }
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (request->max_output_bytes != 0u &&
        plan.output_bytes > request->max_output_bytes) {
        if (out_info != NULL) {
            out_info->fallback = QWIMAGE_STREAM_FALLBACK_BUDGET_OUTPUT;
        }
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
#if QWIMAGE_ENABLE_FORMAT_PNG
    if (session->format == IMGS_FORMAT_PNG) {
        if (session->png == NULL) {
            if (out_info != NULL) {
                out_info->fallback = session->png_fallback;
            }
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        st = imgs_png_decode(session, request, &plan, out_image, out_info,
                             out_stats);
    } else
#endif
#if QWIMAGE_ENABLE_FORMAT_BMP
    if (session->format == IMGS_FORMAT_BMP) {
        st = imgs_bmp_decode(session, request, &plan, out_image, out_info,
                             out_stats);
    } else
#endif
#if QWIMAGE_ENABLE_FORMAT_TIFF
    if (session->format == IMGS_FORMAT_TIFF) {
        st = imgs_tiff_decode(session, request, &plan, out_image, out_info,
                              out_stats);
    } else
#endif
#if QWIMAGE_ENABLE_FORMAT_JPG
    if (session->format == IMGS_FORMAT_JPEG) {
        st = imgs_jpeg_decode(session, request, &plan, out_image, out_info,
                              out_stats);
    } else
#endif
    {
        if (out_info != NULL) {
            out_info->fallback = plan.fallback;
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (st != QW_STATUS_OK && out_info != NULL && out_info->fallback == 0u) {
        imgs_map_status(st, &out_info->fallback, request, plan.working_bytes,
                        plan.output_bytes);
    }
    return st;
}
