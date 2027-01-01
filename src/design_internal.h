// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Internal: the formulas and design functions the library uses and the tests reach
#pragma once

#include <cstdint>

#include "double_bits.h"
#include "micro_dsp.h"

namespace micro_dsp::internal {

/// The formulas design_biquad() designs with: each value is one way of calculating a biquad, with the caller's Q
/// the profile and the filter type pick one; formulas and sources see docs/FILTERS.md
enum class FilterFormula : uint8_t {
  FILTER_FORMULA_EQUALIZER,  // boost / cut, Zolzer; band edges at the mean of the powers at 0 dB and the peak
  FILTER_FORMULA_PEAKING,    // boost / cut, RBJ cookbook peakingEQ; band edges at half the gain in dB
  FILTER_FORMULA_PEAKING_3DB_FROM_PEAK,  // boost / cut, Orfanidis; band edges 3 dB below the peak
  FILTER_FORMULA_BASS_SHELF,  // RBJ lowShelf with Q 1/sqrt(2); f = half gain up to +-6dB, beyond 3dB short of full gain
  FILTER_FORMULA_TREBLE_SHELF,           // RBJ highShelf with Q 1/sqrt(2); frequency as for FILTER_FORMULA_BASS_SHELF
  FILTER_FORMULA_LOW_SHELF,              // RBJ cookbook lowShelf
  FILTER_FORMULA_HIGH_SHELF,             // RBJ cookbook highShelf
  FILTER_FORMULA_LOW_PASS_FIRST_ORDER,   // 1st order Butterworth, -3 dB at the frequency; gain sets pass band level
  FILTER_FORMULA_HIGH_PASS_FIRST_ORDER,  // 1st order Butterworth, -3 dB at the frequency; gain sets the pass band level
  FILTER_FORMULA_LOW_PASS,   // 2nd order, Q 0.707 is Butterworth, Q 0.5 Linkwitz-Riley; gain sets pass band level
  FILTER_FORMULA_HIGH_PASS,  // 2nd order, Q 0.707 is Butterworth, Q 0.5 Linkwitz-Riley; gain sets pass band level
  FILTER_FORMULA_LOW_PASS_CHEBYSHEV,   // 2nd order Chebyshev type I; gain sets pass band level
  FILTER_FORMULA_HIGH_PASS_CHEBYSHEV,  // 2nd order Chebyshev type I; gain sets pass band level
  FILTER_FORMULA_NOTCH,                // no gain, bandwidth = frequency / Q
  FILTER_FORMULA_NOTCH_RBJ,            // RBJ cookbook notch: no gain, Q as RBJ defines it
  FILTER_FORMULA_BAND_PASS,            // no gain, bandwidth = frequency / Q
  FILTER_FORMULA_BAND_PASS_RBJ,  // RBJ cookbook BPF, 0 dB at the peak, not centred between the band edges: no gain
  FILTER_FORMULA_ALL_PASS_FIRST_ORDER,       // 1st order all pass, phase -90 degrees at the frequency; no gain, no Q
  FILTER_FORMULA_ALL_PASS_SECOND_ORDER,      // 2nd order all pass, phase -180 degrees at the frequency; no gain
  FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ,  // RBJ cookbook APF (2nd order all pass): no gain, Q as RBJ defines it
};

/// The five coefficients all finite (a test of the bits, no floating point call)
inline bool all_finite(const Biquad &b) {
  return finite(b.b0) && finite(b.b1) && finite(b.b2) && finite(b.a1) && finite(b.a2);
}

/// Designs one formula with the caller's Q and shelf rule: what design_biquad() does once the profile and the filter
/// type have picked the formula and the Q; ok false, with the flat biquad, for an impossible input; validated is
/// design_biquad()'s to set
DesignResult design_formula(double sample_rate, FilterFormula type, double frequency, double gain_db, double q,
                            double ripple_db, ShelfRule shelf_rule) noexcept;

/// The Q for a bandwidth in Hz by the rule: Q = f / BW, or the bandwidth measured on the prewarped frequency axis
/// 0 for impossible inputs
double q_from_bandwidth_hz(double sample_rate, BandwidthToQ rule, double bandwidth_hz,
                           double center_frequency) noexcept;

/// The Q for an equalizer bandwidth in Hz measured on the prewarped frequency axis: pi f / (Fs tan(pi BW / Fs))
double q_from_prewarped_bandwidth(double bandwidth_hz, double sample_rate, double frequency) noexcept;

}  // namespace micro_dsp::internal
