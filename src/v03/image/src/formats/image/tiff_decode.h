#ifndef QUIREWISE_IMAGE_TIFF_DECODE_H
#define QUIREWISE_IMAGE_TIFF_DECODE_H

#include "quirewise/base/page_contract.h"

#include <stddef.h>
#include <stdint.h>

int qwimage_tiff_page_count(const uint8_t *data, size_t size, size_t *out_count);
int qwimage_tiff_probe(const void *data, size_t size);
int qwimage_tiff_decode_page(const uint8_t *data,
                        size_t size,
                        size_t page_index,
                        QwBasePageImage *out_page);

#endif
