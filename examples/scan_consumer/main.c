/* Installed-package C11 consumer for the optional Image scan session.
 * Built in an empty directory with find_package(QuirewiseImage CONFIG). */
#include <quirewise/image/scan.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    uint8_t img[32 * 32];
    QwImagePixels src;
    QwImageScanSession *s = NULL;
    QwImageScanDiagnostic diag;
    QwImageScanCropParams cp;
    QwImageScanCrop det;
    QwImageScanApplyOptions apply;
    QwImagePixels snap;
    uint64_t id = 0;
    unsigned x, y;
    for (y = 0; y < 32u; ++y)
        for (x = 0; x < 32u; ++x)
            img[y * 32u + x] = (x >= 8u && x < 24u && y >= 8u && y < 24u) ? 0u : 255u;
    memset(&src, 0, sizeof(src));
    src.pixels = img; src.size = sizeof(img); src.stride = 32u;
    src.width = 32u; src.height = 32u; src.format = QWIMAGE_PIXEL_GRAY8;
    qwimage_scan_diagnostic_init(&diag);
    if (qwimage_scan_session_create_from_pixels(&src, NULL, &s, &diag) != QW_STATUS_OK ||
        qwimage_scan_abi_version() != 1u) return 1;
    qwimage_scan_crop_params_init(&cp);
    cp.padding = 2u;
    memset(&det, 0, sizeof(det));
    if (qwimage_scan_detect_crop(s, &cp, NULL, &det, &diag) != QW_STATUS_OK ||
        det.state != QWIMAGE_SCAN_DETECTION_FOUND || det.width != 20u ||
        det.height != 20u) return 2;
    qwimage_scan_apply_options_init(&apply);
    if (qwimage_scan_apply_crop(s, &det, &apply, &id, &diag) != QW_STATUS_OK ||
        id != 2u || qwimage_scan_session_current_id(s) != 2u) return 3;
    memset(&snap, 0, sizeof(snap));
    if (qwimage_scan_session_snapshot_copy(s, 1u, &snap, NULL, &diag) != QW_STATUS_OK ||
        snap.width != 32u || snap.height != 32u) return 4;
    qwimage_pixels_release(&snap);
    if (qwimage_scan_session_undo(s, NULL, &diag) != QW_STATUS_OK ||
        qwimage_scan_session_current_id(s) != 1u) return 5;
    qwimage_scan_session_release(s);
    printf("image scan C consumer passed abi=%u\n", (unsigned)qwimage_scan_abi_version());
    return 0;
}
