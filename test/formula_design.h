// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The tests' way to one private formula: the design code that design_biquad() reaches once the profile and the filter
// type have picked the formula and the Q (the shelf rule is the TAS58xx one, beyond 6 dB, as the library's first
// formula function had it)
#pragma once

#include "design_internal.h"
#include "micro_dsp.h"

namespace micro_dsp {

using internal::FilterFormula;

// The 0.2.1 name of the flat biquad, for the copies of references written before FLAT_BIQUAD
inline constexpr Biquad ALL_PASS_BIQUAD = FLAT_BIQUAD;

inline DesignResult design_formula_biquad(double sample_rate, FilterFormula formula, double frequency, double gain_db,
                                          double q, double ripple_db = 0.5) noexcept {
  return internal::design_formula(sample_rate, formula, frequency, gain_db, q, ripple_db,
                                  ShelfRule::SHELF_RULE_BEYOND_6DB);
}

}  // namespace micro_dsp
