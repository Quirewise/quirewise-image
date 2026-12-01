/* First-party DEC SIXEL decoder: parses the ESC P ... q header, colour
 * registers (#n;2;r;g;b) and the sixel data stream (six-pixel bands, `!`
 * repeats, `$` carriage return, `-` band advance). the canvas size comes from
 * the raster attributes (`"Pan;Pad;Ph;Pv`). */

#include "image_internal.h"
#include "../../core/byte_utils.h"

#include "quirewise/base/status.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SIXEL_MAX_PIXELS 20000000u

typedef struct QwSixelState {
    uint8_t color[256][3];
    unsigned current;
    size_t width;
    size_t height;
    uint8_t *rgb;
    size_t x;
    size_t y;
} QwSixelState;

int qwimage_sixel_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position;
    if (bytes == NULL || size < 8u || bytes[0] != 0x1Bu ||
        bytes[1] != 'P') {
        return 0;
    }
    for (position = 2u; position < size && position < 64u; ++position) {
        if (bytes[position] == 'q') return 1;
        if (bytes[position] < 0x20u || bytes[position] > 0x7Eu) return 0;
    }
    return 0;
}

static int sixel_register_color(QwSixelState *state, const uint8_t *bytes,
                                size_t size, size_t *position)
{
    unsigned index = 0u;
    while (*position < size && bytes[*position] >= '0' &&
           bytes[*position] <= '9') {
        index = index * 10u + (unsigned)(bytes[*position] - '0');
        if (index > 255u) return 0;
        (*position)++;
    }
    state->current = index;
    if (*position >= size || bytes[*position] != ';') return 1;
    (*position)++; /* colour space selector */
    if (*position >= size) return 1;
    if (bytes[*position] == '2') {
        unsigned values[3] = {0u, 0u, 0u};
        int component;
        (*position)++;
        for (component = 0; component < 3; ++component) {
            unsigned value = 0u;
            if (*position >= size || bytes[*position] != ';') return 0;
            (*position)++;
            while (*position < size && bytes[*position] >= '0' &&
                   bytes[*position] <= '9') {
                value = value * 10u + (unsigned)(bytes[*position] - '0');
                if (value > 100u) return 0;
                (*position)++;
            }
            values[component] = value;
        }
        state->color[index][0] = (uint8_t)((values[0] * 255u + 50u) / 100u);
        state->color[index][1] = (uint8_t)((values[1] * 255u + 50u) / 100u);
        state->color[index][2] = (uint8_t)((values[2] * 255u + 50u) / 100u);
        return 1;
    }
    /* HLS colour registers are not supported. */
    return 0;
}

static void sixel_paint(QwSixelState *state, uint8_t bits)
{
    int bit;
    for (bit = 0; bit < 6; ++bit) {
        size_t py = state->y + (size_t)bit;
        if ((bits >> bit) & 1u) {
            if (state->x < state->width && py < state->height) {
                uint8_t *out = state->rgb +
                               (py * state->width + state->x) * 3u;
                out[0] = state->color[state->current][0];
                out[1] = state->color[state->current][1];
                out[2] = state->color[state->current][2];
            }
        }
    }
    state->x++;
}

int qwimage_sixel_decode_page(const void *data, size_t size,
                              QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwSixelState state;
    size_t position;
    size_t width = 0u;
    size_t height = 0u;
    size_t pixel_count;
    size_t output_size;
    int have_raster = 0;

    if (!out_page || !qwimage_sixel_probe(data, size)) {
        return QW_STATUS_ERR_FORMAT;
    }
    memset(&state, 0, sizeof(state));
    /* Default VT340 palette: black, blue, red, green, magenta, cyan, yellow,
     * white. */
    {
        static const uint8_t defaults[8][3] = {
            {0, 0, 0}, {0, 0, 255}, {255, 0, 0}, {0, 255, 0},
            {255, 0, 255}, {0, 255, 255}, {255, 255, 0}, {255, 255, 255}
        };
        int index;
        for (index = 0; index < 8; ++index) {
            memcpy(state.color[index], defaults[index], 3u);
        }
    }
    position = 2u;
    while (position < size && bytes[position] != 'q') position++;
    if (position >= size) return QW_STATUS_ERR_FORMAT;
    position++;
    if (position < size && bytes[position] == '"') {
        /* Raster attributes: Pan;Pad;Ph;Pv. */
        unsigned values[4] = {0u, 0u, 0u, 0u};
        int component;
        position++;
        for (component = 0; component < 4; ++component) {
            unsigned value = 0u;
            int digits = 0;
            while (position < size && bytes[position] >= '0' &&
                   bytes[position] <= '9') {
                value = value * 10u + (unsigned)(bytes[position] - '0');
                digits++;
                position++;
            }
            if (!digits) return QW_STATUS_ERR_FORMAT;
            values[component] = value;
            if (component < 3 && position < size && bytes[position] == ';') {
                position++;
            }
        }
        width = values[2];
        height = values[3];
        have_raster = width > 0u && height > 0u;
    }
    if (!have_raster) return QW_STATUS_ERR_UNSUPPORTED;
    if (!qwimage_dimensions_within_limits((uint32_t)width,
                                          (uint32_t)height) ||
        width > SIXEL_MAX_PIXELS || height > SIXEL_MAX_PIXELS) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixel_count = width * height;
    if (pixel_count > SIZE_MAX / 3u) return QW_STATUS_ERR_FORMAT;
    output_size = pixel_count * 3u;
    state.width = width;
    state.height = height;
    state.rgb = (uint8_t *)malloc(output_size);
    if (state.rgb == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    memset(state.rgb, 0, output_size);
    while (position < size) {
        uint8_t c = bytes[position];
        if (c == 0x1Bu) break; /* end of the device control string */
        if (c == '#') {
            position++;
            if (!sixel_register_color(&state, bytes, size, &position)) {
                free(state.rgb);
                return QW_STATUS_ERR_FORMAT;
            }
            continue;
        }
        if (c == '!') {
            unsigned count = 0u;
            int digits = 0;
            position++;
            while (position < size && bytes[position] >= '0' &&
                   bytes[position] <= '9') {
                count = count * 10u + (unsigned)(bytes[position] - '0');
                digits++;
                position++;
            }
            if (!digits || position >= size) {
                free(state.rgb);
                return QW_STATUS_ERR_FORMAT;
            }
            c = bytes[position];
            if (c < 0x3Fu || c > 0x7Eu) {
                free(state.rgb);
                return QW_STATUS_ERR_FORMAT;
            }
            position++;
            while (count--) sixel_paint(&state, (uint8_t)(c - 0x3Fu));
            continue;
        }
        if (c == '$') {
            state.x = 0u;
            position++;
            continue;
        }
        if (c == '-') {
            state.x = 0u;
            state.y += 6u;
            position++;
            continue;
        }
        if (c >= 0x3Fu && c <= 0x7Eu) {
            sixel_paint(&state, (uint8_t)(c - 0x3Fu));
            position++;
            continue;
        }
        position++;
    }
    out_page->data = state.rgb;
    out_page->size = output_size;
    out_page->kind = QW_PAGE_IMAGE_RGB24;
    out_page->width = (uint32_t)width;
    out_page->height = (uint32_t)height;
    return QW_STATUS_OK;
}