/* ALG3 Image Phase B B2: arbitrary-angle edit rotation (ImgProc-backed). */
#include "quirewise/image/edit.h"

#include "quirewise/imgproc/imgproc.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct QwImageEditResource {
    uint32_t refcount;
    char id[QWIMAGE_EDIT_ID_MAX];
    uint32_t width;
    uint32_t height;
    size_t size;
    uint8_t *rgba;
} QwImageEditResource;

typedef struct QwImageEditPlacement {
    char id[QWIMAGE_EDIT_ID_MAX];
    QwImageEditResource *resource;
    int64_t x;
    int64_t y;
    int64_t order;
} QwImageEditPlacement;

typedef struct QwImageEditState {
    uint32_t refcount;
    char canvas_id[QWIMAGE_EDIT_ID_MAX];
    uint32_t width;
    uint32_t height;
    uint32_t placement_count;
    QwImageEditPlacement *placements;
    uint32_t source_format;
    uint32_t exif_orientation;
    uint32_t metadata_discarded;
} QwImageEditState;

typedef struct QwImageEditResourceMapEntry {
    const QwImageEditResource *source;
    QwImageEditResource *created;
} QwImageEditResourceMapEntry;

struct QwImageEdit {
    QwImageEditOptions limits;
    QwImageEditState *current;
    QwImageEditState **undo;
    uint32_t undo_count;
    uint32_t undo_capacity;
};

