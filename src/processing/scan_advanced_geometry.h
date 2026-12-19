#ifndef QUIREWISE_IMAGE_SCAN_ADVANCED_GEOMETRY_H
#define QUIREWISE_IMAGE_SCAN_ADVANCED_GEOMETRY_H

#include <stdint.h>

int qwimage_scan_perspective_gray(uint8_t **pixels,
                             uint32_t *width,
                             uint32_t *height);
int qwimage_scan_dewarp_gray(uint8_t **pixels,
                        uint32_t width,
                        uint32_t height);

#endif
