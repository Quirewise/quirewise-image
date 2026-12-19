/*
 * Quirewise::Image - optional QWIR image dialect registration.
 *
 * The only dependency of this translation unit is Quirewise::Ir's public
 * header (quirewise/ir/ir.h).  No IR source, private IR header, or image
 * codec is included: the dialect is expressed entirely with the public type
 * declaration API, and IR itself remains unaware of image formats.
 */
#include "quirewise/image/image_ir.h"

#include <stddef.h>
#include <string.h>

#define QWIR_IMAGE_ARRAY_LEN(array) ((uint32_t)(sizeof(array) / sizeof((array)[0])))

/* Canvas: OBJECT with width (Pixels), height (Pixels). */
static const QwirPropertyDecl qwir_image_canvas_properties[] = {
    { "width", (QwirTypeId)QWIR_TYPE_PIXELS, QWIR_PROPERTY_REQUIRED },
    { "height", (QwirTypeId)QWIR_TYPE_PIXELS, QWIR_PROPERTY_REQUIRED },
};

/*
 * Rgba8Image: RESOURCE with width (Pixels), height (Pixels), rgba (Bytes).
 * The byte payload is opaque to IR; implementations check that its length is
 * exactly width * height * 4 and that rows are tight, top-down, straight RGBA.
 */
static const QwirPropertyDecl qwir_image_rgba8_image_properties[] = {
    { "width", (QwirTypeId)QWIR_TYPE_PIXELS, QWIR_PROPERTY_REQUIRED },
    { "height", (QwirTypeId)QWIR_TYPE_PIXELS, QWIR_PROPERTY_REQUIRED },
    { "rgba", (QwirTypeId)QWIR_TYPE_BYTES, QWIR_PROPERTY_REQUIRED },
};

/* Placement: OBJECT; the first two property types are filled with the
 * registered Canvas and Rgba8Image type ids at registration time. */
static const QwirPropertyDecl qwir_image_placement_properties[] = {
    { "canvas", QWIR_TYPE_ID_NONE, QWIR_PROPERTY_REQUIRED },
    { "image", QWIR_TYPE_ID_NONE, QWIR_PROPERTY_REQUIRED },
    { "x", (QwirTypeId)QWIR_TYPE_PIXELS, QWIR_PROPERTY_REQUIRED },
    { "y", (QwirTypeId)QWIR_TYPE_PIXELS, QWIR_PROPERTY_REQUIRED },
    { "order", (QwirTypeId)QWIR_TYPE_INT, QWIR_PROPERTY_REQUIRED },
};

static void qwir_image_decl_init(QwirTypeDecl *decl, const char *name, QwirTypeKind kind,
                                 const QwirPropertyDecl *properties, uint32_t property_count)
{
    memset(decl, 0, sizeof(*decl));
    decl->struct_size = (uint32_t)sizeof(*decl);
    decl->abi_version = QWIR_ABI_VERSION;
    decl->namespace_name = QWIR_IMAGE_DIALECT_NAMESPACE;
    decl->name = name;
    decl->version = QWIR_IMAGE_DIALECT_VERSION;
    decl->kind = kind;
    decl->properties = properties;
    decl->property_count = property_count;
}

QwirStatus qwir_image_register_dialect(QwirContext *context, QwirImageDialectIds *out_ids)
{
    QwirImageDialectIds ids = QWIR_IMAGE_DIALECT_IDS_INIT;
    QwirPropertyDecl placement_properties[QWIR_IMAGE_ARRAY_LEN(qwir_image_placement_properties)];
    QwirTypeDecl decl;
    QwirStatus status;

    if (out_ids == NULL) {
        return QWIR_E_INVALID_ARGUMENT;
    }
    memset(out_ids, 0, sizeof(*out_ids));
    if (context == NULL) {
        return QWIR_E_INVALID_ARGUMENT;
    }

    qwir_image_decl_init(&decl, QWIR_IMAGE_TYPE_CANVAS, QWIR_TYPE_KIND_OBJECT,
                         qwir_image_canvas_properties,
                         QWIR_IMAGE_ARRAY_LEN(qwir_image_canvas_properties));
    status = qwir_context_define_type(context, &decl, &ids.canvas);
    if (status != QWIR_OK) {
        goto failed;
    }

    qwir_image_decl_init(&decl, QWIR_IMAGE_TYPE_RGBA8_IMAGE, QWIR_TYPE_KIND_RESOURCE,
                         qwir_image_rgba8_image_properties,
                         QWIR_IMAGE_ARRAY_LEN(qwir_image_rgba8_image_properties));
    status = qwir_context_define_type(context, &decl, &ids.image);
    if (status != QWIR_OK) {
        goto failed;
    }

    /* Placement.object references must carry the exact declared custom type
     * ids: canvas -> Canvas and image -> Rgba8Image. */
    memcpy(placement_properties, qwir_image_placement_properties,
           sizeof(placement_properties));
    placement_properties[0].type = ids.canvas;
    placement_properties[1].type = ids.image;
    qwir_image_decl_init(&decl, QWIR_IMAGE_TYPE_PLACEMENT, QWIR_TYPE_KIND_OBJECT,
                         placement_properties,
                         QWIR_IMAGE_ARRAY_LEN(placement_properties));
    status = qwir_context_define_type(context, &decl, &ids.placement);
    if (status != QWIR_OK) {
        goto failed;
    }

    *out_ids = ids;
    return QWIR_OK;

failed:
    /* Never hand back partially filled ids; a caller must treat any non-OK
     * status as "the dialect is not usable on this context". */
    memset(out_ids, 0, sizeof(*out_ids));
    return status;
}
