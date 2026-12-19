#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/types/page.h"
#include "../src/sequence/image_sequence.h"

int qwimage_psd_layer_count(const void *data, size_t size);
int qwimage_psd_layer_bounds(const void *data, size_t size, size_t index,
                             int32_t *top, int32_t *left, int32_t *bottom,
                             int32_t *right, uint16_t *channels);
int qwimage_psd_decode_layer(const void *data, size_t size, size_t index,
                             QwPageImage *out_page);
int qwimage_psd_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_psb_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

#ifndef QUIREWISE_PSD_LAYERED
#define QUIREWISE_PSD_LAYERED "psd-layered.psd"
#endif
#ifndef QUIREWISE_PSB_LAYERED
#define QUIREWISE_PSB_LAYERED "psb_zip_24x16.psb"
#endif
#ifndef QUIREWISE_PSD_BITMAP
#define QUIREWISE_PSD_BITMAP "psd_bitmap_24x16.psd"
#endif

static int run_bitmap_layer_check(void)
{
    FILE *file = fopen(QUIREWISE_PSD_BITMAP, "rb");
    long size = 0;
    uint8_t *data = NULL;
    QwPageImage page;
    QwPageImage composite;
    int rc = 1;
    if (file == NULL) {
        fprintf(stderr, "psd bitmap: fixture not found\n");
        return 1;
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
    memset(&page, 0, sizeof(page));
    memset(&composite, 0, sizeof(composite));
    if (qwimage_psd_decode_layer(data, (size_t)size, 0u, &page) != 0 ||
        page.width != 24u || page.height != 16u || page.data == NULL) {
        fprintf(stderr, "psd bitmap: byte-expanded layer did not decode\n");
    } else if (qwimage_psd_decode_page(data, (size_t)size, &composite) != 0 ||
               composite.width != page.width ||
               composite.height != page.height ||
               composite.size != page.size ||
               memcmp(composite.data, page.data, page.size) != 0) {
        fprintf(stderr, "psd bitmap: layer differs from the packed composite\n");
    } else {
        rc = 0;
    }
    free((void *)page.data);
    free((void *)composite.data);
    free(data);
    return rc;
}

static int is_psb_gradient(const QwPageImage *page)
{
    const uint8_t *rgb;
    if (page->data == NULL || page->width != 24u || page->height != 16u ||
        page->size != 24u * 16u * 3u) {
        return 0;
    }
    rgb = (const uint8_t *)page->data;
    return rgb[0] == 255u && rgb[1] == 0u && rgb[2] == 0u &&
           rgb[192u * 3u] == 119u && rgb[192u * 3u + 1u] == 0u &&
           rgb[192u * 3u + 2u] == 136u &&
           rgb[page->size - 3u] == 0u && rgb[page->size - 2u] == 0u &&
           rgb[page->size - 1u] == 255u;
}

static int run_psb_checks(void)
{
    FILE *file = NULL;
    long size = 0;
    uint8_t *data = NULL;
    QwPageImage page;
    size_t page_count = 0u;
    size_t index;
    uint32_t png_width = 0u;
    uint32_t png_height = 0u;
    int count;
    int32_t top = 0, left = 0, bottom = 0, right = 0;
    uint16_t channels = 0u;
    int rc = 1;

    file = fopen(QUIREWISE_PSB_LAYERED, "rb");
    if (file == NULL) {
        fprintf(stderr, "psb zip: fixture not found\n");
        return 1;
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
    if (count != 1) {
        fprintf(stderr, "psb zip: layer count %d, expected 1\n", count);
        goto done_data;
    }
    if (!qwimage_psd_layer_bounds(data, (size_t)size, 0u, &top, &left, &bottom,
                                  &right, &channels) ||
        top != 0 || left != 0 || bottom != 16 || right != 24 || channels != 3u) {
        fprintf(stderr, "psb zip: layer bounds are wrong\n");
        goto done_data;
    }
    memset(&page, 0, sizeof(page));
    if (qwimage_psd_decode_layer(data, (size_t)size, 0u, &page) != 0 ||
        !is_psb_gradient(&page)) {
        fprintf(stderr, "psb zip: 16-bit ZIP layer did not decode\n");
        goto done_page;
    }
    free((void *)page.data);
    memset(&page, 0, sizeof(page));
    if (qwimage_psb_decode_page(data, (size_t)size, &page) != 0 ||
        !is_psb_gradient(&page)) {
        fprintf(stderr, "psb zip: composite did not decode\n");
        goto done_page;
    }
    free((void *)page.data);
    memset(&page, 0, sizeof(page));
    if (qwimage_sequence_page_count(data, (size_t)size, &page_count) !=
            QW_STATUS_OK ||
        page_count != 2u) {
        fprintf(stderr, "psb zip: expected composite plus one layer page\n");
        goto done_data;
    }
    for (index = 0u; index < page_count; ++index) {
        uint8_t *png = NULL;
        size_t png_size = 0u;
        if (qwimage_sequence_page_png(data, (size_t)size, index, &png,
                                      &png_size, &png_width, &png_height) !=
                QW_STATUS_OK ||
            png == NULL || png_size < 8u ||
            memcmp(png, "\x89PNG\r\n\x1a\n", 8u) != 0 ||
            png_width != 24u || png_height != 16u) {
            fprintf(stderr, "psb zip: page %zu PNG emission failed\n", index);
            free(png);
            goto done_data;
        }
        free(png);
    }
    if (qwimage_sequence_decode_frame(data, (size_t)size, 0u, &page) !=
            QW_STATUS_OK ||
        !is_psb_gradient(&page)) {
        fprintf(stderr, "psb zip: indexed composite frame did not decode\n");
        goto done_page;
    }
    free((void *)page.data);
    memset(&page, 0, sizeof(page));
    data[140u] ^= 0x5au;
    if (qwimage_psd_decode_layer(data, (size_t)size, 0u, &page) == 0) {
        fprintf(stderr, "psb zip: accepted a corrupt 16-bit layer stream\n");
        goto done_page;
    }
    data[140u] ^= 0x5au;
    data[(size_t)size - 1u] ^= 0x5au;
    if (qwimage_psb_decode_page(data, (size_t)size, &page) == 0) {
        fprintf(stderr, "psb zip: accepted a corrupt composite stream\n");
        goto done_page;
    }
    data[(size_t)size - 1u] ^= 0x5au;
    printf("psb zip: 16-bit ZIP layer and composite decoded; 2 pages emitted\n");
    rc = 0;
    goto done_data;

done_page:
    free((void *)page.data);
done_data:
    free(data);
    return rc;
}

int main(void)
{
    FILE *file;
    long size;
    uint8_t *data;
    int count;
    int32_t top = 0, left = 0, bottom = 0, right = 0;
    uint16_t channels = 0u;
    QwPageImage page;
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
    if (run_bitmap_layer_check() != 0) {
        return 1;
    }
    if (run_psb_checks() != 0) {
        return 1;
    }
    printf("psd layers: 2 layers decoded (8x4 red, 4x4 blue)\n");
    return 0;
}
