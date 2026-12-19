/* Repeated codec open/read/close cycles.
 *
 * HEVC intra decoding allocates a slice-level SAO map that must be released
 * together with the decoder. Under LeakSanitizer this loop exposes a missed
 * release as a leak; without a detector it still exercises the ownership path
 * and keeps the codec result stable across iterations. */

#include <stdio.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/image/image.h"

#ifndef QUIREWISE_IMAGE_LIFECYCLE_DATA_DIR
#define QUIREWISE_IMAGE_LIFECYCLE_DATA_DIR "tests/data/formats"
#endif

typedef struct QwLifecycleCase {
    const char *name;
    const char *format;
} QwLifecycleCase;

static const QwLifecycleCase cases[] = {
    {"heic_intra_32x24.heic", "heic"},
    {"heic_rows_128x96.heic", "heic"},
    {"avif_plain_32x24.avif", "avif"},
    {"jxl_lossless_32x24.jxl", "jxl"},
};

static int failures;

int main(void) {
    QwError error;
    size_t index;
    memset(&error, 0, sizeof(error));
    if (quirewise_image_register(&error) != QW_STATUS_OK) {
        printf("FAIL: cannot register the image provider\n");
        return 1;
    }
    for (index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        char path[1024];
        size_t iteration;
        snprintf(path, sizeof(path), "%s/%s",
                 QUIREWISE_IMAGE_LIFECYCLE_DATA_DIR, cases[index].name);
        for (iteration = 0; iteration < 100u; ++iteration) {
            QwReadOptions options;
            QwDocument *document = NULL;
            QwStatus status;
            qw_read_options_init(&options);
            options.format_hint = cases[index].format;
            options.source_path = path;
            status = qw_read_path(path, &options, &document, NULL);
            if (status != QW_STATUS_OK || document == NULL) {
                printf("FAIL %s: read_path iteration %zu (status %d)\n",
                       cases[index].name, iteration, (int)status);
                failures += 1;
                break;
            }
            qw_document_free(document);
        }
    }
    qw_registry_clear();
    if (failures != 0) {
        return 1;
    }
    printf("image_codec_lifecycle_test: %zu codec(s) passed\n",
           sizeof(cases) / sizeof(cases[0]));
    return 0;
}
