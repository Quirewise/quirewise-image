#ifndef QUIREWISE_IMAGE_TIFF_ADAPTER_H
#define QUIREWISE_IMAGE_TIFF_ADAPTER_H

/*
 * Private TIFF adapter: directory-level metadata bridge.
 *
 * The pixel decode/encode entry points are declared in adapters.h and use only
 * Image's plain internal types. qwtiff_page_info() additionally exposes the
 * standalone package's per-page metadata structure; it is kept in this
 * private header so adapters.h does not have to pull the package header into
 * every Image translation unit. Not installed.
 */

#include "quirewise/tiff/tiff.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Maps qwtiff_page_info() onto Image's error contract. page_index is the
 * zero-based IFD chain index; out_info is zeroed on failure. */
int qwimage_tiff_page_info(const uint8_t *data, size_t size, size_t page_index,
                           QwTiffPageInfo *out_info);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_TIFF_ADAPTER_H */
