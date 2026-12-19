#include "image_internal.h"
#include "quirewise/types/status.h"
#include <string.h>

/* Placeholder entry point for a capability that is not implemented in this
 * tree: the RAW decoder. It always reports UNSUPPORTED and must not be counted
 * as a supported capability. RAW recognition lives in raw_parser.c.
 *
 * The former AVIF/HEIC encode placeholders were removed with the standalone
 * quirewise-heif migration (src/adapters/heif_adapter.c owns the real AVIF and
 * HEIC encoders), and the JPEG XL encode placeholder was removed with the
 * in-tree JXL sources: the standalone quirewise-jxl package delivers a real
 * lossless Modular encoder through its own public API while Image has no JXL
 * write target. */

static int unsupported_page(QwPageImage *out_page)
{
    if (out_page) memset(out_page, 0, sizeof(*out_page));
    return QW_STATUS_ERR_UNSUPPORTED;
}

int qwimage_raw_decode_page(const void *data, size_t size, QwPageImage *out_page) { (void)data; (void)size; return unsupported_page(out_page); }
