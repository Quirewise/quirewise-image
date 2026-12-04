#ifndef QUIREWISE_IMAGE_AV1_MV_H
#define QUIREWISE_IMAGE_AV1_MV_H

#include <stdint.h>

typedef struct QwAv1NmvComponent {
    uint16_t classes_cdf[12];
    uint16_t class0_fp_cdf[2][5];
    uint16_t fp_cdf[5];
    uint16_t sign_cdf[3];
    uint16_t class0_hp_cdf[3];
    uint16_t hp_cdf[3];
    uint16_t class0_cdf[3];
    uint16_t bits_cdf[10][3];
} QwAv1NmvComponent;

typedef struct QwAv1NmvContext {
    uint16_t joints_cdf[5];
    QwAv1NmvComponent comps[2];
} QwAv1NmvContext;

extern const QwAv1NmvContext qwav1_nmv_default;

#endif
