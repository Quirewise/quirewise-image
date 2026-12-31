/* ALG3 Image Phase B: parts builder for project/IR loaders. */
#include "quirewise/image/edit.h"

#include <limits.h>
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

static int edit_id_valid(const char *id)
{
    size_t length;

    if (id == NULL || id[0] == '\0') {
        return 0;
    }
    length = strlen(id);
    return length < (size_t)QWIMAGE_EDIT_ID_MAX;
}

static int edit_placement_order_compare(const void *left, const void *right)
{
    const QwImageEditPlacement *a = (const QwImageEditPlacement *)left;
    const QwImageEditPlacement *b = (const QwImageEditPlacement *)right;

    if (a->order < b->order) {
        return -1;
    }
    if (a->order > b->order) {
        return 1;
    }
    return 0;
}

QwStatus qwimage_edit_create_parts(const QwImageEditParts *parts,
                                   const QwImageEditOptions *options,
                                   QwImageEdit **out)
{
    QwImageEditOptions limits;
    QwImageEditState *state = NULL;
    QwImageEditResource **resources = NULL;
    QwImageEdit *edit = NULL;
    uint32_t i;
    QwStatus status;

    if (out == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (parts == NULL || !edit_id_valid(parts->canvas_id)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = edit_resolve_options(options, &limits);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (parts->width == 0u || parts->height == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!edit_geometry_ok(&limits, parts->width, parts->height)) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if (parts->resource_count > limits.max_instances ||
        parts->placement_count > limits.max_instances) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    if ((parts->resource_count > 0u && parts->resources == NULL) ||
        (parts->placement_count > 0u && parts->placements == NULL)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }

    state = edit_state_new(parts->canvas_id, parts->width, parts->height);
    if (state == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    state->source_format = parts->source_format;
    state->exif_orientation = parts->exif_orientation;
    state->metadata_discarded = parts->metadata_discarded;
    if (parts->placement_count > 0u) {
        state->placements = (QwImageEditPlacement *)calloc(
            (size_t)parts->placement_count, sizeof(QwImageEditPlacement));
        if (state->placements == NULL) {
            edit_state_unref(state);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    if (parts->resource_count > 0u) {
        resources = (QwImageEditResource **)calloc(
            (size_t)parts->resource_count, sizeof(QwImageEditResource *));
        if (resources == NULL) {
            edit_state_unref(state);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < parts->resource_count; i++) {
            const QwImageEditResourcePart *part = &parts->resources[i];
            uint8_t *copy;
            size_t size;
            uint32_t j;
            int duplicate = 0;

            if (!edit_id_valid(part->id) || part->rgba == NULL) {
                status = QW_STATUS_ERR_INVALID_ARGUMENT;
                goto cleanup;
            }
            if (strcmp(part->id, parts->canvas_id) == 0) {
                status = QW_STATUS_ERR_INVALID_ARGUMENT;
                goto cleanup;
            }
            for (j = 0u; j < i; j++) {
                if (strcmp(resources[j]->id, part->id) == 0) {
                    duplicate = 1;
                    break;
                }
            }
            if (duplicate) {
                status = QW_STATUS_ERR_INVALID_ARGUMENT;
                goto cleanup;
            }
            if (part->width == 0u || part->height == 0u ||
                part->width > limits.max_dimension ||
                part->height > limits.max_dimension ||
                (uint64_t)part->width * (uint64_t)part->height >
                    limits.max_pixels) {
                status = QW_STATUS_ERR_RESOURCE_LIMIT;
                goto cleanup;
            }
            size = (size_t)part->width * (size_t)part->height * 4u;
            copy = (uint8_t *)malloc(size != 0u ? size : 1u);
            if (copy == NULL) {
                status = QW_STATUS_ERR_OUT_OF_MEMORY;
                goto cleanup;
            }
            memcpy(copy, part->rgba, size);
            resources[i] =
                edit_resource_new(part->id, part->width, part->height,
                                  copy);
            if (resources[i] == NULL) {
                free(copy);
                status = QW_STATUS_ERR_OUT_OF_MEMORY;
                goto cleanup;
            }
        }
    }
    for (i = 0u; i < parts->placement_count; i++) {
        const QwImageEditPlacementPart *part = &parts->placements[i];
        QwImageEditResource *resource;
        QwImageEditPlacement *placed;
        uint32_t j;

        if (!edit_id_valid(part->id) ||
            part->resource_index >= parts->resource_count) {
            status = QW_STATUS_ERR_INVALID_ARGUMENT;
            goto cleanup;
        }
        if (strcmp(part->id, parts->canvas_id) == 0) {
            status = QW_STATUS_ERR_INVALID_ARGUMENT;
            goto cleanup;
        }
        for (j = 0u; j < parts->resource_count; j++) {
            if (strcmp(resources[j]->id, part->id) == 0) {
                status = QW_STATUS_ERR_INVALID_ARGUMENT;
                goto cleanup;
            }
        }
        for (j = 0u; j < state->placement_count; j++) {
            if (strcmp(state->placements[j].id, part->id) == 0 ||
                state->placements[j].order == part->order) {
                status = QW_STATUS_ERR_INVALID_ARGUMENT;
                goto cleanup;
            }
        }
        resource = resources[part->resource_index];
        if (part->x < 0 || part->y < 0 ||
            (uint64_t)part->x + (uint64_t)resource->width >
                (uint64_t)parts->width ||
            (uint64_t)part->y + (uint64_t)resource->height >
                (uint64_t)parts->height) {
            status = QW_STATUS_ERR_INVALID_ARGUMENT;
            goto cleanup;
        }
        placed = &state->placements[state->placement_count++];
        memset(placed, 0, sizeof(*placed));
        edit_copy_id(placed->id, part->id);
        placed->resource = resource;
        edit_resource_ref(resource);
        placed->x = part->x;
        placed->y = part->y;
        placed->order = part->order;
    }
    if (state->placement_count > 1u) {
        qsort(state->placements, state->placement_count,
              sizeof(QwImageEditPlacement),
              edit_placement_order_compare);
    }

    edit = (QwImageEdit *)calloc(1u, sizeof(*edit));
    if (edit == NULL) {
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        goto cleanup;
    }
    edit->limits = limits;
    edit->current = state;
    state = NULL;
    if (resources != NULL) {
        for (i = 0u; i < parts->resource_count; i++) {
            edit_resource_unref(resources[i]);
        }
        free(resources);
        resources = NULL;
    }
    *out = edit;
    return QW_STATUS_OK;

cleanup:
    edit_state_unref(state);
    if (resources != NULL) {
        for (i = 0u; i < parts->resource_count; i++) {
            edit_resource_unref(resources[i]);
        }
        free(resources);
    }
    free(edit);
    return status;
}

