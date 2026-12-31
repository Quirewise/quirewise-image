/*
 * External C11 consumer of the installed Quirewise::Image package (M8-A2).
 * No source-tree include path is used; this checks the installed public build
 * query against the provider descriptor and filename hints.
 */
#include "quirewise/image/build.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"

#include <stdio.h>
#include <string.h>

int main(void)
{
    const QwProvider *provider = quirewise_image_provider();
    const char *formats[] = {"png", "jpg", "bmp", "gif"};
    const char *names[] = {"sheet.png", "photo.jpg", "icon.bmp", "anim.gif"};
    size_t i;
    int failures = 0;
    if (provider == NULL || qwimage_build_profile() == NULL ||
        qwimage_build_profile()[0] == '\0') {
        return 2;
    }
    if (provider->format_count != qwimage_build_format_count() ||
        provider->format_count != qwimage_build_format_count()) {
        return 3;
    }
    if (qwimage_build_format_enabled(NULL) != 0 ||
        qwimage_build_format_enabled("not-a-format") != 0) {
        return 4;
    }
    for (i = 0u; i < sizeof(formats) / sizeof(formats[0]); ++i) {
        int enabled = qwimage_build_format_enabled(formats[i]);
        if ((qwimage_pixels_name_is_supported(names[i]) != 0) != (enabled != 0)) {
            fprintf(stderr, "hint mismatch for %s\n", formats[i]);
            ++failures;
        }
    }
    if (qwimage_build_format_at(qwimage_build_format_count()) != NULL ||
        qwimage_build_target_at(qwimage_build_target_count()) != NULL) {
        return 5;
    }
    printf("C11 consumer ok: profile=%s formats=%zu targets=%zu\n",
           qwimage_build_profile(), qwimage_build_format_count(),
           qwimage_build_target_count());
    return failures == 0 ? 0 : 1;
}
