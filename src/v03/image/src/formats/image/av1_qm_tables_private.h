#ifndef QUIREWISE_IMAGE_AV1_QM_TABLES_PRIVATE_H
#define QUIREWISE_IMAGE_AV1_QM_TABLES_PRIVATE_H

#include <stdint.h>

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_AV1_QM_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_AV1_QM_LOCAL
#endif

#include "av1_qm_tables.h"

QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_00[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_01[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_02[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_03[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_04[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_05[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_06[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_07[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_08[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_09[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_10[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_11[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_12[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_13[2][QWAV1_QM_TOTAL_SIZE];
QW_AV1_QM_LOCAL extern const int16_t qwav1_iwt_matrix_level_14[2][QWAV1_QM_TOTAL_SIZE];

#endif /* QUIREWISE_IMAGE_AV1_QM_TABLES_PRIVATE_H */
