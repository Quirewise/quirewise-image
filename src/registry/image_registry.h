#ifndef QUIREWISE_IMAGE_REGISTRY_H
#define QUIREWISE_IMAGE_REGISTRY_H

/*
 * Private image format registry.
 *
 * This is the single source of truth for:
 *
 *   - the provider's readable format ids and their MIME types;
 *   - the provider's filename-extension hints;
 *   - the content-signature (magic) rules used by Core detection;
 *   - the write targets and their mapping to QwImageEncodeFormat;
 *   - the ordered read-codec table used by the reader's decode dispatch and by
 *     the public probe.
 *
 * The provider descriptor in src/provider/image_provider.c exposes the flat
 * arrays returned here; no other module keeps a second copy of these tables.
 * Only registered formats are advertised as readable. Entries marked
 * QWIMAGE_CODEC_EXPERIMENTAL or QWIMAGE_CODEC_PROBE_ONLY are visible to the
 * decode dispatcher for diagnostics but are deliberately excluded from the
 * provider format list and from qwimage_pixels_probe().
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/core/core.h"
#include "quirewise/image/pixels.h"
#include "quirewise/types/page.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Read-codec table flags. */
#define QWIMAGE_CODEC_REGISTERED 0x01u
#define QWIMAGE_CODEC_PROBE_ONLY 0x02u
#define QWIMAGE_CODEC_EXPERIMENTAL 0x04u

/* Table sizes, checked against the live tables by image_registry_test. The
 * provider descriptor needs compile-time counts for its static initializer. */
#define QWIMAGE_REGISTRY_FORMAT_COUNT 62u
#define QWIMAGE_REGISTRY_EXTENSION_COUNT 80u
#define QWIMAGE_REGISTRY_MAGIC_COUNT 64u
#define QWIMAGE_REGISTRY_TARGET_COUNT 22u

/* Flat tables (defined in image_registry.c). */
extern const char *const qw_image_registry_formats[];
extern const QwExtension qw_image_registry_extensions[];
extern const QwMagic qw_image_registry_magic[];
extern const char *const qw_image_registry_targets[];

/* One entry of the ordered read-codec table. Order is significant: it is the
 * recognition priority inherited from the v0.3 decoder dispatch. The JPEG
 * entry is last because its dimensions are validated before any other probe
 * runs (see src/reader/image_decode.c). */
typedef struct QwImageReadCodec {
    const char *format;
    int (*probe)(const void *data, size_t size);
    int (*decode)(const void *data, size_t size, QwPageImage *out_page);
    unsigned flags;
} QwImageReadCodec;

/* Ordered read-codec table. */
const QwImageReadCodec *qwimage_read_codecs(size_t *out_count);

/* Flat tables handed to the Core QwProvider descriptor. The returned pointers
 * are static and valid for the lifetime of the process. */
const char *const *qwimage_registry_formats(size_t *out_count);
const QwExtension *qwimage_registry_extensions(size_t *out_count);
const QwMagic *qwimage_registry_magic(size_t *out_count);
const char *const *qwimage_registry_targets(size_t *out_count);

/* Format metadata. */
size_t qwimage_registry_format_count(void);
const char *qwimage_registry_mime(const char *format);
int qwimage_registry_format_is_readable(const char *format);
int qwimage_registry_target_is_supported(const char *target);

/* Maps a write target name (including the legacy aliases "tif", "jpeg",
 * "pnm", "farbfeld" and "sun") to QwImageEncodeFormat; 0 when unsupported. */
int qwimage_registry_encode_format(const char *target);

/* True when the basename of `name` ends in an extension registered for a
 * readable format. Case-insensitive; used by qwimage_pixels_name_is_supported
 * and by the private folder helper. */
int qwimage_registry_extension_is_supported(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_REGISTRY_H */
