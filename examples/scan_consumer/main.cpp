// Installed-package C++17 consumer for the optional Image scan session.
#include <quirewise/image/scan.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>

int main() {
    std::array<std::uint8_t, 8 * 8> img{};
    img.fill(64u);
    QwImagePixels src{};
    src.pixels = img.data(); src.size = img.size(); src.stride = 8u;
    src.width = 8u; src.height = 8u; src.format = QWIMAGE_PIXEL_GRAY8;
    QwImageScanSession *s = nullptr;
    QwImageScanDiagnostic diag{};
    qwimage_scan_diagnostic_init(&diag);
    if (qwimage_scan_session_create_from_pixels(&src, nullptr, &s, &diag) != QW_STATUS_OK)
        return 1;
    QwImageScanIlluminationParams ip{};
    qwimage_scan_illumination_params_init(&ip);
    QwImageScanApplyOptions apply{};
    qwimage_scan_apply_options_init(&apply);
    std::uint64_t id = 0;
    if (qwimage_scan_apply_illumination(s, &ip, &apply, &id, &diag) != QW_STATUS_OK || id != 2u)
        return 2;
    if (qwimage_scan_session_undo(s, nullptr, &diag) != QW_STATUS_OK ||
        qwimage_scan_session_current_id(s) != 1u) return 3;
    qwimage_scan_session_release(s);
    std::cout << "image scan C++ consumer passed abi=" << qwimage_scan_abi_version() << "\n";
    return 0;
}
