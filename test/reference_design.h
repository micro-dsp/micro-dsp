// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

#pragma once

#include "formula_design.h"
#include "micro_dsp.h"

namespace micro_dsp::reference {

/// Five words, b0 b1 b2 a1 a2
struct FixedCoefficients {
  int32_t b0, b1, b2, a1, a2;
};

/// The unoptimised design_formula_biquad(), same arguments and results as micro_dsp::design_formula_biquad()
Biquad design_formula_biquad(double sample_rate, FilterFormula type, double frequency, double gain_db, double q,
                             double ripple_db = 0.5);

/// A plain to_fixed_biquad(), written with ldexp, round and fmax. The biquad version saturates a1 and a2 instead of
/// failing, and always scales b0, b1, b2 to fit (as pack_biquad() does with Overflow::OVERFLOW_SCALE_NUMERATOR).
int32_t to_fixed_biquad(double value, uint8_t fraction_bits, Scale scale = Scale::SCALE_POWER_OF_TWO);
FixedCoefficients to_fixed_biquad(const Biquad &biquad, uint8_t fraction_bits, bool negate_a = false,
                                  Scale scale = Scale::SCALE_POWER_OF_TWO);

/// linkwitz_transform(), written plainly
Biquad linkwitz_transform(double f0, double q0, double fp, double qp, double sample_rate);

}  // namespace micro_dsp::reference
