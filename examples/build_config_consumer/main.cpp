// External C++17 consumer of the installed Quirewise::Image package (M8-A2).
#include "quirewise/image/build.h"
#include "quirewise/image/image.h"
#include "quirewise/image/pixels.h"

#include <iostream>
#include <string>

int main()
{
    const QwProvider *provider = quirewise_image_provider();
    if (provider == nullptr || qwimage_build_profile() == nullptr) {
        return 2;
    }
    const std::string profile = qwimage_build_profile();
    const bool png = qwimage_build_format_enabled("png") != 0;
    const bool jpg = qwimage_build_format_enabled("jpg") != 0;
    if (profile.empty() || provider->format_count != qwimage_build_format_count() ||
        png != (qwimage_pixels_name_is_supported("x.png") != 0) ||
        jpg != (qwimage_pixels_name_is_supported("x.jpg") != 0)) {
        return 3;
    }
    if (qwimage_build_format_at(qwimage_build_format_count()) != nullptr ||
        qwimage_build_target_at(qwimage_build_target_count()) != nullptr) {
        return 4;
    }
    std::cout << "C++17 consumer ok: profile=" << profile
              << " formats=" << qwimage_build_format_count()
              << " targets=" << qwimage_build_target_count() << std::endl;
    return 0;
}
