#ifndef QUIREWISE_IMAGE_BUILD_H
#define QUIREWISE_IMAGE_BUILD_H

/*
 * Quirewise::Image - compile-time format selection and runtime build
 * capabilities (M8-A2).
 *
 * An Image build selects a profile (Minimal, Basic, Standard, Professional,
 * Full) or a Custom per-format set.  Disabled formats are not compiled,
 * probed or advertised.  The functions below report the selection of the
 * loaded library and are safe to call from any thread.
 *
 * `qwimage_build_format_enabled()` is the authoritative query for whether a
 * canonical format id (for example "png", "jpg", "tiff") is available in this
 * build.  `qwimage_build_format_count()` / `_at()` list those ids, and
 * `qwimage_build_target_count()` / `_at()` list the enabled provider write
 * targets.  Disabled ids return 0 and are absent from the lists.  The Core
 * provider descriptor advertises exactly the same set.
 *
 * Unsupported or disabled formats are reported by the existing public entry
 * points as an unrecognised/unsupported input; explicit provider hints for a
 * disabled format are rejected with an unsupported-target diagnostic.  There
 * is no silent fallback to another format and no claim of availability in the
 * browse/SDK capability records.
 */

#include "quirewise/core/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One of "Minimal", "Basic", "Standard", "Professional", "Full", "Custom". */
QW_API const char *qwimage_build_profile(void);

/* Nonzero when canonical readable format id `format` is compiled in.  NULL or
 * an unknown id returns 0. */
QW_API int qwimage_build_format_enabled(const char *format);

/* Enabled canonical readable formats in registry order. */
QW_API size_t qwimage_build_format_count(void);
QW_API const char *qwimage_build_format_at(size_t index);

/* Enabled canonical write targets in registry order. */
QW_API size_t qwimage_build_target_count(void);
QW_API const char *qwimage_build_target_at(size_t index);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_BUILD_H */
