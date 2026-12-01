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

/* DWAA and DWAB compression are not decoded yet: the reader must reject those
 * files cleanly instead of crashing or emitting a partial image. */
static int check_rejected(const char *path)
{
    FILE *file;
    long size;
    uint8_t *data;
    QwBasePageImage page;
    int status;

    file = fopen(path, "rb");
    if (file == NULL) {
        printf("exr dwa: %s not found, skipped\n", path);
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
    memset(&page, 0, sizeof(page));
    status = qwimage_exr_decode_page(data, (size_t)size, &page);
    free(data);
    if (status == 0 && page.data != NULL) {
        fprintf(stderr, "exr dwa: %s decoded although DWA is unsupported\n",
                path);
        return 1;
    }
    return 0;
}

int main(void)
{
    int failures = 0;
    failures += check_rejected(QUIREWISE_EXR_DWA_DIR "/exr_dwaa_32x16.exr");
    failures += check_rejected(QUIREWISE_EXR_DWA_DIR "/exr_dwab_32x16.exr");
    if (failures != 0) {
        return 1;
    }
    printf("exr dwa: DWAA and DWAB are rejected cleanly\n");
    return 0;
}