static void edit_copy_id(char *destination, const char *source)
{
    size_t length;

    if (destination == NULL) {
        return;
    }
    if (source == NULL) {
        destination[0] = '\0';
        return;
    }
    length = strlen(source);
    if (length >= (size_t)QWIMAGE_EDIT_ID_MAX) {
        length = (size_t)QWIMAGE_EDIT_ID_MAX - 1u;
    }
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static int edit_geometry_ok(const QwImageEditOptions *limits,
                            uint32_t width, uint32_t height)
{
    if (width == 0u || height == 0u) {
        return 0;
    }
    if (width > limits->max_dimension || height > limits->max_dimension) {
        return 0;
    }
    return (uint64_t)width * (uint64_t)height <= limits->max_pixels;
}

static QwImageEditResource *edit_resource_new(const char *id, uint32_t width,
                                              uint32_t height,
                                              uint8_t *rgba_taken)
{
    QwImageEditResource *resource =
        (QwImageEditResource *)malloc(sizeof(*resource));

    if (resource == NULL) {
        return NULL;
    }
    resource->refcount = 1u;
    edit_copy_id(resource->id, id);
    resource->width = width;
    resource->height = height;
    resource->size = (size_t)width * (size_t)height * 4u;
    resource->rgba = rgba_taken;
    return resource;
}

static void edit_resource_ref(QwImageEditResource *resource)
{
    if (resource != NULL) {
        resource->refcount++;
    }
}

static void edit_resource_unref(QwImageEditResource *resource)
{
    if (resource == NULL) {
        return;
    }
    if (resource->refcount > 1u) {
        resource->refcount--;
        return;
    }
    free(resource->rgba);
    resource->rgba = NULL;
    free(resource);
}

static QwImageEditState *edit_state_new(const char *canvas_id,
                                        uint32_t width, uint32_t height)
{
    QwImageEditState *state = (QwImageEditState *)calloc(1u, sizeof(*state));

    if (state == NULL) {
        return NULL;
    }
    state->refcount = 1u;
    edit_copy_id(state->canvas_id, canvas_id);
    state->width = width;
    state->height = height;
    return state;
}

static void edit_state_unref(QwImageEditState *state)
{
    uint32_t index;

    if (state == NULL) {
        return;
    }
    if (state->refcount > 1u) {
        state->refcount--;
        return;
    }
    for (index = 0u; index < state->placement_count; index++) {
        edit_resource_unref(state->placements[index].resource);
        state->placements[index].resource = NULL;
    }
    free(state->placements);
    state->placements = NULL;
    state->placement_count = 0u;
    free(state);
}

static QwStatus edit_undo_push(QwImageEdit *edit, QwImageEditState *previous)
{
    uint32_t depth_limit = (uint32_t)edit->limits.max_undo_depth;

    if (edit->undo_count == edit->undo_capacity) {
        if (edit->undo_count == depth_limit) {
            edit_state_unref(edit->undo[0]);
            if (edit->undo_count > 1u) {
                memmove(edit->undo, edit->undo + 1,
                        (size_t)(edit->undo_count - 1u) *
                            sizeof(QwImageEditState *));
            }
            edit->undo[edit->undo_count - 1u] = previous;
            return QW_STATUS_OK;
        }
        {
            uint32_t new_capacity =
                edit->undo_capacity == 0u ? 8u : edit->undo_capacity * 2u;
            QwImageEditState **grown;

            if (new_capacity > depth_limit) {
                new_capacity = depth_limit;
            }
            if (new_capacity > edit->undo_capacity) {
                grown = (QwImageEditState **)realloc(
                    edit->undo,
                    (size_t)new_capacity * sizeof(QwImageEditState *));
                if (grown == NULL) {
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                edit->undo = grown;
                edit->undo_capacity = new_capacity;
            }
        }
    }
    edit->undo[edit->undo_count++] = previous;
    return QW_STATUS_OK;
}

static QwStatus edit_commit(QwImageEdit *edit, QwImageEditState *next_state)
{
    QwImageEditState *previous = edit->current;
    QwStatus status = edit_undo_push(edit, previous);

    if (status != QW_STATUS_OK) {
        edit_state_unref(next_state);
        return status;
    }
    edit->current = next_state;
    return QW_STATUS_OK;
}

static void edit_map_cleanup(QwImageEditState *next,
                             QwImageEditResourceMapEntry *map,
                             uint32_t map_count)
{
    uint32_t index;

    for (index = 0u; index < map_count; index++) {
        edit_resource_unref(map[index].created);
        map[index].created = NULL;
    }
    free(map);
    edit_state_unref(next);
}

/* ------------------------------------------------------------------------- */
/* Arbitrary-angle rotation                                                   */
/* ------------------------------------------------------------------------- */

void qwimage_edit_rotate_angle_options_init(
    QwImageEditRotateAngleOptions *options)
{
    if (options == NULL) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

static QwStatus edit_map_imgproc_status(QwiStatus status)
{
    switch (status) {
        case QWI_OK:
            return QW_STATUS_OK;
        case QWI_ERR_INVALID_ARGUMENT:
        case QWI_ERR_NONFINITE:
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        case QWI_ERR_UNSUPPORTED:
            return QW_STATUS_ERR_UNSUPPORTED;
        case QWI_ERR_OUT_OF_MEMORY:
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        case QWI_ERR_CANCELLED:
            return QW_STATUS_ERR_CANCELLED;
        case QWI_ERR_RESOURCE_LIMIT:
        case QWI_ERR_WORKSPACE:
        case QWI_ERR_OVERFLOW:
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        case QWI_ERR_ALIAS:
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        case QWI_ERR_INTERNAL:
        default:
            return QW_STATUS_ERR_INTERNAL;
    }
}

QwStatus qwimage_edit_rotate_angle(
    QwImageEdit *edit, double angle_degrees,
    const QwImageEditRotateAngleOptions *options)
{
    QwImageEditState *current;
    QwImageEditState *next = NULL;
    QwImageEditResourceMapEntry *map = NULL;
    uint32_t map_count = 0u;
    uint32_t new_width;
    uint32_t new_height;
    uint32_t index;
    double normalized;
    double radians;
    double cosv;
    double sinv;
    int64_t turns;
    uint64_t produced = 0u;
    QwiSampleMode mode = QWI_SAMPLE_BILINEAR;
    QwStatus status;

    if (edit == NULL || !isfinite(angle_degrees)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL) {
        if ((options->struct_size != 0u &&
             options->struct_size != sizeof(*options)) ||
            options->flags != 0u || options->reserved64[0] != 0u ||
            options->reserved64[1] != 0u) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        switch (options->sampling) {
            case 0u:
            case QWIMAGE_EDIT_ROTATE_BILINEAR:
                mode = QWI_SAMPLE_BILINEAR;
                break;
            case QWIMAGE_EDIT_ROTATE_NEAREST:
                mode = QWI_SAMPLE_NEAREST;
                break;
            case QWIMAGE_EDIT_ROTATE_AREA:
                mode = QWI_SAMPLE_AREA;
                break;
            default:
                return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
    }

    normalized = fmod(angle_degrees, 360.0);
    if (normalized < 0.0) {
        normalized += 360.0;
    }
    turns = (int64_t)llround(normalized / 90.0);
    if (fabs(normalized - (double)turns * 90.0) <= 1e-9) {
        int quarter = (int)(turns % 4);
        if (quarter == 0) {
            return QW_STATUS_OK; /* documented no-op, no revision */
        }
        return qwimage_edit_rotate(edit, (uint32_t)quarter);
    }

    current = edit->current;
    {
        QwiStatus image_status = qwimg_scan_rotate_bounds(
            current->width, current->height, normalized, &new_width,
            &new_height);
        if (image_status != QWI_OK) {
            return edit_map_imgproc_status(image_status);
        }
    }
    if (!edit_geometry_ok(&edit->limits, new_width, new_height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    radians = normalized * (3.14159265358979323846 / 180.0);
    cosv = cos(radians);
    sinv = sin(radians);

    next = edit_state_new(current->canvas_id, new_width, new_height);
    if (next == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    next->source_format = current->source_format;
    next->exif_orientation = current->exif_orientation;
    next->metadata_discarded = current->metadata_discarded;
    if (current->placement_count > 0u) {
        next->placements = (QwImageEditPlacement *)calloc(
            (size_t)current->placement_count, sizeof(QwImageEditPlacement));
        map = (QwImageEditResourceMapEntry *)calloc(
            (size_t)current->placement_count,
            sizeof(QwImageEditResourceMapEntry));
        if (next->placements == NULL || map == NULL) {
            edit_map_cleanup(next, map, 0u);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }

    for (index = 0u; index < current->placement_count; index++) {
        const QwImageEditPlacement *old = &current->placements[index];
        const QwImageEditResource *resource = old->resource;
        QwImageEditResource *rotated = NULL;
        QwImageEditPlacement *placed;
        uint32_t search;

        for (search = 0u; search < map_count; search++) {
            if (map[search].source == resource) {
                rotated = map[search].created;
                break;
            }
        }
        if (rotated == NULL) {
            uint32_t rw = 0u;
            uint32_t rh = 0u;
            size_t out_size;
            uint8_t *pixels;
            QwiView sv;
            QwiView dv;
            QwiRotateParams params;
            QwiOptions qo;
            QwiDiagnostic diag;
            QwiStatus image_status;

            image_status = qwimg_scan_rotate_bounds(
                resource->width, resource->height, normalized, &rw, &rh);
            if (image_status != QWI_OK) {
                edit_map_cleanup(next, map, map_count);
                return edit_map_imgproc_status(image_status);
            }
            if (rw == 0u || rh == 0u ||
                rw > edit->limits.max_dimension ||
                rh > edit->limits.max_dimension ||
                (uint64_t)rw * (uint64_t)rh > edit->limits.max_pixels) {
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_RESOURCE_LIMIT;
            }
            out_size = (size_t)rw * (size_t)rh * 4u;
            if (options != NULL && options->max_output_bytes != 0u &&
                (uint64_t)out_size >
                    options->max_output_bytes - produced) {
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_RESOURCE_LIMIT;
            }
            pixels = (uint8_t *)calloc(1u, out_size);
            if (pixels == NULL) {
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            memset(&sv, 0, sizeof(sv));
            sv.data = resource->rgba;
            sv.stride = (size_t)resource->width * 4u;
            sv.size = resource->size;
            sv.width = resource->width;
            sv.height = resource->height;
            sv.channels = 4u;
            sv.type = QWI_TYPE_U8;
            sv.alpha = QWI_ALPHA_STRAIGHT;
            memset(&dv, 0, sizeof(dv));
            dv.data = pixels;
            dv.stride = (size_t)rw * 4u;
            dv.size = out_size;
            dv.width = rw;
            dv.height = rh;
            dv.channels = 4u;
            dv.type = QWI_TYPE_U8;
            dv.alpha = QWI_ALPHA_STRAIGHT;
            memset(&params, 0, sizeof(params));
            params.angle_degrees = normalized;
            params.mode = mode;
            params.edge = QWI_EDGE_TRANSPARENT;
            qwimg_options_init(&qo);
            qwimg_diagnostic_init(&diag);
            if (options != NULL) {
                qo.cancel = options->cancel;
                qo.cancel_context = options->cancel_context;
                qo.max_workspace_bytes =
                    (size_t)options->max_workspace_bytes;
            }
            image_status = qwimg_rotate(&sv, &dv, &params, &qo, &diag);
            if (image_status != QWI_OK) {
                free(pixels);
                edit_map_cleanup(next, map, map_count);
                return edit_map_imgproc_status(image_status);
            }
            rotated = edit_resource_new(resource->id, rw, rh, pixels);
            if (rotated == NULL) {
                free(pixels);
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            map[map_count].source = resource;
            map[map_count].created = rotated;
            map_count++;
            produced += (uint64_t)out_size;
        }
        edit_resource_ref(rotated);
        placed = &next->placements[next->placement_count++];
        memset(placed, 0, sizeof(*placed));
        edit_copy_id(placed->id, old->id);
        placed->order = old->order;
        placed->resource = rotated;
        {
            const double sw = (double)resource->width;
            const double sh = (double)resource->height;
            const double dw = (double)rotated->width;
            const double dh = (double)rotated->height;
            const double cx = (double)current->width / 2.0;
            const double cy = (double)current->height / 2.0;
            const double ncx = (double)new_width / 2.0;
            const double ncy = (double)new_height / 2.0;
            const double dx = ((double)old->x + sw / 2.0) - cx;
            const double dy = ((double)old->y + sh / 2.0) - cy;
            const double rx = dx * cosv - dy * sinv;
            const double ry = dx * sinv + dy * cosv;
            placed->x =
                (int64_t)llround(ncx + rx - dw / 2.0);
            placed->y =
                (int64_t)llround(ncy + ry - dh / 2.0);
        }
    }

    status = edit_commit(edit, next);
    edit_map_cleanup(NULL, map, map_count);
    return status;
}

