/* ALG3 Image Phase B slice B0: Image-owned project/edit state.
 *
 * Immutable states hold the canvas, placements and shared RGBA resources.
 * Edits clone placements, take/ref resources, compute transformed pixels via
 * Quirewise::ImgProc (qwimage_pixels_rotate_quarter) and publish the next
 * state only after every allocation and transform succeeded. */
#include "quirewise/image/edit.h"

#include "quirewise/imgproc/imgproc.h"
#include "quirewise/image/transform.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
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
    QwImageEditOptions limits; /* resolved limits */
    QwImageEditState *current;
    QwImageEditState **undo;
    uint32_t undo_count;
    uint32_t undo_capacity;
};

struct QwImageEditSnapshot {
    QwImageEditState *state;
};

/* ------------------------------------------------------------------------- */
/* Options and small helpers                                                  */
/* ------------------------------------------------------------------------- */

void qwimage_edit_options_init(QwImageEditOptions *options)
{
    if (options == NULL) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
}

static QwStatus edit_resolve_options(const QwImageEditOptions *options,
                                     QwImageEditOptions *resolved)
{
    memset(resolved, 0, sizeof(*resolved));
    resolved->struct_size = sizeof(*resolved);
    resolved->max_dimension = QWIMAGE_EDIT_DEFAULT_MAX_DIMENSION;
    resolved->max_instances = QWIMAGE_EDIT_DEFAULT_MAX_INSTANCES;
    resolved->max_pixels = QWIMAGE_EDIT_DEFAULT_MAX_PIXELS;
    resolved->max_undo_depth = QWIMAGE_EDIT_DEFAULT_MAX_UNDO_DEPTH;
    if (options == NULL) {
        return QW_STATUS_OK;
    }
    if ((options->struct_size != 0u &&
         options->struct_size != sizeof(*options)) ||
        options->reserved0 != 0u || options->reserved1 != 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options->max_dimension != 0u) {
        if (options->max_dimension > QWIMAGE_EDIT_HARD_MAX_DIMENSION) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        resolved->max_dimension = options->max_dimension;
    }
    if (options->max_instances != 0u) {
        if (options->max_instances > QWIMAGE_EDIT_HARD_MAX_INSTANCES) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        resolved->max_instances = options->max_instances;
    }
    if (options->max_pixels != 0u) {
        if (options->max_pixels > QWIMAGE_EDIT_HARD_MAX_PIXELS) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        resolved->max_pixels = options->max_pixels;
    }
    if (options->max_undo_depth != 0u) {
        if (options->max_undo_depth > QWIMAGE_EDIT_HARD_MAX_UNDO_DEPTH) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        resolved->max_undo_depth = options->max_undo_depth;
    }
    return QW_STATUS_OK;
}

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

/* ------------------------------------------------------------------------- */
/* Resources and immutable states                                             */
/* ------------------------------------------------------------------------- */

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

