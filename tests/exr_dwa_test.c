#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/base/page_contract.h"

int qwimage_exr_decode_page(const void *data, size_t size,
                            QwBasePageImage *out_page);

#ifndef QUIREWISE_EXR_DWA_DIR
#define QUIREWISE_EXR_DWA_DIR "."
#endif

/* DWAA and DWAB chunks are decoded and compared against the ImageMagick
 * rendering of the same files (the fixtures are written by ImageMagick with
 * -compress DWAA/DWAB).  ImageMagick's EXR writer always emits HALF channels,
 * so the FLOAT fixture is the HALF file with the channel list and the block's
 * classification rules retyped to FLOAT; ImageMagick decodes that file to the
 * same pixels, since a FLOAT encoder quantises the source to HALF the same
 * way before the DCT. */

typedef struct QwDwaCase {
    const char *name;
    const char *oracle;
    unsigned width;
    unsigned height;
    unsigned tolerance;
} QwDwaCase;

static uint8_t *read_file(const char *path, size_t *out_size)
{
    FILE *file;
    long size;
    uint8_t *data;

    file = fopen(path, "rb");
    if (file == NULL) return NULL;
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size <= 0) {
        fclose(file);
        return NULL;
    }
    data = (uint8_t *)malloc((size_t)size);
    if (data == NULL || fread(data, 1, (size_t)size, file) != (size_t)size) {
        fclose(file);
        free(data);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)size;
    return data;
}

static int check_case(const QwDwaCase *test)
{
    char path[1024];
    size_t size = 0u;
    uint8_t *data;
    QwBasePageImage page;
    uint8_t *reference;
    size_t reference_size = 0u;
    int failures = 0;

    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_EXR_DWA_DIR, test->name);
    data = read_file(path, &size);
    if (data == NULL) {
        printf("exr dwa: %s not found, skipped\n", test->name);
        return 0;
    }
    snprintf(path, sizeof(path), "%s/%s", QUIREWISE_EXR_DWA_DIR, test->oracle);
    reference = read_file(path, &reference_size);
    if (reference == NULL) {
        printf("exr dwa: %s oracle missing, skipped\n", test->oracle);
        free(data);
        return 0;
    }
    memset(&page, 0, sizeof(page));
    if (qwimage_exr_decode_page(data, size, &page) != 0 || page.data == NULL) {
        fprintf(stderr, "exr dwa: %s failed to decode\n", test->name);
        free(data);
        free(reference);
        return 1;
    }
    if (page.width != test->width || page.height != test->height ||
        page.kind != QW_PAGE_IMAGE_RGB24) {
        fprintf(stderr, "exr dwa: %s wrong geometry\n", test->name);
        failures++;
    } else if (reference_size != (size_t)test->width * test->height * 3u) {
        fprintf(stderr, "exr dwa: %s oracle size mismatch\n", test->name);
        failures++;
    } else {
        size_t total = (size_t)test->width * test->height * 3u;
        size_t index;
        size_t mismatches = 0u;
        int worst = 0;
        for (index = 0u; index < total; ++index) {
            int difference =
                (int)page.data[index] - (int)reference[index];
            if (difference < 0) difference = -difference;
            if (difference != 0) mismatches++;
            if (difference > worst) worst = difference;
        }
        if (worst > (int)test->tolerance) {
            fprintf(stderr,
                    "exr dwa: %s differs (max=%d, mismatches=%lu/%lu)\n",
                    test->name, worst, (unsigned long)mismatches,
                    (unsigned long)total);
            failures++;
        }
    }
    free((void *)page.data);
    free(data);
    free(reference);
    return failures;
}

/* A DWA chunk with a corrupt header must be rejected instead of decoding. */
static int check_corrupt(void)
{
    char path[1024];
    size_t size = 0u;
    uint8_t *data;
    QwBasePageImage page;

    snprintf(path, sizeof(path), "%s/exr_dwaa_32x16.exr", QUIREWISE_EXR_DWA_DIR);
    data = read_file(path, &size);
    if (data == NULL) return 0;
    memset(&page, 0, sizeof(page));
    data[size / 2u] ^= 0xFFu;
    if (qwimage_exr_decode_page(data, size, &page) == 0 && page.data != NULL) {
        free((void *)page.data);
        free(data);
        fprintf(stderr, "exr dwa: corrupt fixture decoded\n");
        return 1;
    }
    free(data);
    return 0;
}

/* Mutating the compressed chunks must never crash or hang the reader. */
static int check_mutations(void)
{
    char path[1024];
    size_t size = 0u;
    uint8_t *data;
    uint8_t *work;
    uint32_t state = UINT32_C(0x9e3779b9);
    unsigned run;

    snprintf(path, sizeof(path), "%s/exr_dwaa_64x48.exr", QUIREWISE_EXR_DWA_DIR);
    data = read_file(path, &size);
    if (data == NULL) return 0;
    work = (uint8_t *)malloc(size);
    if (work == NULL) {
        free(data);
        return 1;
    }
    for (run = 0u; run < 64u; ++run) {
        QwBasePageImage page;
        unsigned flips = 1u + (run % 4u);
        unsigned index;
        memcpy(work, data, size);
        memset(&page, 0, sizeof(page));
        for (index = 0u; index < flips; ++index) {
            size_t position;
            state ^= state << 13u;
            state ^= state >> 17u;
            state ^= state << 5u;
            position = size / 2u + (size_t)(state % (uint32_t)(size - size / 2u));
            work[position] = (uint8_t)(work[position] ^
                                       (uint8_t)(1u << (state & 7u)));
        }
        if (qwimage_exr_decode_page(work, size, &page) == 0 &&
            page.data != NULL) {
            free((void *)page.data);
        }
    }
    free(work);
    free(data);
    return 0;
}

int main(void)
{
    static const QwDwaCase cases[] = {
        {"exr_dwaa_32x16.exr", "exr_dwaa_32x16.exr.rgb24", 32, 16, 0},
        {"exr_dwab_32x16.exr", "exr_dwab_32x16.exr.rgb24", 32, 16, 0},
        {"exr_dwaa_64x48.exr", "exr_dwaa_64x48.exr.rgb24", 64, 48, 0},
        {"exr_dwaa_float_32x16.exr", "exr_dwaa_float_32x16.exr.rgb24", 32, 16,
         0},
        {"exr_dwaa_odd_30x13.exr", "exr_dwaa_odd_30x13.exr.rgb24", 30, 13, 0},
        {"exr_dwaa_flat_24x16.exr", "exr_dwaa_flat_24x16.exr.rgb24", 24, 16,
         0},
        {"exr_dwaa_legacy_32x16.exr", "exr_dwaa_legacy_32x16.exr.rgb24", 32, 16,
         0},
        {"exr_dwab_noise_41x29.exr", "exr_dwab_noise_41x29.exr.rgb24", 41, 29,
         0},
        {"exr_dwab_tall_32x300.exr", "exr_dwab_tall_32x300.exr.rgb24", 32, 300,
         0},
        {"exr_dwaa_rgba_32x16.exr", "exr_dwaa_rgba_32x16.exr.rgb24", 32, 16,
         0}};
    int failures = 0;
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        failures += check_case(&cases[index]);
    }
    failures += check_corrupt();
    failures += check_mutations();
    if (failures != 0) return 1;
    printf("exr dwa: DWAA and DWAB decode matches the oracle\n");
    return 0;
}
