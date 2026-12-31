/*
 * Read-side decode dispatch.
 *
 * The ordered read-codec table lives in src/registry/image_registry.c; this
 * translation unit only walks it. Recognition priority therefore has a single
 * definition, and the decode path does not keep a second hand-written probe
 * chain. The JPEG entry is last in the table; JPEG dimensions are validated up
 * front so malformed JPEG input keeps reporting its format error instead of
 * falling through to other probes.
 */

#include "image_internal.h"
#include "image_format_stubs.h"

#include "image_registry.h"
#if QWIMAGE_ENABLE_FORMAT_JPG
#include "quirewise/jpeg/jpeg.h"
#endif

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int qwimage_decode_page(const void *data, size_t size, QwPageImage *out_page)
{
    const QwImageReadCodec *codecs;
    size_t codec_count;
    size_t index;

    if (data == NULL || size == 0u || out_page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_page, 0, sizeof(*out_page));
#if QWIMAGE_ENABLE_FORMAT_JPG
    if (qwjpeg_probe(data, size)) {
        uint32_t width = 0u;
        uint32_t height = 0u;
        int rc = qwjpeg_parse_dimensions(data, size, &width, &height);
        if (rc != QW_STATUS_OK) {
            return rc;
        }
    }
#endif
    codecs = qwimage_read_codecs(&codec_count);
    for (index = 0u; index < codec_count; ++index) {
        const QwImageReadCodec *codec = &codecs[index];
        if (codec->probe == NULL || !codec->probe(data, size)) {
            continue;
        }
        return codec->decode(data, size, out_page);
    }
    return QW_STATUS_ERR_UNSUPPORTED;
}

void qwimage_release_page(QwPageImage *page)
{
    if (!page) {
        return;
    }
    free((void *)page->data);
    memset(page, 0, sizeof(*page));
}
