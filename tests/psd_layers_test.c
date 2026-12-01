#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/base/page_contract.h"

int qwimage_psd_layer_count(const void *data, size_t size);
int qwimage_psd_layer_bounds(const void *data, size_t size, size_t index,
                             int32_t *top, int32_t *left, int32_t *bottom,
                             int32_t *right, uint16_t *channels);
int qwimage_psd_decode_layer(const void *data, size_t size, size_t index,
                             QwBasePageImage *out_page);

#ifndef QUIREWISE_PSD_LAYERED
#define QUIREWISE_PSD_LAYERED "psd-layered.psd"
#endif

int main(void)
{
    FILE *file;
    long size;
    uint8_t *data;
    int count;
    int32_t top = 0, left = 0, bottom = 0, right = 0;
    uint16_t channels = 0u;
    QwBasePageImage page;
    const uint8_t *rgb;

    file = fopen(QUIREWISE_PSD_LAYERED, "rb");
    if (file == NULL) {
        printf("psd layers: fixture not found, skipped\n");
        return 0;
    }
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    fseek(file, 0, SEEK_SET);
    data = (uint8_t *)malloc((size_t)size);
    if (data == NULL || fread(data, 1, (size_t)size, file) != (size_t)size) {
        fclose(file);
        free(data);
        return 1;
    }
    fclose(file);

    count = qwimage_psd_layer_count(data, (size_t)size);
    if (count != 2) {
        fprintf(stderr, "psd layers: layer count %d, expected 2\n", count);
        free(data);
        return 1;
    }
    if (!qwimage_psd_layer_bounds(data, (size_t)size, 0u, &top, &left, &bottom,
                                  &right, &channels) ||
        top != 0 || left != 0 || bottom != 4 || right != 8 || channels != 4u) {
        fprintf(stderr, "psd layers: layer 0 bounds are wrong\n");
        free(data);
        return 1;
    }
    memset(&page, 0, sizeof(page));
    if (qwimage_psd_decode_layer(data, (size_t)size, 0u, &page) != 0 ||
        page.width != 8u || page.height != 4u || page.data == NULL) {
        fprintf(stderr, "psd layers: layer 0 did not decode\n");
        free(data);
        return 1;
    }
    rgb = (const uint8_t *)page.data;
    if (rgb[0] != 255u || rgb[1] != 0u || rgb[2] != 0u ||
        rgb[page.size - 3] != 255u || rgb[page.size - 2] != 0u ||
        rgb[page.size - 1] != 0u) {
        fprintf(stderr, "psd layers: layer 0 is not red\n");
        free(data);
        return 1;
    }
    free((void *)page.data);
    memset(&page, 0, sizeof(page));
    if (qwimage_psd_decode_layer(data, (size_t)size, 1u, &page) != 0 ||
        page.width != 4u || page.height != 4u || page.data == NULL) {
        fprintf(stderr, "psd layers: layer 1 did not decode\n");
        free(data);
        return 1;
    }
    rgb = (const uint8_t *)page.data;
    if (rgb[0] != 0u || rgb[1] != 0u || rgb[2] != 255u ||
        rgb[page.size - 3] != 0u || rgb[page.size - 2] != 0u ||
        rgb[page.size - 1] != 255u) {
        fprintf(stderr, "psd layers: layer 1 is not blue\n");
        free(data);
        return 1;
    }
    free((void *)page.data);
    free(data);
    printf("psd layers: 2 layers decoded (8x4 red, 4x4 blue)\n");
    return 0;
}