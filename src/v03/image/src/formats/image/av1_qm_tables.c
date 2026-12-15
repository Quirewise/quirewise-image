/* AV1 inverse quantizer matrices (iwt_matrix_ref from libaom,
 * BSD-2-Clause / Alliance for Open Media Patent License 1.0). */
#include "av1_qm_tables.h"
#include "av1_qm_tables_private.h"

/* Level and plane selectors over the per-level matrix arrays. */
const int16_t *const qwav1_iwt_matrix_ref[15][2] = {
    { qwav1_iwt_matrix_level_00[0], qwav1_iwt_matrix_level_00[1] },
    { qwav1_iwt_matrix_level_01[0], qwav1_iwt_matrix_level_01[1] },
    { qwav1_iwt_matrix_level_02[0], qwav1_iwt_matrix_level_02[1] },
    { qwav1_iwt_matrix_level_03[0], qwav1_iwt_matrix_level_03[1] },
    { qwav1_iwt_matrix_level_04[0], qwav1_iwt_matrix_level_04[1] },
    { qwav1_iwt_matrix_level_05[0], qwav1_iwt_matrix_level_05[1] },
    { qwav1_iwt_matrix_level_06[0], qwav1_iwt_matrix_level_06[1] },
    { qwav1_iwt_matrix_level_07[0], qwav1_iwt_matrix_level_07[1] },
    { qwav1_iwt_matrix_level_08[0], qwav1_iwt_matrix_level_08[1] },
    { qwav1_iwt_matrix_level_09[0], qwav1_iwt_matrix_level_09[1] },
    { qwav1_iwt_matrix_level_10[0], qwav1_iwt_matrix_level_10[1] },
    { qwav1_iwt_matrix_level_11[0], qwav1_iwt_matrix_level_11[1] },
    { qwav1_iwt_matrix_level_12[0], qwav1_iwt_matrix_level_12[1] },
    { qwav1_iwt_matrix_level_13[0], qwav1_iwt_matrix_level_13[1] },
    { qwav1_iwt_matrix_level_14[0], qwav1_iwt_matrix_level_14[1] },
};
