#ifndef QUIREWISE_IMAGE_ADAPTER_H
#define QUIREWISE_IMAGE_ADAPTER_H

/*
 * Quirewise::Image - adapter capability declarations (M8-A2).
 *
 * Every compiled format adapter declares, through this read-only runtime
 * record, what it supports: content probing, variants, metadata, region
 * decode, sequence access, write-back and cost/limit policy.  The declarations
 * describe the compiled adapter; per-input facts remain authoritative in
 * QwImagePixelsInfo/QwImagePixelsFrameInfo and the streaming plan.
 *
 * The native payload boundary is deliberate: a single-page source read keeps
 * the original encoded bytes as an immutable native block in the Core Fixed
 * view (editable in place by a future document edit on that native payload);
 * the adapter callbacks never receive Image-private objects and the IR never
 * rewrites codecs.  Multi-page sources expose one Fixed page per selected page
 * rendered as PNG (see flags and limits), with the original container bytes
 * used only while the page is produced.  Shared references, copies, undo and
 * old snapshots are coordinated by Image/Core around those immutable blocks,
 * not by adapter callbacks.
 */

#include "quirewise/core/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QWIMAGE_ADAPTER_API_VERSION 1u
#define QWIMAGE_FORMAT_ID_SIZE 16u

/* Adapter declarations.  A set bit means the compiled adapter implements the
 * capability; an unset bit means it is declared absent, not silently assumed. */
#define QWIMAGE_ADAPTER_PROBE 0x0001u
#define QWIMAGE_ADAPTER_VARIANTS 0x0002u
#define QWIMAGE_ADAPTER_METADATA 0x0004u
#define QWIMAGE_ADAPTER_REGION_DECODE 0x0008u
#define QWIMAGE_ADAPTER_SEQUENCE 0x0010u
#define QWIMAGE_ADAPTER_WRITE_TARGET 0x0020u
#define QWIMAGE_ADAPTER_NATIVE_PAYLOAD 0x0040u
#define QWIMAGE_ADAPTER_LIMITS 0x0080u

typedef struct QwImageFormatInfo {
    uint32_t struct_size;   /* sizeof(QwImageFormatInfo) */
    uint32_t version;       /* QWIMAGE_ADAPTER_API_VERSION */
    char format[QWIMAGE_FORMAT_ID_SIZE]; /* canonical id, NUL-terminated */
    uint32_t flags;         /* QWIMAGE_ADAPTER_* */
    uint32_t reserved0;     /* must be 0 on input; set to 0 on output */
    uint64_t max_width;     /* Image public pixel budget (0 = no declaration) */
    uint64_t max_height;
    uint64_t max_pixels;
    uint64_t max_bytes;
    const char *variants;   /* static comma-separated variant names, or NULL */
    const char *limits;     /* static limitation summary, or NULL */
    uint64_t reserved[4];   /* must be 0 on input; set to 0 on output */
} QwImageFormatInfo;

/* Fill `info` with the record for `format` (canonical id; common aliases are
 * accepted).  Returns QW_STATUS_ERR_UNSUPPORTED for a format not compiled into
 * this build (or unknown), or QW_STATUS_ERR_INVALID_ARGUMENT for a bad
 * header/argument.
 * `out` is fully initialised only on QW_STATUS_OK; a failed call zeroes the
 * caller's record except for the validated struct_size/version header. */
QW_API void qwimage_format_info_init(QwImageFormatInfo *info);
QW_API QwStatus qwimage_format_info(const char *format,
                                    QwImageFormatInfo *out);
QW_API QwStatus qwimage_format_info_at(size_t index,
                                       QwImageFormatInfo *out);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_ADAPTER_H */
