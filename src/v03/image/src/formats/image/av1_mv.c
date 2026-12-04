/* AV1 motion-vector syntax reader (used by intra block copy).
 *
 * The default nmv_context values are the normative AV1 defaults from the
 * specification (section 9.3), extracted from libaom (BSD-2-Clause).
 * Intra block copy uses the separate `ndvc` counters, whose default CDFs
 * equal the default nmv_context.
 */
#include "av1_mv.h"

#define AOM_ICDF(x) (32768u - (unsigned)(x))
#define AOM_CDF2(a0) AOM_ICDF(a0), AOM_ICDF(32768u), 0
#define AOM_CDF4(a0, a1, a2) \
    AOM_ICDF(a0), AOM_ICDF(a1), AOM_ICDF(a2), AOM_ICDF(32768u), 0
#define AOM_CDF11(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9)                  \
    AOM_ICDF(a0), AOM_ICDF(a1), AOM_ICDF(a2), AOM_ICDF(a3), AOM_ICDF(a4),  \
        AOM_ICDF(a5), AOM_ICDF(a6), AOM_ICDF(a7), AOM_ICDF(a8),            \
        AOM_ICDF(a9), AOM_ICDF(32768u), 0

const QwAv1NmvContext qwav1_nmv_default = {
    { AOM_CDF4(4096, 11264, 19328) },
    { {
        { AOM_CDF11(28672, 30976, 31858, 32320, 32551, 32656, 32740, 32757,
                    32762, 32767) },
        { { AOM_CDF4(16384, 24576, 26624) },
          { AOM_CDF4(12288, 21248, 24128) } },
        { AOM_CDF4(8192, 17408, 21248) },
        { AOM_CDF2(128 * 128) },
        { AOM_CDF2(160 * 128) },
        { AOM_CDF2(128 * 128) },
        { AOM_CDF2(216 * 128) },
        { { AOM_CDF2(128 * 136) },
          { AOM_CDF2(128 * 140) },
          { AOM_CDF2(128 * 148) },
          { AOM_CDF2(128 * 160) },
          { AOM_CDF2(128 * 176) },
          { AOM_CDF2(128 * 192) },
          { AOM_CDF2(128 * 224) },
          { AOM_CDF2(128 * 234) },
          { AOM_CDF2(128 * 234) },
          { AOM_CDF2(128 * 240) } },
      },
      {
        { AOM_CDF11(28672, 30976, 31858, 32320, 32551, 32656, 32740, 32757,
                    32762, 32767) },
        { { AOM_CDF4(16384, 24576, 26624) },
          { AOM_CDF4(12288, 21248, 24128) } },
        { AOM_CDF4(8192, 17408, 21248) },
        { AOM_CDF2(128 * 128) },
        { AOM_CDF2(160 * 128) },
        { AOM_CDF2(128 * 128) },
        { AOM_CDF2(216 * 128) },
        { { AOM_CDF2(128 * 136) },
          { AOM_CDF2(128 * 140) },
          { AOM_CDF2(128 * 148) },
          { AOM_CDF2(128 * 160) },
          { AOM_CDF2(128 * 176) },
          { AOM_CDF2(128 * 192) },
          { AOM_CDF2(128 * 224) },
          { AOM_CDF2(128 * 234) },
          { AOM_CDF2(128 * 234) },
          { AOM_CDF2(128 * 240) } },
      } },
};
