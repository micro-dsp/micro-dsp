// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// NaN and infinity are decided from the bits, so a build with -ffast-math -ffinite-math-only (built that way by
// run.sh, library included) refuses them as the normal build does; see docs/FILTERS.md#nan
#include <bit>
#include <cstdint>
#include <cstdio>

#include "formula_design.h"
#include "micro_dsp.h"

using namespace micro_dsp;

static int failures = 0;

static void expect(bool ok, const char *what) {
  if (!ok) {
    failures++;
    std::printf("FAIL: %s\n", what);
  }
}

// not a number, and infinity, made from bits and held in volatile so the compiler cannot see through them
static double make_nan() {
  volatile uint64_t bits = 0x7ff8000000000000ULL;
  return std::bit_cast<double>(bits);
}
static double make_inf() {
  volatile uint64_t bits = 0x7ff0000000000000ULL;
  return std::bit_cast<double>(bits);
}
static bool is_nan_bits(double x) {
  return (std::bit_cast<uint64_t>(x) & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL;
}

int main() {
  const double nan = make_nan(), inf = make_inf();
  const double bad[] = {nan, inf, -inf};
  const Biquad peak = design_formula_biquad(48000, FilterFormula::FILTER_FORMULA_PEAKING, 1000, 6, 2, 0).biquad;

  expect(to_fixed_word(nan, 27) == 0, "to_fixed_word of NaN is 0");
  expect(to_fixed_word(inf, 27) == INT32_MAX && to_fixed_word(-inf, 27) == INT32_MIN,
         "to_fixed_word saturates infinity");
  expect(to_fixed_word(1e300, 27) == INT32_MAX && to_fixed_word(-1e300, 27) == INT32_MIN, "to_fixed_word saturates");

  for (double x : bad) {
    expect(q_from_octaves(48000, x, 1000) == 0 && q_from_octaves(x, 1, 1000) == 0 && q_from_octaves(48000, 1, x) == 0,
           "q_from_octaves refuses it");
    expect(all_pass_frequency_from_delay(48000, x) == 0 && all_pass_frequency_from_delay(x, 0.001) == 0 &&
               all_pass_frequency_from_delay(48000, 0.0001, x) == 0,
           "all_pass_frequency_from_delay refuses it");
    expect(bandwidth_hz_from_octaves(1, x) == 0 && bandwidth_hz_from_octaves(x, 1000) == 0,
           "bandwidth_hz_from_octaves refuses it");
    for (const DacProfile *dac : {&STANDARD_PROFILE, &TI_TAS57XX_PROFILE, &TI_AIC3XXX_PROFILE})
      expect(internal::q_from_bandwidth_hz(48000, dac->bandwidth_to_q, x, 1000) == 0 &&
                 internal::q_from_bandwidth_hz(x, dac->bandwidth_to_q, 100, 1000) == 0 &&
                 internal::q_from_bandwidth_hz(48000, dac->bandwidth_to_q, 100, x) == 0,
             "q_from_bandwidth_hz refuses it");
    for (FilterFormula f :
         {FilterFormula::FILTER_FORMULA_PEAKING, FilterFormula::FILTER_FORMULA_BAND_PASS,
          FilterFormula::FILTER_FORMULA_LOW_PASS, FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED}) {
      expect(!design_formula_biquad(x, f, 1000, 3, 1, 0).ok, "design with it as the sample rate refused");
      expect(!design_formula_biquad(48000, f, x, 3, 1, 0).ok, "design with it as the frequency refused");
      expect(!design_formula_biquad(48000, f, 1000, x, 1, 0).ok, "design with it as the gain refused");
      expect(!design_formula_biquad(48000, f, 1000, 3, x, 0).ok, "design with it as the Q refused");
    }
    expect(
        !design_linkwitz_transform(48000, x, 0.7, 20, 0.5).ok && !design_linkwitz_transform(48000, 50, x, 20, 0.5).ok &&
            !design_linkwitz_transform(48000, 50, 0.7, x, 0.5).ok &&
            !design_linkwitz_transform(48000, 50, 0.7, 20, x).ok && !design_linkwitz_transform(x, 50, 0.7, 20, 0.5).ok,
        "linkwitz refuses it");
    expect(is_nan_bits(calculate_gain_db(48000, peak, x)), "calculate_gain_db at it is NaN");
    expect(is_nan_bits(calculate_gain_db(x, peak, 1000)), "calculate_gain_db at it as the rate is NaN");
    expect(!search_peak_gain_db(48000, peak, x, 20000).ok, "peak search from it refused");
    expect(!search_peak_gain_db(x, peak, 20, 20000).ok, "peak search at it as the rate refused");
  }
  // an infinite stop is the same as Nyquist, a NaN stop is refused
  expect(search_peak_gain_db(48000, peak, 20, inf).ok, "peak search to infinity runs to Nyquist");
  expect(!search_peak_gain_db(48000, peak, 20, nan).ok, "peak search to NaN refused");
  Biquad broken = peak;
  broken.b1 = nan;
  expect(is_nan_bits(calculate_gain_db(48000, broken, 1000)), "calculate_gain_db of a NaN coefficient is NaN");
  expect(!search_peak_gain_db(48000, broken, 20, 20000).ok, "peak search of a NaN coefficient refused");
  // the numbers are still right
  const PeakResult p = search_peak_gain_db(48000, peak, 20, 20000);
  expect(p.ok && p.gain_db > 5.99 && p.gain_db < 6.01, "the peak of a 6 dB boost is 6 dB");

  std::printf("fast math: %d failures\n", failures);
  return failures ? 1 : 0;
}
