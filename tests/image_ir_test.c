/*
 * Quirewise::Image - optional QWIR image dialect test.
 *
 * Exercises the three registered types through the public IR API only:
 * registration contract, the M2 host fixture (Canvas 32x16, one shared
 * 16x16 opaque red Rgba8Image, Placements at (0,0,order 0) and (16,0,order 1)),
 * shared-reference preservation across QWIR text/binary round trips, and
 * rejection of structurally invalid documents.  It deliberately does not
 * depend on the Image codec library, only on Quirewise::ImageIr and
 * Quirewise::Ir.
 */
#include "quirewise/image/image_ir.h"

#include "quirewise/ir/binary.h"
#include "quirewise/ir/text.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int qw_test_failures = 0;
static int qw_test_checks = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        qw_test_checks++;                                                         \
        if (!(condition)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);  \
            qw_test_failures++;                                                   \
        }                                                                         \
    } while (0)

#define HOST_WIDTH 32u
#define HOST_HEIGHT 16u
#define SOURCE_SIZE 16u
#define SOURCE_BYTES (SOURCE_SIZE * SOURCE_SIZE * 4u)

static void fill_red(uint8_t *rgba)
{
    size_t index;
    for (index = 0; index < (size_t)SOURCE_SIZE * SOURCE_SIZE; index++) {
        rgba[index * 4u + 0u] = 255u;
        rgba[index * 4u + 1u] = 0u;
        rgba[index * 4u + 2u] = 0u;
        rgba[index * 4u + 3u] = 255u;
    }
}

static void check_ids_zero(const QwirImageDialectIds *ids)
{
    CHECK(ids->canvas == QWIR_TYPE_ID_NONE);
    CHECK(ids->image == QWIR_TYPE_ID_NONE);
    CHECK(ids->placement == QWIR_TYPE_ID_NONE);
}

static void test_registration(void)
{
    QwirContext *context = NULL;
    QwirImageDialectIds ids = QWIR_IMAGE_DIALECT_IDS_INIT;
    QwirImageDialectIds again;
    QwirStatus status;

    CHECK(qwir_context_create(NULL, &context) == QWIR_OK);
    CHECK(context != NULL);

    /* NULL arguments are rejected and outputs are cleared. */
    CHECK(qwir_image_register_dialect(NULL, &ids) == QWIR_E_INVALID_ARGUMENT);
    check_ids_zero(&ids);
    CHECK(qwir_image_register_dialect(context, NULL) == QWIR_E_INVALID_ARGUMENT);
    check_ids_zero(&ids);

    status = qwir_image_register_dialect(context, &ids);
    CHECK(status == QWIR_OK);
    CHECK(ids.canvas != QWIR_TYPE_ID_NONE);
    CHECK(ids.image != QWIR_TYPE_ID_NONE);
    CHECK(ids.placement != QWIR_TYPE_ID_NONE);
    CHECK(ids.canvas != ids.image);
    CHECK(ids.canvas != ids.placement);
    CHECK(ids.image != ids.placement);

    /* Registering the same dialect twice is refused by IR and clears output. */
    again = ids;
    status = qwir_image_register_dialect(context, &again);
    CHECK(status == QWIR_E_DUPLICATE);
    check_ids_zero(&again);

    /* A fresh context accepts the same dialect again. */
    qwir_context_release(context);
    context = NULL;
    CHECK(qwir_context_create(NULL, &context) == QWIR_OK);
    CHECK(qwir_image_register_dialect(context, &again) == QWIR_OK);
    CHECK(again.canvas != QWIR_TYPE_ID_NONE && again.image != QWIR_TYPE_ID_NONE &&
          again.placement != QWIR_TYPE_ID_NONE);
    qwir_context_release(context);
}

