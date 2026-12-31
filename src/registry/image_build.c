/*
 * Runtime view of the compile-time Image format selection (M8-A2).
 *
 * The profile name and per-format switches come from image_build_features.h;
 * this translation unit is the single place that turns them into the public
 * query surface and keeps the exported format/target lists in registry order.
 */

#include "quirewise/image/build.h"

#include "image_build_features.h"
#include "image_registry.h"

#include <string.h>

typedef struct QwImageBuildFormat {
    const char *id;
    int enabled;
} QwImageBuildFormat;

static const QwImageBuildFormat qw_image_build_formats[] = {
    {"png", QWIMAGE_ENABLE_FORMAT_PNG},
    {"jpg", QWIMAGE_ENABLE_FORMAT_JPG},
    {"bmp", QWIMAGE_ENABLE_FORMAT_BMP},
    {"tiff", QWIMAGE_ENABLE_FORMAT_TIFF},
    {"gif", QWIMAGE_ENABLE_FORMAT_GIF},
    {"webp", QWIMAGE_ENABLE_FORMAT_WEBP},
    {"jp2", QWIMAGE_ENABLE_FORMAT_JP2},
    {"psd", QWIMAGE_ENABLE_FORMAT_PSD},
    {"tga", QWIMAGE_ENABLE_FORMAT_TGA},
    {"qoi", QWIMAGE_ENABLE_FORMAT_QOI},
    {"ppm", QWIMAGE_ENABLE_FORMAT_PPM},
    {"hdr", QWIMAGE_ENABLE_FORMAT_HDR},
    {"sgi", QWIMAGE_ENABLE_FORMAT_SGI},
    {"pcx", QWIMAGE_ENABLE_FORMAT_PCX},
    {"dcm", QWIMAGE_ENABLE_FORMAT_DCM},
    {"ico", QWIMAGE_ENABLE_FORMAT_ICO},
    {"dds", QWIMAGE_ENABLE_FORMAT_DDS},
    {"pfm", QWIMAGE_ENABLE_FORMAT_PFM},
    {"ras", QWIMAGE_ENABLE_FORMAT_RAS},
    {"wbmp", QWIMAGE_ENABLE_FORMAT_WBMP},
    {"xbm", QWIMAGE_ENABLE_FORMAT_XBM},
    {"xpm", QWIMAGE_ENABLE_FORMAT_XPM},
    {"pam", QWIMAGE_ENABLE_FORMAT_PAM},
    {"pnm", QWIMAGE_ENABLE_FORMAT_PNM},
    {"cur", QWIMAGE_ENABLE_FORMAT_CUR},
    {"mng", QWIMAGE_ENABLE_FORMAT_MNG},
    {"psb", QWIMAGE_ENABLE_FORMAT_PSB},
    {"miff", QWIMAGE_ENABLE_FORMAT_MIFF},
    {"exr", QWIMAGE_ENABLE_FORMAT_EXR},
    {"jng", QWIMAGE_ENABLE_FORMAT_JNG},
    {"fits", QWIMAGE_ENABLE_FORMAT_FITS},
    {"cal", QWIMAGE_ENABLE_FORMAT_CAL},
    {"vicar", QWIMAGE_ENABLE_FORMAT_VICAR},
    {"dpx", QWIMAGE_ENABLE_FORMAT_DPX},
    {"avs", QWIMAGE_ENABLE_FORMAT_AVS},
    {"mtv", QWIMAGE_ENABLE_FORMAT_MTV},
    {"dib", QWIMAGE_ENABLE_FORMAT_DIB},
    {"palm", QWIMAGE_ENABLE_FORMAT_PALM},
    {"xwd", QWIMAGE_ENABLE_FORMAT_XWD},
    {"sixel", QWIMAGE_ENABLE_FORMAT_SIXEL},
    {"imtxt", QWIMAGE_ENABLE_FORMAT_IMTXT},
    {"viff", QWIMAGE_ENABLE_FORMAT_VIFF},
    {"otb", QWIMAGE_ENABLE_FORMAT_OTB},
    {"mat", QWIMAGE_ENABLE_FORMAT_MAT},
    {"ff", QWIMAGE_ENABLE_FORMAT_FF},
    {"dcx", QWIMAGE_ENABLE_FORMAT_DCX},
    {"apng", QWIMAGE_ENABLE_FORMAT_APNG},
    {"aai", QWIMAGE_ENABLE_FORMAT_AAI},
    {"wpg", QWIMAGE_ENABLE_FORMAT_WPG},
    {"xv", QWIMAGE_ENABLE_FORMAT_XV},
    {"cin", QWIMAGE_ENABLE_FORMAT_CIN},
    {"ipl", QWIMAGE_ENABLE_FORMAT_IPL},
    {"pgx", QWIMAGE_ENABLE_FORMAT_PGX},
    {"pdb", QWIMAGE_ENABLE_FORMAT_PDB},
    {"vips", QWIMAGE_ENABLE_FORMAT_VIPS},
    {"sf3", QWIMAGE_ENABLE_FORMAT_SF3},
    {"art", QWIMAGE_ENABLE_FORMAT_ART},
    {"pict", QWIMAGE_ENABLE_FORMAT_PICT},
    {"fl32", QWIMAGE_ENABLE_FORMAT_FL32},
    {"avif", QWIMAGE_ENABLE_FORMAT_AVIF},
    {"heic", QWIMAGE_ENABLE_FORMAT_HEIC},
    {"jxl", QWIMAGE_ENABLE_FORMAT_JXL}};

const char *qwimage_build_profile(void)
{
    return QWIMAGE_BUILD_PROFILE_NAME;
}

int qwimage_build_format_enabled(const char *format)
{
    size_t i;
    if (format == NULL) {
        return 0;
    }
    for (i = 0u; i < sizeof(qw_image_build_formats) /
                         sizeof(qw_image_build_formats[0]);
         ++i) {
        if (strcmp(qw_image_build_formats[i].id, format) == 0) {
            return qw_image_build_formats[i].enabled != 0;
        }
    }
    return 0;
}

size_t qwimage_build_format_count(void)
{
    size_t count = 0u;
    (void)qwimage_registry_formats(&count);
    return count;
}

const char *qwimage_build_format_at(size_t index)
{
    const char *const *formats;
    size_t count = 0u;
    formats = qwimage_registry_formats(&count);
    return index < count ? formats[index] : NULL;
}

size_t qwimage_build_target_count(void)
{
    size_t count = 0u;
    (void)qwimage_registry_targets(&count);
    return count;
}

const char *qwimage_build_target_at(size_t index)
{
    const char *const *targets;
    size_t count = 0u;
    targets = qwimage_registry_targets(&count);
    return index < count ? targets[index] : NULL;
}
