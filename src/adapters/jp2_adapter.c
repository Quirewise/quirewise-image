/*
 * JPEG 2000 adapter for the standalone quirewise-jp2 package.
 *
 * The image package returns a malloc-owned QwPageImage that Image adopts and
 * releases through the normal page lifecycle (qwimage_release_page).
 */

#include "adapters.h"

#include "quirewise/jp2/jp2.h"

int qwimage_jp2_probe(const void *data, size_t size)
{
    return qwjp2_probe(data, size) == QW_STATUS_OK;
}

int qwimage_jp2_decode_page(const void *data, size_t size,
                            QwPageImage *out_page)
{
    return (int)qwjp2_decode(data, size, out_page);
}
