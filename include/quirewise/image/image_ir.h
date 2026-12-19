/*
 * Quirewise::Image - optional QWIR image dialect (build target Quirewise::ImageIr).
 *
 * This header is only available when the Image library is configured with
 * -DQUIREWISE_IMAGE_BUILD_IR_DIALECT=ON.  The dialect target is a separate,
 * optional library (OUTPUT_NAME quirewise_image_ir, alias Quirewise::ImageIr)
 * that links Quirewise::Ir and nothing else: the IR library stays free of
 * image-format knowledge, and a default Image build neither compiles nor
 * installs this header or target.
 *
 * ---------------------------------------------------------------------------
 * Dialect identity
 * ---------------------------------------------------------------------------
 *
 *   namespace  org.quirewise.image
 *   version    1
 *   host module  image
 *
 * Three types are registered on the caller's QwirContext by
 * qwir_image_register_dialect().  "kind" is the QwirTypeKind declared in IR;
 * every property is required (QWIR_PROPERTY_REQUIRED).
 *
 *   Type name     kind      required property (IR value type)
 *   ------------  --------  -----------------------------------------------
 *   Canvas        OBJECT    width (Pixels), height (Pixels)
 *   Rgba8Image    RESOURCE  width (Pixels), height (Pixels), rgba (Bytes)
 *   Placement     OBJECT    canvas (ObjectRef Canvas), image (ObjectRef
 *                           Rgba8Image), x (Pixels), y (Pixels), order (Int)
 *
 * There are no relations, operations, or extra properties in version 1.
 *
 * ---------------------------------------------------------------------------
 * Semantics (enforced by implementations of this dialect, not by IR itself)
 * ---------------------------------------------------------------------------
 *
 * Canvas
 *   A Canvas is the target raster of one image project.  width and height are
 *   positive integer pixel counts.  IR stores Pixels as a double; a value is
 *   only valid when it is finite, strictly positive, and integral (no
 *   fractional part) and fits the implementation's dimension/pixel limits.
 *   The pixel origin is the top-left corner: x increases to the right, y
 *   increases downward.
 *
 * Rgba8Image
 *   Rgba8Image (referred to as "image" / "source" in the contract) is an
 *   immutable shared pixel resource.  width and height are positive integer
 *   pixel counts.  rgba is exactly width * height * 4 bytes (check the
 *   multiplication with overflow-safe arithmetic).  Rows are tightly packed
 *   with no padding, top row first; each pixel is four bytes in R, G, B, A
 *   order.  Alpha is straight (unassociated, non-premultiplied): RGB holds
 *   colour independent of A, A == 0 is fully transparent and A == 255 is
 *   fully opaque.  No colour management, scaling, or sample format conversion
 *   is implied.  A byte payload may be written inline as `hex "..."` or as a
 *   full/partial block reference `$name[offset,length]`; either way the
 *   selected bytes, not the whole block, are the property value.
 *
 * Placement
 *   A Placement draws the Rgba8Image referenced by "image" onto the Canvas
 *   referenced by "canvas" at integer pixel offset (x, y), where x and y are
 *   non-negative.  x right of and y below the canvas origin map to the
 *   source's top-left pixel.  There is no scaling, rotation, filtering, or
 *   resampling: source pixel (sx, sy) is copied to canvas pixel
 *   (x + sx, y + sy).  Placements are painted in ascending `order` (order is
 *   an Int and must be unique within the snapshot); a later placement
 *   replaces every pixel it covers byte-for-byte (R, G, B and A), with no
 *   blending and no premultiplication.  A valid placement lies entirely
 *   inside the Canvas: x >= 0, y >= 0, x + image.width <= canvas.width and
 *   y + image.height <= canvas.height.  Implementations must reject
 *   out-of-range, non-integer, wrongly typed, dangling, or duplicate-order
 *   placements explicitly; they must not silently clip, round, or shift.
 *   Canvas pixels not covered by any placement are transparent black
 *   (0, 0, 0, 0) in the reference renderer.
 *
 * Identity and sharing
 *   IR object identity is the object's (module, symbol) pair, not a local
 *   numeric id: two Placements "share" an Rgba8Image exactly when both
 *   `image` object references denote the same Rgba8Image object.  Symbolic
 *   object ids change across text round trips, so comparisons across
 *   processes or formats must compare symbols/semantics (or, inside one
 *   snapshot, object identity), never raw numeric handles.  One Rgba8Image
 *   object is stored once no matter how many Placements reference it; two
 *   distinct Rgba8Image objects remain distinct even when their bytes are
 *   equal.
 *
 * Host convention (used by the M2 acceptance fixture; not a restriction on
 * other producers)
 *   Module    image
 *   Symbols   canvas             -> Canvas
 *             source             -> Rgba8Image (16 x 16, opaque red RGBA8)
 *             first, second      -> Placement (0,0,order=0) and
 *                                   (16,0,order=1), both referencing @source
 *   Canvas    width=32px, height=16px
 *
 * The text form of a minimal document is:
 *
 *   qwir 0.1;
 *   block $b0 : bytes = hex "<1024-byte red RGBA8 payload>";
 *   module image {
 *     export @canvas, @source, @first, @second;
 *     @canvas : org.quirewise.image:Canvas@1 { width = 32px; height = 16px; }
 *     @source : org.quirewise.image:Rgba8Image@1 {
 *       width = 16px; height = 16px; rgba = $b0[0, 1024];
 *     }
 *     @first : org.quirewise.image:Placement@1 {
 *       canvas = @canvas; image = @source; x = 0px; y = 0px; order = 0;
 *     }
 *     @second : org.quirewise.image:Placement@1 {
 *       canvas = @canvas; image = @source; x = 16px; y = 0px; order = 1;
 *     }
 *   }
 *
 * ---------------------------------------------------------------------------
 * Registration contract
 * ---------------------------------------------------------------------------
 *
 * qwir_image_register_dialect() defines the three types in order (Canvas,
 * Rgba8Image, then Placement, which references the first two).  It does not
 * create a snapshot, an object, an operation, or any relation.
 *
 *   - context and out_ids must be non-NULL; otherwise QWIR_E_INVALID_ARGUMENT
 *     is returned.
 *   - On success the call returns QWIR_OK and fills *out_ids with the three
 *     non-zero, distinct type ids exactly as returned by IR's define_type.
 *   - On any failure the call returns the IR status (for example
 *     QWIR_E_DUPLICATE when the dialect is already registered on the
 *     context, or QWIR_E_NOMEM) and zeroes *out_ids.  A failed call may leave
 *     a prefix of the types registered; register on a fresh context to retry.
 *   - The returned ids are context-local and remain valid until the context
 *     is released.  The caller keeps ownership of every IR handle; this
 *     library allocates nothing that the caller must release.
 */