static void edit_state_ref(QwImageEditState *state)
{
    if (state != NULL) {
        state->refcount++;
    }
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

static QwImageEditState *edit_state_clone(const QwImageEditState *source)
{
    QwImageEditState *copy;
    uint32_t index;

    copy = edit_state_new(source->canvas_id, source->width, source->height);
    if (copy == NULL) {
        return NULL;
    }
    copy->source_format = source->source_format;
    copy->exif_orientation = source->exif_orientation;
    copy->metadata_discarded = source->metadata_discarded;
    if (source->placement_count == 0u) {
        return copy;
    }
    copy->placements = (QwImageEditPlacement *)calloc(
        (size_t)source->placement_count, sizeof(QwImageEditPlacement));
    if (copy->placements == NULL) {
        edit_state_unref(copy);
        return NULL;
    }
    copy->placement_count = source->placement_count;
    for (index = 0u; index < source->placement_count; index++) {
        copy->placements[index] = source->placements[index];
        edit_resource_ref(copy->placements[index].resource);
    }
    return copy;
}

static int edit_state_id_used(const QwImageEditState *state,
                              const char *candidate)
{
    uint32_t index;

    if (state == NULL || candidate == NULL) {
        return 0;
    }
    if (strcmp(state->canvas_id, candidate) == 0) {
        return 1;
    }
    for (index = 0u; index < state->placement_count; index++) {
        if (state->placements[index].id[0] != '\0' &&
            strcmp(state->placements[index].id, candidate) == 0) {
            return 1;
        }
        if (state->placements[index].resource != NULL &&
            state->placements[index].resource->id[0] != '\0' &&
            strcmp(state->placements[index].resource->id, candidate) == 0) {
            return 1;
        }
    }
    return 0;
}

static void edit_state_unique_id(const QwImageEditState *state,
                                 const char *base, char *out)
{
    char candidate[QWIMAGE_EDIT_ID_MAX];
    size_t base_length;
    unsigned int suffix = 2u;

    if (out == NULL) {
        return;
    }
    edit_copy_id(candidate, base != NULL ? base : "id");
    if (candidate[0] == '\0') {
        edit_copy_id(candidate, "id");
    }
    if (!edit_state_id_used(state, candidate)) {
        edit_copy_id(out, candidate);
        return;
    }
    base_length = strlen(candidate);
    for (;;) {
        char suffix_text[24];
        int suffix_length;
        size_t keep;
        char numbered[QWIMAGE_EDIT_ID_MAX];

        (void)snprintf(suffix_text, sizeof(suffix_text), "-%u", suffix);
        suffix_length = (int)strlen(suffix_text);
        keep = base_length;
        if (keep + (size_t)suffix_length >
            (size_t)QWIMAGE_EDIT_ID_MAX - 1u) {
            keep = (size_t)QWIMAGE_EDIT_ID_MAX - 1u -
                   (size_t)suffix_length;
        }
        memcpy(numbered, candidate, keep);
        memcpy(numbered + keep, suffix_text, (size_t)suffix_length + 1u);
        if (!edit_state_id_used(state, numbered)) {
            edit_copy_id(out, numbered);
            return;
        }
        suffix++;
        if (suffix == 0u) {
            edit_copy_id(out, "id");
            return;
        }
    }
}

static uint32_t edit_resource_refs(const QwImageEditState *state,
                                   const QwImageEditResource *resource)
{
    uint32_t index;
    uint32_t count = 0u;

    for (index = 0u; index < state->placement_count; index++) {
        if (state->placements[index].resource == resource) {
            count++;
        }
    }
    return count;
}

static void edit_fill_instance(QwImageEditInstanceInfo *out,
                               const QwImageEditState *state,
                               const QwImageEditPlacement *placement)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    edit_copy_id(out->id, placement->id);
    edit_copy_id(out->resource, placement->resource->id);
    out->x = placement->x;
    out->y = placement->y;
    out->order = placement->order;
    out->width = placement->resource->width;
    out->height = placement->resource->height;
    out->resource_refs =
        edit_resource_refs(state, placement->resource);
}

static uint32_t edit_find_instance(const QwImageEditState *state,
                                   const char *instance_id)
{
    uint32_t index;

    for (index = 0u; index < state->placement_count; index++) {
        if (strcmp(state->placements[index].id, instance_id) == 0) {
            return index;
        }
    }
    return UINT32_MAX;
}

/* ------------------------------------------------------------------------- */
/* History                                                                    */
/* ------------------------------------------------------------------------- */

static void edit_clear_undo(QwImageEdit *edit)
{
    uint32_t index;

    for (index = 0u; index < edit->undo_count; index++) {
        edit_state_unref(edit->undo[index]);
        edit->undo[index] = NULL;
    }
    free(edit->undo);
    edit->undo = NULL;
    edit->undo_count = 0u;
    edit->undo_capacity = 0u;
}

