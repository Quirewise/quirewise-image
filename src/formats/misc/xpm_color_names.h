#ifndef QWIMAGE_XPM_COLOR_NAMES_H
#define QWIMAGE_XPM_COLOR_NAMES_H

#include <stddef.h>
#include <stdint.h>

typedef struct QwXpmNamedColor {
    const char *name; /* lower-case X11 name */
    uint8_t rgb[3];
} QwXpmNamedColor;

extern const QwXpmNamedColor qwimage_xpm_named_colors[];
extern const size_t qwimage_xpm_named_color_count;

#endif /* QWIMAGE_XPM_COLOR_NAMES_H */