#ifndef QUIREWISE_IMAGE_IMAGE_IR_H
#define QUIREWISE_IMAGE_IMAGE_IR_H

#include "quirewise/ir/ir.h"

#if defined(_WIN32)
#  if defined(QUIREWISE_IMAGE_IR_SHARED)
#    if defined(QUIREWISE_IMAGE_IR_EXPORTS)
#      define QWIR_IMAGE_API __declspec(dllexport)
#    else
#      define QWIR_IMAGE_API __declspec(dllimport)
#    endif
#  else
#    define QWIR_IMAGE_API
#  endif
#elif defined(__GNUC__) && defined(QUIREWISE_IMAGE_IR_SHARED)
#  define QWIR_IMAGE_API __attribute__((visibility("default")))
#else
#  define QWIR_IMAGE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define QWIR_IMAGE_DIALECT_NAMESPACE "org.quirewise.image"
#define QWIR_IMAGE_DIALECT_VERSION 1u
#define QWIR_IMAGE_HOST_MODULE "image"

#define QWIR_IMAGE_TYPE_CANVAS "Canvas"
#define QWIR_IMAGE_TYPE_RGBA8_IMAGE "Rgba8Image"
#define QWIR_IMAGE_TYPE_PLACEMENT "Placement"

/* Filled by qwir_image_register_dialect(); zero-initialise before the call. */
typedef struct QwirImageDialectIds {
    QwirTypeId canvas;
    QwirTypeId image;
    QwirTypeId placement;
} QwirImageDialectIds;

#define QWIR_IMAGE_DIALECT_IDS_INIT \
    { QWIR_TYPE_ID_NONE, QWIR_TYPE_ID_NONE, QWIR_TYPE_ID_NONE }

/*
 * Register the version-1 org.quirewise.image dialect on `context`.
 * Returns QWIR_OK and fills *out_ids on success; on failure *out_ids is
 * zeroed and the IR status is returned.  See the header comment for the exact
 * type/property table, semantics, and failure contract.
 */
QWIR_IMAGE_API QwirStatus qwir_image_register_dialect(QwirContext *context,
                                                       QwirImageDialectIds *out_ids);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_IMAGE_IR_H */