static QwStatus edit_undo_push(QwImageEdit *edit, QwImageEditState *previous)
{
    uint32_t depth_limit = (uint32_t)edit->limits.max_undo_depth;

    if (edit->undo_count == edit->undo_capacity) {
        if (edit->undo_count == depth_limit) {
            /* Discard the oldest entry; count and capacity stay. */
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

/* Takes ownership of next_state; on failure releases it and leaves the
 * current state and history untouched. */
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

/* ------------------------------------------------------------------------- */
/* Create, snapshot and queries                                               */
/* ------------------------------------------------------------------------- */

static QwStatus edit_create_rgba_impl(const QwImagePixels *rgba,
                                      const QwImageEditOptions *options,
                                      uint32_t source_format,
                                      uint32_t exif_orientation,
                                      uint32_t metadata_discarded,
                                      QwImageEdit **out)
{
    QwImageEditOptions limits;
    QwImageEditState *state = NULL;
    QwImageEditResource *resource = NULL;
    QwImageEditPlacement *placements = NULL;
    QwImageEdit *edit = NULL;
    uint8_t *copy = NULL;
    size_t row_bytes;
    size_t required;
    uint32_t row;
    QwStatus status;

    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (rgba == NULL || rgba->pixels == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = edit_resolve_options(options, &limits);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (rgba->width == 0u || rgba->height == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (rgba->format != QWIMAGE_PIXEL_RGBA32) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!edit_geometry_ok(&limits, rgba->width, rgba->height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (rgba->width > (uint32_t)(SIZE_MAX / 4u)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    row_bytes = (size_t)rgba->width * 4u;
    if (rgba->stride < row_bytes) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (rgba->height > SIZE_MAX / rgba->stride) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (rgba->size < rgba->stride * (size_t)rgba->height) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    required = row_bytes * (size_t)rgba->height;
    copy = (uint8_t *)malloc(required != 0u ? required : 1u);
    if (copy == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (row = 0u; row < rgba->height; row++) {
        memcpy(copy + (size_t)row * row_bytes,
               rgba->pixels + (size_t)row * rgba->stride, row_bytes);
    }

    state = edit_state_new("canvas", rgba->width, rgba->height);
    if (state == NULL) {
        free(copy);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    state->source_format = source_format;
    state->exif_orientation = exif_orientation;
    state->metadata_discarded = metadata_discarded;
    resource =
        edit_resource_new("source", rgba->width, rgba->height, copy);
    if (resource == NULL) {
        edit_state_unref(state);
        free(copy);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    placements = (QwImageEditPlacement *)calloc(1u, sizeof(*placements));
    if (placements == NULL) {
        edit_resource_unref(resource);
        edit_state_unref(state);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    edit_copy_id(placements[0].id, "first");
    placements[0].resource = resource;
    resource = NULL;
    placements[0].x = 0;
    placements[0].y = 0;
    placements[0].order = 0;
    state->placements = placements;
    state->placement_count = 1u;
    placements = NULL;

    edit = (QwImageEdit *)calloc(1u, sizeof(*edit));
    if (edit == NULL) {
        edit_state_unref(state);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    edit->limits = limits;
    edit->current = state;
    *out = edit;
    return QW_STATUS_OK;
}

QwStatus qwimage_edit_create_rgba(const QwImagePixels *rgba,
                                  const QwImageEditOptions *options,
                                  QwImageEdit **out)
{
    return edit_create_rgba_impl(rgba, options, 0u, 0u, 0u, out);
}

QwStatus qwimage_edit_create_rgba_source(const QwImagePixels *rgba,
                                         const QwImageEditOptions *options,
                                         uint32_t source_format,
                                         uint32_t exif_orientation,
                                         uint32_t metadata_discarded,
                                         QwImageEdit **out)
{
    return edit_create_rgba_impl(rgba, options, source_format,
                                 exif_orientation, metadata_discarded, out);
}

void qwimage_edit_release(QwImageEdit *edit)
{
    if (edit == NULL) {
        return;
    }
    edit_state_unref(edit->current);
    edit->current = NULL;
    edit_clear_undo(edit);
    free(edit);
}

QwStatus qwimage_edit_snapshot(const QwImageEdit *edit,
                               QwImageEditSnapshot **out)
{
    QwImageEditSnapshot *snapshot;

    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (edit == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    snapshot = (QwImageEditSnapshot *)calloc(1u, sizeof(*snapshot));
    if (snapshot == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    snapshot->state = edit->current;
    edit_state_ref(snapshot->state);
    *out = snapshot;
    return QW_STATUS_OK;
}

void qwimage_edit_snapshot_release(QwImageEditSnapshot *snapshot)
{
    if (snapshot == NULL) {
        return;
    }
    edit_state_unref(snapshot->state);
    snapshot->state = NULL;
    free(snapshot);
}

QwStatus qwimage_edit_snapshot_info(const QwImageEditSnapshot *snapshot,
                                    QwImageEditCanvasInfo *out)
{
    if (snapshot == NULL || out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, sizeof(*out));
    edit_copy_id(out->canvas_id, snapshot->state->canvas_id);
    out->width = snapshot->state->width;
    out->height = snapshot->state->height;
    out->instance_count = snapshot->state->placement_count;
    out->source_format = snapshot->state->source_format;
    out->exif_orientation = snapshot->state->exif_orientation;
    out->metadata_discarded = snapshot->state->metadata_discarded;
    return QW_STATUS_OK;
}

QwStatus qwimage_edit_snapshot_instance_count(
    const QwImageEditSnapshot *snapshot, uint32_t *out_count)
{
    if (snapshot == NULL || out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_count = snapshot->state->placement_count;
    return QW_STATUS_OK;
}

QwStatus qwimage_edit_snapshot_instance(const QwImageEditSnapshot *snapshot,
                                        uint32_t index,
                                        QwImageEditInstanceInfo *out)
{
    if (snapshot == NULL || out == NULL ||
        index >= snapshot->state->placement_count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    edit_fill_instance(out, snapshot->state,
                       &snapshot->state->placements[index]);
    return QW_STATUS_OK;
}

QwStatus qwimage_edit_snapshot_instance_raster(
    const QwImageEditSnapshot *snapshot, uint32_t index, QwImagePixels *out)
{
    const QwImageEditPlacement *placement;
    const QwImageEditResource *resource;

    if (snapshot == NULL || out == NULL ||
        index >= snapshot->state->placement_count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    placement = &snapshot->state->placements[index];
    resource = placement->resource;
    memset(out, 0, sizeof(*out));
    out->pixels = resource->rgba;
    out->size = resource->size;
    out->stride = (size_t)resource->width * 4u;
    out->width = resource->width;
    out->height = resource->height;
    out->format = QWIMAGE_PIXEL_RGBA32;
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------------------- */
/* Duplicate                                                                  */
/* ------------------------------------------------------------------------- */

QwStatus qwimage_edit_duplicate(QwImageEdit *edit, const char *instance_id,
                                int64_t x, int64_t y,
                                QwImageEditInstanceInfo *out_instance)
{
    QwImageEditState *current;
    QwImageEditState *next = NULL;
    QwImageEditResource *resource;
    QwImageEditPlacement *grown;
    QwImageEditPlacement *added;
    uint32_t target;
    uint64_t right;
    uint64_t bottom;
    uint32_t new_width;
    uint32_t new_height;
    int64_t max_order;
    char base_id[QWIMAGE_EDIT_ID_MAX];
    QwStatus status;

    if (edit == NULL || instance_id == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (out_instance != NULL) {
        memset(out_instance, 0, sizeof(*out_instance));
    }
    current = edit->current;
    target = edit_find_instance(current, instance_id);
    if (target == UINT32_MAX) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (x < 0 || y < 0) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resource = current->placements[target].resource;
    if (current->placement_count >= edit->limits.max_instances) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if ((uint64_t)x > (uint64_t)INT64_MAX - (uint64_t)resource->width ||
        (uint64_t)y > (uint64_t)INT64_MAX - (uint64_t)resource->height) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    right = (uint64_t)x + (uint64_t)resource->width;
    bottom = (uint64_t)y + (uint64_t)resource->height;
    if (right > (uint64_t)edit->limits.max_dimension ||
        bottom > (uint64_t)edit->limits.max_dimension) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    new_width = current->width > (uint32_t)right ? current->width
                                                 : (uint32_t)right;
    new_height = current->height > (uint32_t)bottom ? current->height
                                                    : (uint32_t)bottom;
    if ((uint64_t)new_width * (uint64_t)new_height >
        edit->limits.max_pixels) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    max_order = current->placements[current->placement_count - 1u].order;
    if (max_order == INT64_MAX) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }

    next = edit_state_clone(current);
    if (next == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    grown = (QwImageEditPlacement *)realloc(
        next->placements,
        (size_t)(next->placement_count + 1u) * sizeof(QwImageEditPlacement));
    if (grown == NULL) {
        edit_state_unref(next);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    next->placements = grown;
    next->width = new_width;
    next->height = new_height;
    added = &next->placements[next->placement_count];
    memset(added, 0, sizeof(*added));

    if (strcmp(instance_id, "first") == 0) {
        edit_copy_id(base_id, "second");
    } else {
        size_t keep = strlen(instance_id);
        if (keep > (size_t)(QWIMAGE_EDIT_ID_MAX - 1) - 5u) {
            keep = (size_t)(QWIMAGE_EDIT_ID_MAX - 1) - 5u;
        }
        memcpy(base_id, instance_id, keep);
        memcpy(base_id + keep, "-copy", 6u);
    }
    edit_state_unique_id(next, base_id, added->id);
    added->resource = resource;
    edit_resource_ref(resource);
    added->x = x;
    added->y = y;
    added->order = max_order + 1;
    next->placement_count++;

    status = edit_commit(edit, next);
    if (status != QW_STATUS_OK) {
        return status;
    }
    edit_fill_instance(out_instance, edit->current, added);
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------------------- */
/* Grayscale                                                                  */
/* ------------------------------------------------------------------------- */

static void edit_grayscale_rgba(const uint8_t *source, uint8_t *target,
                                size_t pixel_count)
{
    size_t index;

    for (index = 0u; index < pixel_count; index++) {
        const uint8_t *s = source + index * 4u;
        uint8_t *t = target + index * 4u;
        unsigned int red = s[0];
        unsigned int green = s[1];
        unsigned int blue = s[2];
        unsigned int grey =
            (77u * red + 150u * green + 29u * blue + 128u) >> 8;

        t[0] = (uint8_t)grey;
        t[1] = (uint8_t)grey;
        t[2] = (uint8_t)grey;
        t[3] = s[3];
    }
}

QwStatus qwimage_edit_apply_grayscale(QwImageEdit *edit,
                                      const char *instance_id)
{
    QwImageEditState *current;
    QwImageEditState *next = NULL;
    QwImageEditResource *source_resource;
    QwImageEditResource *grey_resource = NULL;
    uint8_t *grey_rgba;
    uint32_t target;
    char base_id[QWIMAGE_EDIT_ID_MAX];
    char new_id[QWIMAGE_EDIT_ID_MAX];
    QwStatus status;

    if (edit == NULL || instance_id == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    current = edit->current;
    target = edit_find_instance(current, instance_id);
    if (target == UINT32_MAX) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    source_resource = current->placements[target].resource;
    grey_rgba = (uint8_t *)malloc(source_resource->size);
    if (grey_rgba == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    edit_grayscale_rgba(source_resource->rgba, grey_rgba,
                        (size_t)source_resource->width *
                            (size_t)source_resource->height);

    {
        static const char suffix[] = "-gray";
        size_t keep = strlen(instance_id);
        if (keep > (size_t)(QWIMAGE_EDIT_ID_MAX - 1) -
                       (sizeof(suffix) - 1u)) {
            keep = (size_t)(QWIMAGE_EDIT_ID_MAX - 1) -
                   (sizeof(suffix) - 1u);
        }
        memcpy(base_id, instance_id, keep);
        memcpy(base_id + keep, suffix, sizeof(suffix));
    }
    edit_state_unique_id(current, base_id, new_id);
    grey_resource =
        edit_resource_new(new_id, source_resource->width,
                          source_resource->height, grey_rgba);
    if (grey_resource == NULL) {
        free(grey_rgba);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }

    next = edit_state_clone(current);
    if (next == NULL) {
        edit_resource_unref(grey_resource);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    edit_resource_unref(next->placements[target].resource);
    next->placements[target].resource = grey_resource;

    status = edit_commit(edit, next);
    return status;
}

/* ------------------------------------------------------------------------- */
/* Quarter-turn rotation                                                      */
/* ------------------------------------------------------------------------- */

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

static QwStatus edit_map_image_status(QwStatus status)
{
    switch (status) {
        case QW_STATUS_OK:
            return QW_STATUS_OK;
        case QW_STATUS_ERR_INVALID_ARGUMENT:
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        case QW_STATUS_ERR_UNSUPPORTED:
            return QW_STATUS_ERR_UNSUPPORTED;
        case QW_STATUS_ERR_RESOURCE_LIMIT:
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        case QW_STATUS_ERR_CANCELLED:
            return QW_STATUS_ERR_CANCELLED;
        case QW_STATUS_ERR_OUT_OF_MEMORY:
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        default:
            return QW_STATUS_ERR_INTERNAL;
    }
}

QwStatus qwimage_edit_rotate(QwImageEdit *edit, uint32_t quarter_turns)
{
    QwImageEditState *current;
    QwImageEditState *next = NULL;
    QwImageEditResourceMapEntry *map = NULL;
    uint32_t map_count = 0u;
    uint32_t new_width;
    uint32_t new_height;
    uint32_t index;
    QwStatus status;

    if (edit == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (quarter_turns != 1u && quarter_turns != 2u &&
        quarter_turns != 3u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    current = edit->current;
    if (quarter_turns == 2u) {
        new_width = current->width;
        new_height = current->height;
    } else {
        new_width = current->height;
        new_height = current->width;
    }
    if (!edit_geometry_ok(&edit->limits, new_width, new_height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }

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
        const uint32_t w = resource->width;
        const uint32_t h = resource->height;
        const uint32_t rw = quarter_turns == 2u ? w : h;
        const uint32_t rh = quarter_turns == 2u ? h : w;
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
            QwImagePixels source_image;
            QwImagePixels rotated_image;
            QwStatus image_status;

            memset(&source_image, 0, sizeof(source_image));
            source_image.pixels = resource->rgba;
            source_image.size = resource->size;
            source_image.stride = (size_t)w * 4u;
            source_image.width = w;
            source_image.height = h;
            source_image.format = QWIMAGE_PIXEL_RGBA32;
            memset(&rotated_image, 0, sizeof(rotated_image));
            image_status = qwimage_pixels_rotate_quarter(
                &source_image, (int)quarter_turns, NULL, &rotated_image);
            if (image_status != QW_STATUS_OK) {
                if (rotated_image.pixels != NULL) {
                    free(rotated_image.pixels);
                }
                edit_map_cleanup(next, map, map_count);
                return edit_map_image_status(image_status);
            }
            rotated = edit_resource_new(resource->id, rw, rh,
                                        rotated_image.pixels);
            if (rotated == NULL) {
                free(rotated_image.pixels);
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            map[map_count].source = resource;
            map[map_count].created = rotated;
            map_count++;
        }
        edit_resource_ref(rotated);
        placed = &next->placements[next->placement_count++];
        memset(placed, 0, sizeof(*placed));
        edit_copy_id(placed->id, old->id);
        placed->order = old->order;
        placed->resource = rotated;
        if (quarter_turns == 1u) {
            placed->x = (int64_t)current->height - old->y - (int64_t)h;
            placed->y = old->x;
        } else if (quarter_turns == 2u) {
            placed->x = (int64_t)current->width - old->x - (int64_t)w;
            placed->y = (int64_t)current->height - old->y - (int64_t)h;
        } else {
            placed->x = old->y;
            placed->y = (int64_t)current->width - old->x - (int64_t)w;
        }
    }

    status = edit_commit(edit, next);
    edit_map_cleanup(NULL, map, map_count);
    return status;
}

/* ------------------------------------------------------------------------- */
/* Crop                                                                       */
/* ------------------------------------------------------------------------- */

typedef struct QwImageEditCropEntry {
    const QwImageEditResource *source;
    uint32_t left;
    uint32_t top;
    uint32_t width;
    uint32_t height;
    QwImageEditResource *created; /* owned reference while building */
} QwImageEditCropEntry;

static void edit_crop_cleanup(QwImageEditState *next,
                              QwImageEditCropEntry *entries,
                              uint32_t entry_count)
{
    uint32_t index;

    if (next != NULL) {
        edit_state_unref(next);
    }
    if (entries != NULL) {
        for (index = 0u; index < entry_count; index++) {
            edit_resource_unref(entries[index].created);
            entries[index].created = NULL;
        }
        free(entries);
    }
}

typedef struct QwImageEditCropWork {
    uint32_t next_index;
    const QwImageEditResource *source;
    uint32_t left;
    uint32_t top;
    uint32_t width;
    uint32_t height;
} QwImageEditCropWork;

QwStatus qwimage_edit_crop(QwImageEdit *edit, int64_t x, int64_t y,
                           uint32_t width, uint32_t height)
{
    QwImageEditState *current;
    QwImageEditState *next = NULL;
    QwImageEditCropEntry *entries = NULL;
    QwImageEditCropWork *work = NULL;
    uint32_t entry_count = 0u;
    uint32_t work_count = 0u;
    uint32_t index;
    QwStatus status;

    if (edit == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    current = edit->current;
    if (x < 0 || y < 0 || width == 0u || height == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if ((uint64_t)x + (uint64_t)width > (uint64_t)current->width ||
        (uint64_t)y + (uint64_t)height > (uint64_t)current->height) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!edit_geometry_ok(&edit->limits, width, height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }

    next = edit_state_new(current->canvas_id, width, height);
    if (next == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    next->source_format = current->source_format;
    next->exif_orientation = current->exif_orientation;
    next->metadata_discarded = current->metadata_discarded;
    if (current->placement_count > 0u) {
        next->placements = (QwImageEditPlacement *)calloc(
            (size_t)current->placement_count, sizeof(QwImageEditPlacement));
        entries = (QwImageEditCropEntry *)calloc(
            (size_t)current->placement_count,
            sizeof(QwImageEditCropEntry));
        work = (QwImageEditCropWork *)calloc(
            (size_t)current->placement_count,
            sizeof(QwImageEditCropWork));
        if (next->placements == NULL || entries == NULL || work == NULL) {
            free(work);
            edit_crop_cleanup(next, entries, 0u);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }

    /* First pass: place every surviving placement (in paint order) and make
     * its id visible for derived-resource id uniqueness.  Fully contained
     * resources are bound now so their resource id is also visible to later
     * derived ids; partial crops are deferred to the second pass. */
    for (index = 0u; index < current->placement_count; index++) {
        const QwImageEditPlacement *old = &current->placements[index];
        const QwImageEditResource *resource = old->resource;
        const int64_t px = old->x;
        const int64_t py = old->y;
        const int64_t pw = (int64_t)resource->width;
        const int64_t ph = (int64_t)resource->height;
        int64_t ix0;
        int64_t iy0;
        int64_t ix1;
        int64_t iy1;
        int64_t nw;
        int64_t nh;
        QwImageEditPlacement *placed;

        ix0 = px > x ? px : x;
        iy0 = py > y ? py : y;
        ix1 = px + pw < x + (int64_t)width ? px + pw
                                          : x + (int64_t)width;
        iy1 = py + ph < y + (int64_t)height ? py + ph
                                           : y + (int64_t)height;
        if (ix0 >= ix1 || iy0 >= iy1) {
            continue;
        }
        nw = ix1 - ix0;
        nh = iy1 - iy0;
        placed = &next->placements[next->placement_count];
        memset(placed, 0, sizeof(*placed));
        edit_copy_id(placed->id, old->id);
        placed->x = ix0 - x;
        placed->y = iy0 - y;
        placed->order = old->order;
        if (nw == pw && nh == ph) {
            edit_resource_ref((QwImageEditResource *)resource);
            placed->resource = (QwImageEditResource *)resource;
            next->placement_count++;
            continue;
        }
        work[work_count].next_index = next->placement_count;
        work[work_count].source = resource;
        work[work_count].left = (uint32_t)(ix0 - px);
        work[work_count].top = (uint32_t)(iy0 - py);
        work[work_count].width = (uint32_t)nw;
        work[work_count].height = (uint32_t)nh;
        work_count++;
        next->placement_count++;
    }

    /* Second pass: derive/reuse cropped resources.  The uniqueness check
     * sees the canvas id, every surviving placement id, every full-contained
     * resource id and all derived ids assigned so far, independent of paint
     * order. */
    for (index = 0u; index < work_count; index++) {
        const QwImageEditResource *resource = work[index].source;
        const uint32_t left = work[index].left;
        const uint32_t top = work[index].top;
        const uint32_t w = work[index].width;
        const uint32_t h = work[index].height;
        QwImageEditResource *use = NULL;
        uint32_t search;

        for (search = 0u; search < entry_count; search++) {
            if (entries[search].source == resource &&
                entries[search].left == left &&
                entries[search].top == top &&
                entries[search].width == w &&
                entries[search].height == h) {
                use = entries[search].created;
                break;
            }
        }
        if (use == NULL) {
            const size_t row_bytes = (size_t)w * 4u;
            const size_t total = row_bytes * (size_t)h;
            uint8_t *pixels = (uint8_t *)malloc(total);
            char suffix[64];
            char base_id[QWIMAGE_EDIT_ID_MAX];
            char new_id[QWIMAGE_EDIT_ID_MAX];
            int written;
            size_t suffix_length;
            size_t keep;
            size_t old_length;
            uint32_t row;

            if (pixels == NULL) {
                free(work);
                edit_crop_cleanup(next, entries, entry_count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            for (row = 0u; row < h; row++) {
                const size_t source_offset =
                    (((size_t)top + (size_t)row) *
                         (size_t)resource->width +
                     (size_t)left) *
                    4u;
                memcpy(pixels + (size_t)row * row_bytes,
                       resource->rgba + source_offset, row_bytes);
            }
            written = snprintf(suffix, sizeof(suffix),
                               "-crop-%u-%u-%u-%u", (unsigned)left,
                               (unsigned)top, (unsigned)w, (unsigned)h);
            suffix_length = written > 0 ? (size_t)written : 0u;
            if (written < 0 ||
                suffix_length >= (size_t)(QWIMAGE_EDIT_ID_MAX - 1)) {
                free(pixels);
                free(work);
                edit_crop_cleanup(next, entries, entry_count);
                return QW_STATUS_ERR_INTERNAL;
            }
            keep = (size_t)(QWIMAGE_EDIT_ID_MAX - 1) - suffix_length;
            old_length = strlen(resource->id);
            if (old_length < keep) {
                keep = old_length;
            }
            memcpy(base_id, resource->id, keep);
            memcpy(base_id + keep, suffix, suffix_length + 1u);
            edit_state_unique_id(next, base_id, new_id);
            use = edit_resource_new(new_id, w, h, pixels);
            if (use == NULL) {
                free(pixels);
                free(work);
                edit_crop_cleanup(next, entries, entry_count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            entries[entry_count].source = resource;
            entries[entry_count].left = left;
            entries[entry_count].top = top;
            entries[entry_count].width = w;
            entries[entry_count].height = h;
            entries[entry_count].created = use;
            entry_count++;
        }
        edit_resource_ref(use);
        next->placements[work[index].next_index].resource = use;
    }

    free(work);
    status = edit_commit(edit, next);
    edit_crop_cleanup(NULL, entries, entry_count);
    return status;
}

/* ------------------------------------------------------------------------- */
/* Rational scale (legacy SDK mapping)                                        */
/* ------------------------------------------------------------------------- */

static uint64_t edit_scale_dimension(uint64_t value, uint64_t numerator,
                                     uint64_t denominator)
{
    uint64_t scaled = (value * numerator + denominator / 2u) / denominator;

    return scaled == 0u ? 1u : scaled;
}

static uint32_t edit_scale_sample(uint32_t destination, uint64_t numerator,
                                  uint64_t denominator,
                                  uint32_t source_length)
{
    uint64_t source =
        ((uint64_t)(2u * destination + 1u) * denominator) /
        (UINT64_C(2) * numerator);

    if (source >= (uint64_t)source_length) {
        source = (uint64_t)source_length - 1u;
    }
    return (uint32_t)source;
}

QwStatus qwimage_edit_scale(QwImageEdit *edit, uint32_t numerator,
                            uint32_t denominator)
{
    QwImageEditState *current;
    QwImageEditState *next = NULL;
    QwImageEditResourceMapEntry *map = NULL;
    uint32_t map_count = 0u;
    const uint64_t num = (uint64_t)numerator;
    const uint64_t den = (uint64_t)denominator;
    uint64_t new_width;
    uint64_t new_height;
    uint32_t index;
    QwStatus status;

    if (edit == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (numerator == 0u || denominator == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    current = edit->current;
    new_width =
        edit_scale_dimension((uint64_t)current->width, num, den);
    new_height =
        edit_scale_dimension((uint64_t)current->height, num, den);
    if (new_width > (uint64_t)edit->limits.max_dimension ||
        new_height > (uint64_t)edit->limits.max_dimension) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (new_width * new_height > edit->limits.max_pixels) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }

    next = edit_state_new(current->canvas_id, (uint32_t)new_width,
                          (uint32_t)new_height);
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
        QwImageEditResource *scaled = NULL;
        QwImageEditPlacement *placed;
        uint32_t search;
        uint32_t w2;
        uint32_t h2;
        uint64_t nx;
        uint64_t ny;

        for (search = 0u; search < map_count; search++) {
            if (map[search].source == resource) {
                scaled = map[search].created;
                break;
            }
        }
        if (scaled == NULL) {
            uint32_t *xs;
            uint32_t *ys;
            uint8_t *pixels;
            uint32_t dy;
            uint32_t dx;

            w2 = (uint32_t)edit_scale_dimension(
                (uint64_t)resource->width, num, den);
            h2 = (uint32_t)edit_scale_dimension(
                (uint64_t)resource->height, num, den);
            if (w2 == 0u || h2 == 0u ||
                (uint64_t)w2 > new_width ||
                (uint64_t)h2 > new_height) {
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_INTERNAL;
            }
            xs = (uint32_t *)malloc((size_t)w2 * sizeof(uint32_t));
            ys = (uint32_t *)malloc((size_t)h2 * sizeof(uint32_t));
            pixels = (uint8_t *)malloc((size_t)w2 * (size_t)h2 * 4u);
            if (xs == NULL || ys == NULL || pixels == NULL) {
                free(xs);
                free(ys);
                free(pixels);
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            for (dx = 0u; dx < w2; dx++) {
                xs[dx] = edit_scale_sample(dx, num, den,
                                           resource->width);
            }
            for (dy = 0u; dy < h2; dy++) {
                ys[dy] = edit_scale_sample(dy, num, den,
                                           resource->height);
            }
            for (dy = 0u; dy < h2; dy++) {
                for (dx = 0u; dx < w2; dx++) {
                    const size_t source_offset =
                        ((size_t)ys[dy] * (size_t)resource->width +
                         (size_t)xs[dx]) *
                        4u;
                    memcpy(pixels +
                               ((size_t)dy * (size_t)w2 + (size_t)dx) *
                                   4u,
                           resource->rgba + source_offset, 4u);
                }
            }
            free(xs);
            free(ys);
            scaled = edit_resource_new(resource->id, w2, h2, pixels);
            if (scaled == NULL) {
                free(pixels);
                edit_map_cleanup(next, map, map_count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            map[map_count].source = resource;
            map[map_count].created = scaled;
            map_count++;
        }
        edit_resource_ref(scaled);
        placed = &next->placements[next->placement_count++];
        memset(placed, 0, sizeof(*placed));
        edit_copy_id(placed->id, old->id);
        placed->order = old->order;
        placed->resource = scaled;

        nx = ((uint64_t)old->x * num + den / 2u) / den;
        ny = ((uint64_t)old->y * num + den / 2u) / den;
        if (nx + (uint64_t)scaled->width > new_width) {
            nx = new_width - (uint64_t)scaled->width;
        }
        if (ny + (uint64_t)scaled->height > new_height) {
            ny = new_height - (uint64_t)scaled->height;
        }
        placed->x = (int64_t)nx;
        placed->y = (int64_t)ny;
    }

    status = edit_commit(edit, next);
    edit_map_cleanup(NULL, map, map_count);
    return status;
}

/* ------------------------------------------------------------------------- */
/* Undo and history                                                           */
/* ------------------------------------------------------------------------- */

QwStatus qwimage_edit_undo(QwImageEdit *edit)
{
    if (edit == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (edit->undo_count == 0u) {
        return QW_STATUS_ERR_EMPTY;
    }
    edit_state_unref(edit->current);
    edit->undo_count--;
    edit->current = edit->undo[edit->undo_count];
    edit->undo[edit->undo_count] = NULL;
    return QW_STATUS_OK;
}

QwStatus qwimage_edit_history_info(const QwImageEdit *edit,
                                   QwImageEditHistoryInfo *out)
{
    if (edit == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        out->undo_depth = edit->undo_count;
        out->undo_capacity = edit->undo_capacity;
        out->undo_limit = (uint32_t)edit->limits.max_undo_depth;
    }
    return QW_STATUS_OK;
}
