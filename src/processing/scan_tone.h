#ifndef QUIREWISE_IMAGE_SCAN_TONE_H
#define QUIREWISE_IMAGE_SCAN_TONE_H

#include <stdint.h>

int qwimage_scan_normalize_illumination(uint8_t *pixels,
                                   uint32_t width,
                                   uint32_t height);

#endif