/* Builds the contract's host fixture using only the public IR transaction API. */
static QwirStatus build_host_fixture(QwirContext *context, const QwirImageDialectIds *ids,
                                     QwirSnapshot **out_snapshot)
{
    QwirSnapshot *root = NULL;
    QwirSnapshot *snapshot = NULL;
    QwirTransaction *txn = NULL;
    QwirObjectId canvas = 0;
    QwirObjectId source = 0;
    QwirObjectId first = 0;
    QwirObjectId second = 0;
    QwirBlockId block = 0;
    QwirValue value;
    uint8_t *rgba = NULL;
    QwirStatus status;

    *out_snapshot = NULL;
    rgba = (uint8_t *)malloc(SOURCE_BYTES);
    if (rgba == NULL) {
        return QWIR_E_NOMEM;
    }
    fill_red(rgba);

    status = qwir_snapshot_create(context, &root);
    if (status != QWIR_OK) {
        goto done;
    }
    status = qwir_txn_begin(context, root, &txn);
    if (status != QWIR_OK) {
        goto done;
    }

    /* Module "image"; Canvas 32 x 16 px. */
    status = qwir_txn_add_object(txn, ids->canvas, "image", "canvas", &canvas);
    if (status == QWIR_OK) {
        value = qwir_value_pixels((double)HOST_WIDTH);
        status = qwir_txn_set_property(txn, canvas, "width", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels((double)HOST_HEIGHT);
        status = qwir_txn_set_property(txn, canvas, "height", &value);
    }

    /* One shared 16 x 16 opaque red source.  The payload lives in a block so
     * both text and binary encode it once and refer to it by range. */
    if (status == QWIR_OK) {
        status = qwir_txn_add_object(txn, ids->image, "image", "source", &source);
    }
    if (status == QWIR_OK) {
        status = qwir_txn_block_create(txn, QWIR_TYPE_BYTES, &block);
    }
    if (status == QWIR_OK) {
        status = qwir_txn_block_append(txn, block, rgba, SOURCE_BYTES);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels((double)SOURCE_SIZE);
        status = qwir_txn_set_property(txn, source, "width", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels((double)SOURCE_SIZE);
        status = qwir_txn_set_property(txn, source, "height", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_block_ref(QWIR_TYPE_BYTES, block, 0, SOURCE_BYTES);
        status = qwir_txn_set_property(txn, source, "rgba", &value);
    }

    /* Two placements referencing the same source object: (0,0,order=0) and
     * (16,0,order=1). */
    if (status == QWIR_OK) {
        status = qwir_txn_add_object(txn, ids->placement, "image", "first", &first);
    }
    if (status == QWIR_OK) {
        value = qwir_value_object_ref(ids->canvas, canvas);
        status = qwir_txn_set_property(txn, first, "canvas", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_object_ref(ids->image, source);
        status = qwir_txn_set_property(txn, first, "image", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(0.0);
        status = qwir_txn_set_property(txn, first, "x", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(0.0);
        status = qwir_txn_set_property(txn, first, "y", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_int(0);
        status = qwir_txn_set_property(txn, first, "order", &value);
    }

    if (status == QWIR_OK) {
        status = qwir_txn_add_object(txn, ids->placement, "image", "second", &second);
    }
    if (status == QWIR_OK) {
        value = qwir_value_object_ref(ids->canvas, canvas);
        status = qwir_txn_set_property(txn, second, "canvas", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_object_ref(ids->image, source);
        status = qwir_txn_set_property(txn, second, "image", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels((double)SOURCE_SIZE);
        status = qwir_txn_set_property(txn, second, "x", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(0.0);
        status = qwir_txn_set_property(txn, second, "y", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_int(1);
        status = qwir_txn_set_property(txn, second, "order", &value);
    }

    if (status == QWIR_OK) {
        status = qwir_txn_commit(txn, &snapshot);
        txn = NULL; /* commit consumes the transaction, success or failure */
    } else {
        qwir_txn_release(txn);
        txn = NULL;
    }
    if (status != QWIR_OK) {
        goto done;
    }
    status = qwir_validate(context, snapshot);
    if (status != QWIR_OK) {
        goto done;
    }
    *out_snapshot = snapshot;
    snapshot = NULL;

done:
    if (txn != NULL) {
        qwir_txn_release(txn);
    }
    if (root != NULL) {
        qwir_snapshot_release(root);
    }
    if (snapshot != NULL) {
        qwir_snapshot_release(snapshot);
    }
    free(rgba);
    return status;
}

static void check_fixture_semantics(QwirContext *context, const QwirImageDialectIds *ids,
                                    QwirSnapshot *snapshot)
{
    QwirObjectId canvas = 0;
    QwirObjectId source = 0;
    QwirObjectId first = 0;
    QwirObjectId second = 0;
    QwirObjectInfo info;
    QwirValue value;
    QwirBytes bytes;

    CHECK(qwir_validate(context, snapshot) == QWIR_OK);
    CHECK(qwir_snapshot_object_count(snapshot) == 4u);
    CHECK(qwir_snapshot_block_count(snapshot) == 1u);

    CHECK(qwir_snapshot_find_object(snapshot, "image", "canvas", &canvas) == QWIR_OK);
    CHECK(qwir_snapshot_find_object(snapshot, "image", "source", &source) == QWIR_OK);
    CHECK(qwir_snapshot_find_object(snapshot, "image", "first", &first) == QWIR_OK);
    CHECK(qwir_snapshot_find_object(snapshot, "image", "second", &second) == QWIR_OK);
    CHECK(canvas != 0 && source != 0 && first != 0 && second != 0);
    CHECK(canvas != source && canvas != first && canvas != second);
    CHECK(source != first && source != second && first != second);

    CHECK(qwir_snapshot_object(snapshot, canvas, &info) == QWIR_OK);
    CHECK(info.type == ids->canvas);
    CHECK(strcmp(info.module, "image") == 0);
    CHECK(info.symbol != NULL && strcmp(info.symbol, "canvas") == 0);
    CHECK(info.property_count == 2u);

    CHECK(qwir_snapshot_object(snapshot, source, &info) == QWIR_OK);
    CHECK(info.type == ids->image);
    CHECK(strcmp(info.module, "image") == 0);
    CHECK(info.symbol != NULL && strcmp(info.symbol, "source") == 0);
    CHECK(info.property_count == 3u);

    CHECK(qwir_snapshot_object(snapshot, first, &info) == QWIR_OK);
    CHECK(info.type == ids->placement);
    CHECK(info.symbol != NULL && strcmp(info.symbol, "first") == 0);
    CHECK(info.property_count == 5u);

    CHECK(qwir_snapshot_object(snapshot, second, &info) == QWIR_OK);
    CHECK(info.type == ids->placement);
    CHECK(info.symbol != NULL && strcmp(info.symbol, "second") == 0);

    /* Canvas: 32 x 16 Pixels. */
    CHECK(qwir_snapshot_get_property(snapshot, canvas, "width", &value) == QWIR_OK);
    CHECK(value.type == (QwirTypeId)QWIR_TYPE_PIXELS);
    CHECK(value.kind == QWIR_VALUE_PIXELS);
    CHECK(value.as.number == (double)HOST_WIDTH);
    CHECK(qwir_snapshot_get_property(snapshot, canvas, "height", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_PIXELS && value.as.number == (double)HOST_HEIGHT);

    /* Rgba8Image: 16 x 16 Pixels and 1024 bytes of opaque red, straight. */
    CHECK(qwir_snapshot_get_property(snapshot, source, "width", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_PIXELS && value.as.number == (double)SOURCE_SIZE);
    CHECK(qwir_snapshot_get_property(snapshot, source, "height", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_PIXELS && value.as.number == (double)SOURCE_SIZE);
    CHECK(qwir_snapshot_get_property(snapshot, source, "rgba", &value) == QWIR_OK);
    CHECK(value.type == (QwirTypeId)QWIR_TYPE_BYTES);
    CHECK(value.kind == QWIR_VALUE_BLOCK_REF);
    CHECK(value.as.block.length == (uint64_t)SOURCE_BYTES);
    CHECK(value.as.block.offset == 0u);
    CHECK(qwir_snapshot_block_data(snapshot, value.as.block.block, &bytes) == QWIR_OK);
    CHECK(bytes.size >= (size_t)SOURCE_BYTES);
    if (bytes.size >= (size_t)SOURCE_BYTES) {
        size_t index;
        int red_ok = 1;
        for (index = 0; index < (size_t)SOURCE_SIZE * SOURCE_SIZE; index++) {
            const uint8_t *pixel = bytes.data + index * 4u;
            if (pixel[0] != 255u || pixel[1] != 0u || pixel[2] != 0u || pixel[3] != 255u) {
                red_ok = 0;
                break;
            }
        }
        CHECK(red_ok);
    }

    /* Placement geometry and object references. */
    CHECK(qwir_snapshot_get_property(snapshot, first, "canvas", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_OBJECT_REF);
    CHECK(value.type == ids->canvas);
    CHECK(value.as.object == canvas);
    CHECK(qwir_snapshot_get_property(snapshot, first, "image", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_OBJECT_REF);
    CHECK(value.type == ids->image);
    CHECK(value.as.object == source);
    CHECK(qwir_snapshot_get_property(snapshot, first, "x", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_PIXELS && value.as.number == 0.0);
    CHECK(qwir_snapshot_get_property(snapshot, first, "y", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_PIXELS && value.as.number == 0.0);
    CHECK(qwir_snapshot_get_property(snapshot, first, "order", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_INT && value.as.integer == 0);

    CHECK(qwir_snapshot_get_property(snapshot, second, "canvas", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_OBJECT_REF && value.type == ids->canvas &&
          value.as.object == canvas);
    CHECK(qwir_snapshot_get_property(snapshot, second, "image", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_OBJECT_REF && value.type == ids->image);

    /* The heart of the sharing contract: both placements reference the very
     * same Rgba8Image object, not two copies with equal bytes. */
    {
        QwirObjectId first_image = 0;
        QwirObjectId second_image = 0;
        QwirValue first_image_value;
        QwirValue second_image_value;
        CHECK(qwir_snapshot_get_property(snapshot, first, "image", &first_image_value) ==
              QWIR_OK);
        CHECK(qwir_snapshot_get_property(snapshot, second, "image", &second_image_value) ==
              QWIR_OK);
        first_image = first_image_value.as.object;
        second_image = second_image_value.as.object;
        CHECK(first_image == second_image);
        CHECK(first_image == source);
        CHECK(qwir_snapshot_object(snapshot, first_image, &info) == QWIR_OK);
        CHECK(info.type == ids->image);
    }

    CHECK(qwir_snapshot_get_property(snapshot, second, "x", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_PIXELS && value.as.number == (double)SOURCE_SIZE);
    CHECK(qwir_snapshot_get_property(snapshot, second, "y", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_PIXELS && value.as.number == 0.0);
    CHECK(qwir_snapshot_get_property(snapshot, second, "order", &value) == QWIR_OK);
    CHECK(value.kind == QWIR_VALUE_INT && value.as.integer == 1);
}

static void test_host_fixture_and_roundtrip(void)
{
    QwirContext *context = NULL;
    QwirImageDialectIds ids = QWIR_IMAGE_DIALECT_IDS_INIT;
    QwirSnapshot *snapshot = NULL;
    QwirSnapshot *decoded = NULL;
    QwirStatus status;
    char *text = NULL;
    size_t text_size = 0;
    uint8_t *binary = NULL;
    size_t binary_size = 0;

    CHECK(qwir_context_create(NULL, &context) == QWIR_OK);
    CHECK(qwir_image_register_dialect(context, &ids) == QWIR_OK);
    status = build_host_fixture(context, &ids, &snapshot);
    CHECK(status == QWIR_OK);
    CHECK(snapshot != NULL);
    if (snapshot == NULL) {
        qwir_context_release(context);
        return;
    }
    check_fixture_semantics(context, &ids, snapshot);

    /* Text round trip: same module/symbols, three custom types, one shared
     * payload block, and both placements still reference the same source. */
    status = qwir_text_encode(context, snapshot, &text, &text_size);
    CHECK(status == QWIR_OK);
    CHECK(text != NULL);
    if (text != NULL) {
        const char *needle_new;
        int block_declarations = 0;
        const char *cursor;
        CHECK(strlen(text) == text_size);
        CHECK(strstr(text, "module image") != NULL);
        CHECK(strstr(text, "org.quirewise.image:Canvas@1") != NULL);
        CHECK(strstr(text, "org.quirewise.image:Rgba8Image@1") != NULL);
        CHECK(strstr(text, "org.quirewise.image:Placement@1") != NULL);
        CHECK(strstr(text, "@canvas") != NULL);
        CHECK(strstr(text, "@source") != NULL);
        CHECK(strstr(text, "@first") != NULL);
        CHECK(strstr(text, "@second") != NULL);
        /* One Rgba8Image object -> exactly one payload block. */
        cursor = text;
        needle_new = "block $b";
        while ((cursor = strstr(cursor, needle_new)) != NULL) {
            block_declarations++;
            cursor += strlen(needle_new);
        }
        CHECK(block_declarations == 1);

        status = qwir_text_decode(context, text, text_size, &decoded);
        CHECK(status == QWIR_OK);
        CHECK(decoded != NULL);
        if (decoded != NULL) {
            check_fixture_semantics(context, &ids, decoded);
            qwir_snapshot_release(decoded);
            decoded = NULL;
        }
        qwir_text_free(context, text);
        text = NULL;
    }

    /* Binary round trip: same semantics and sharing. */
    status = qwir_binary_encode(context, snapshot, &binary, &binary_size);
    CHECK(status == QWIR_OK);
    CHECK(binary != NULL && binary_size >= QWIR_BINARY_HEADER_SIZE);
    if (binary != NULL) {
        status = qwir_binary_decode(context, binary, binary_size, &decoded);
        CHECK(status == QWIR_OK);
        CHECK(decoded != NULL);
        if (decoded != NULL) {
            check_fixture_semantics(context, &ids, decoded);
            qwir_snapshot_release(decoded);
            decoded = NULL;
        }
        qwir_binary_free(context, binary);
        binary = NULL;
    }

    qwir_snapshot_release(snapshot);
    qwir_context_release(context);
}

/* Builds a single-object transaction and reports the commit status. */
static QwirStatus commit_canvas_only(QwirContext *context, const QwirImageDialectIds *ids,
                                     int include_height, int extra_property, int wrong_width_kind)
{
    QwirSnapshot *root = NULL;
    QwirSnapshot *snapshot = NULL;
    QwirTransaction *txn = NULL;
    QwirObjectId canvas = 0;
    QwirValue value;
    QwirStatus status;

    status = qwir_snapshot_create(context, &root);
    if (status != QWIR_OK) {
        return status;
    }
    status = qwir_txn_begin(context, root, &txn);
    if (status != QWIR_OK) {
        qwir_snapshot_release(root);
        return status;
    }
    status = qwir_txn_add_object(txn, ids->canvas, "image", "canvas", &canvas);
    if (status == QWIR_OK) {
        value = wrong_width_kind ? qwir_value_int(32) : qwir_value_pixels(32.0);
        status = qwir_txn_set_property(txn, canvas, "width", &value);
    }
    if (status == QWIR_OK && include_height) {
        value = qwir_value_pixels(16.0);
        status = qwir_txn_set_property(txn, canvas, "height", &value);
    }
    if (status == QWIR_OK && extra_property) {
        value = qwir_value_pixels(8.0);
        status = qwir_txn_set_property(txn, canvas, "depth", &value);
    }
    if (status == QWIR_OK) {
        status = qwir_txn_commit(txn, &snapshot);
        txn = NULL;
    } else {
        qwir_txn_release(txn);
        txn = NULL;
    }
    if (status != QWIR_OK) {
        CHECK(snapshot == NULL);
    } else {
        CHECK(snapshot != NULL);
        qwir_snapshot_release(snapshot);
    }
    qwir_snapshot_release(root);
    return status;
}

static QwirStatus commit_placement_with_bad_ref(QwirContext *context,
                                                 const QwirImageDialectIds *ids,
                                                 int liar_type)
{
    QwirSnapshot *root = NULL;
    QwirSnapshot *snapshot = NULL;
    QwirTransaction *txn = NULL;
    QwirObjectId canvas = 0;
    QwirObjectId source = 0;
    QwirObjectId placement = 0;
    QwirValue value;
    QwirStatus status;
    uint8_t rgba[4] = { 1, 2, 3, 4 };

    status = qwir_snapshot_create(context, &root);
    if (status != QWIR_OK) {
        return status;
    }
    status = qwir_txn_begin(context, root, &txn);
    if (status != QWIR_OK) {
        qwir_snapshot_release(root);
        return status;
    }
    status = qwir_txn_add_object(txn, ids->canvas, "image", "canvas", &canvas);
    if (status == QWIR_OK) {
        value = qwir_value_pixels(1.0);
        status = qwir_txn_set_property(txn, canvas, "width", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(1.0);
        status = qwir_txn_set_property(txn, canvas, "height", &value);
    }
    if (status == QWIR_OK) {
        status = qwir_txn_add_object(txn, ids->image, "image", "source", &source);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(1.0);
        status = qwir_txn_set_property(txn, source, "width", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(1.0);
        status = qwir_txn_set_property(txn, source, "height", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_bytes(rgba, sizeof(rgba));
        status = qwir_txn_set_property(txn, source, "rgba", &value);
    }
    if (status == QWIR_OK) {
        status = qwir_txn_add_object(txn, ids->placement, "image", "first", &placement);
    }
    if (status == QWIR_OK) {
        /* canvas property must be an ObjectRef Canvas pointing at a Canvas.
         * liar_type == 0: correct declared type, but points at the image
         * object.  liar_type == 1: declared type is Rgba8Image (property type
         * mismatch). */
        value = qwir_value_object_ref(liar_type ? ids->image : ids->canvas, source);
        status = qwir_txn_set_property(txn, placement, "canvas", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_object_ref(ids->image, source);
        status = qwir_txn_set_property(txn, placement, "image", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(0.0);
        status = qwir_txn_set_property(txn, placement, "x", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_pixels(0.0);
        status = qwir_txn_set_property(txn, placement, "y", &value);
    }
    if (status == QWIR_OK) {
        value = qwir_value_int(0);
        status = qwir_txn_set_property(txn, placement, "order", &value);
    }
    if (status == QWIR_OK) {
        status = qwir_txn_commit(txn, &snapshot);
        txn = NULL;
    } else {
        qwir_txn_release(txn);
        txn = NULL;
    }
    if (status != QWIR_OK) {
        CHECK(snapshot == NULL);
    } else {
        qwir_snapshot_release(snapshot);
    }
    qwir_snapshot_release(root);
    return status;
}

static void test_rejections(void)
{
    QwirContext *context = NULL;
    QwirImageDialectIds ids = QWIR_IMAGE_DIALECT_IDS_INIT;
    QwirStatus status;

    CHECK(qwir_context_create(NULL, &context) == QWIR_OK);
    CHECK(qwir_image_register_dialect(context, &ids) == QWIR_OK);

    /* Missing required property: the transaction fails and publishes nothing. */
    status = commit_canvas_only(context, &ids, 0, 0, 0);
    CHECK(status == QWIR_E_NOT_FOUND);

    /* A scalar of the wrong kind (Int where Pixels is required) is refused. */
    status = commit_canvas_only(context, &ids, 1, 0, 1);
    CHECK(status == QWIR_E_TYPE_MISMATCH);

    /* Undeclared property on a valid object is refused. */
    status = commit_canvas_only(context, &ids, 1, 1, 0);
    CHECK(status == QWIR_E_NOT_FOUND);

    /* A fully valid Canvas still commits (the failure paths left no residue). */
    status = commit_canvas_only(context, &ids, 1, 0, 0);
    CHECK(status == QWIR_OK);

    /* Placement object references are type checked by the dialect: the
     * canvas property must reference a Canvas, and its declared type must be
     * Canvas. */
    status = commit_placement_with_bad_ref(context, &ids, 0);
    CHECK(status == QWIR_E_TYPE_MISMATCH);
    status = commit_placement_with_bad_ref(context, &ids, 1);
    CHECK(status == QWIR_E_TYPE_MISMATCH);

    qwir_context_release(context);
}

int main(void)
{
    test_registration();
    test_host_fixture_and_roundtrip();
    test_rejections();

    if (qw_test_failures != 0) {
        fprintf(stderr, "image_ir_test: %d of %d checks failed\n", qw_test_failures,
                qw_test_checks);
        return 1;
    }
    printf("image_ir_test: %d checks passed\n", qw_test_checks);
    return 0;
}
