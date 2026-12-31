// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// ASign: a biquad held with a1 and a2 negated (a caller that holds -a1, -a2) must give exactly the bytes,
// ok and numerator scale of the standard form, for every format of pack_biquad() and for 32 bit words
// (fixed_words::pack()), over every type and a grid that reaches 1 Hz (where the rounding check refuses filters, so the
// check is tested in both forms).
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "fixed_words.h"
#include "formula_design.h"
#include "micro_dsp_formats.h"
using namespace micro_dsp;
int main() {
  long n = 0, bad = 0;
  for (int type = 0; type <= static_cast<int>(FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ); type++)
    for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
      for (double f = 1.0; f < 24000.0; f *= 1.19)
        for (int g = -24; g <= 24; g += 4)
          for (const double q : {0.1, 0.5, 0.707, 2.0, 20.0}) {
            const Biquad s = design_formula_biquad(fs, static_cast<FilterFormula>(type), f, g, q).biquad;
            Biquad m = design_formula_biquad(fs, static_cast<FilterFormula>(type), f, g, q, 0.5).biquad;
            m.a1 = -m.a1;  // held with a1 and a2 negated, as a caller's own arrays
            m.a2 = -m.a2;
            for (const BiquadFormat *fmt : {&TI_TAS58XX_EQ_FORMAT, &TI_TAS57XX_EQ_FORMAT, &TI_TAS57XX_BASS_ENHANCER_FORMAT,
                                            &TI_AIC32X4_EQ_FORMAT}) {
              uint8_t a[MAX_PACKED_BIQUAD_BYTES] = {}, b[MAX_PACKED_BIQUAD_BYTES] = {};
              const PackResult ra = pack_biquad(*fmt, s, a), rb = pack_biquad(*fmt, m, ASign::A_SIGN_NEGATED, b);
              n++;
              if (ra.ok != rb.ok || ra.numerator_scale != rb.numerator_scale || memcmp(a, b, sizeof a) != 0)
                bad++;
            }
            for (const bool neg : {false, true}) {
              const fixed_words::Result ra = fixed_words::pack(s, 27, neg, Scale::SCALE_FULL_SCALE);
              const fixed_words::Result rb = fixed_words::pack(
                  m, 27, neg, Scale::SCALE_FULL_SCALE, Overflow::OVERFLOW_SCALE_NUMERATOR, ASign::A_SIGN_NEGATED);
              n++;
              if (ra.ok != rb.ok || memcmp(&ra.coefficients, &rb.coefficients, sizeof ra.coefficients) != 0)
                bad++;
            }
          }
  printf("compared %ld, different %ld\n", n, bad);
  return bad != 0;
}
