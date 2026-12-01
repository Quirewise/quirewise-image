#include "quirewise/base/jp2.h"

#include "image_internal.h"

/* The JPEG 2000 decoder lives in the base package; the image package keeps
 * only this shim so its decode dispatch and DICOM reader can keep using the
 * qwimage_jp2_* names. */

int qwimage_jp2_probe(const void *data, size_t size)
{
    return qwbase_jp2_probe(data, size);
}

int qwimage_jp2_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page)
{
    return qwbase_jp2_decode_page(data, size, out_page);
}

/* Internal entry points still used by the image package's JP2 fuzzer. */
int qwbase_jp2_validate_structure(const void *input, size_t size);
int qwbase_jp2_decode_internal_gray8_reduced(const void *input, size_t size,
                                             uint8_t resolution_reduction,
                                             QwBasePageImage *out_page);
int qwbase_jp2_decode_internal_gray8(const void *input, size_t size,
                                     QwBasePageImage *out_page);

int qwimage_jp2_validate_structure(const void *data, size_t size)
{
    return qwbase_jp2_validate_structure(data, size);
}

int qwimage_jp2_decode_internal_gray8(const void *data, size_t size,
                                      QwBasePageImage *out_page)
{
    return qwbase_jp2_decode_internal_gray8(data, size, out_page);
}

int qwimage_jp2_decode_internal_gray8_reduced(const void *data, size_t size,
                                              uint8_t resolution_reduction,
                                              QwBasePageImage *out_page)
{
    return qwbase_jp2_decode_internal_gray8_reduced(data, size,
                                                    resolution_reduction,
                                                    out_page);
}
