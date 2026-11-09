// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

#include "micro_dsp.h"

#include <cmath>
#include <cstdint>

#include "fixed_point.h"
#include "selected_types.h"
#include "trig.h"

// Filter design in double precision, optimized for microcontrollers without double precision hardware, the fixed
// point conversion and the Linkwitz transform (the response and the peak search are in micro_dsp_response.cpp);
// formulas, sources and the labels; see docs/FILTERS.md

namespace micro_dsp {

using internal::finite;
using internal::PI;
static constexpr double TWO_PI = 2.0 * PI;
static constexpr double HALF_LN2 = 0.5 * internal::LN2;  // for 2^(N / 2) = exp(N ln(2) / 2)

// ln(10) / N for 10^(g / N) = exp(g * ln(10) / N)
static constexpr double LN10_DIV_20 = 0.11512925464970228420;
#ifdef MICRO_DSP_HAS_PEAKING
static constexpr double LN10_DIV_40 = 0.05756462732485114210;
#endif
#ifdef MICRO_DSP_HAS_SHELF
static constexpr double LN10_DIV_80 = 0.02878231366242557105;
#endif

// 10^(gain_db / N) with ln10_div_n = ln(10) / N; 0 dB is exactly 1; not inlined
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static double power_of_ten(double gain_db, double ln10_div_n) {
  return gain_db == 0.0 ? 1.0 : std::exp(gain_db * ln10_div_n);
}

// w0 = 2 pi f0 / Fs
static double angular_frequency(double sample_rate, double frequency) { return TWO_PI * frequency / sample_rate; }

double db_to_linear(double gain_db) { return power_of_ten(gain_db, LN10_DIV_20); }

// RBJ cookbook bandwidth in octaves to Q; sinh from exp; written so that NaN gives 0
double q_from_octaves(double octaves, double sample_rate, double frequency) {
  // NOLINTNEXTLINE(readability-simplify-boolean-expr): written so that not a number fails
  if (!(octaves > 0.0 && sample_rate > 0.0 && frequency > 0.0 && frequency < 0.5 * sample_rate))
    return 0.0;
  const double w0 = angular_frequency(sample_rate, frequency);
  double sin_w0, cos_w0;
  internal::sin_cos(w0, sin_w0, cos_w0);
  const double e = std::exp(HALF_LN2 * octaves * w0 / sin_w0);
  return 1.0 / (e - 1.0 / e);
}

// Zolzer (DAFX 2.3.2) peak filter from an all pass section; see docs/FILTERS.md#equalizer
#ifdef MICRO_DSP_HAS_EQUALIZER
static Biquad equalizer(double w0, double cos_w0, double gain_db, double q) {
  const double v0 = power_of_ten(gain_db, LN10_DIV_20);
  const double t = w0 / (2.0 * q);
  const double a = gain_db < 0.0 ? (t - v0) / (t + v0) : (t - 1.0) / (t + 1.0);
  const double h_1_plus_a = (v0 - 1.0) * 0.5 * (1.0 + a);
  const double d1 = -cos_w0 * (1.0 - a);  // d (1 - a)
  return {1.0 + h_1_plus_a, d1, -a - h_1_plus_a, d1, -a};
}
#endif

// RBJ cookbook peakingEQ; see docs/FILTERS.md#peaking
#ifdef MICRO_DSP_HAS_PEAKING
static Biquad peaking(double sin_w0, double cos_w0, double gain_db, double q) {
  const double big_a = power_of_ten(gain_db, LN10_DIV_40);
  const double alpha = sin_w0 / (2.0 * q);
  const double alpha_div_a = alpha / big_a;
  const double inverse_a0 = 1.0 / (1.0 + alpha_div_a);
  const double alpha_a = alpha * big_a * inverse_a0;
  const double b1 = -2.0 * cos_w0 * inverse_a0;
  return {inverse_a0 + alpha_a, b1, inverse_a0 - alpha_a, b1, (1.0 - alpha_div_a) * inverse_a0};
}
#endif

// RBJ cookbook lowShelf / highShelf; see docs/FILTERS.md#low-and-high-shelf
#ifdef MICRO_DSP_HAS_SHELF
static Biquad shelf(bool high, double sin_w0, double cos_w0_unsigned, double sqrt_a, double q) {
  const double big_a = sqrt_a * sqrt_a;
  const double a_plus_1 = big_a + 1.0;
  const double a_minus_1 = big_a - 1.0;
  const double sign = high ? -1.0 : 1.0;
  const double cos_w0 = sign * cos_w0_unsigned;
  const double s = sqrt_a * sin_w0 / q;  // 2 sqrt(A) sin(w0) / (2 Q)
  const double x = a_plus_1 + a_minus_1 * cos_w0;
  const double y = a_plus_1 - a_minus_1 * cos_w0;
  const double inverse_a0 = 1.0 / (x + s);
  const double a_inverse_a0 = big_a * inverse_a0;
  return {a_inverse_a0 * (y + s), sign * 2.0 * a_inverse_a0 * (a_minus_1 - a_plus_1 * cos_w0), a_inverse_a0 * (y - s),
          sign * -2.0 * (a_minus_1 + a_plus_1 * cos_w0) * inverse_a0, (x - s) * inverse_a0};
}
#endif

// RBJ cookbook LPF / HPF, the gain applied to b0, b1, b2; see docs/FILTERS.md#low-and-high-pass
#ifdef MICRO_DSP_HAS_PASS
static Biquad pass(bool high, double sin_w0, double cos_w0, double gain_db, double q) {
  const double gain = power_of_ten(gain_db, LN10_DIV_20);
  const double alpha = sin_w0 / (2.0 * q);
  const double inverse_a0 = 1.0 / (1.0 + alpha);
  const double b0 = (high ? 1.0 + cos_w0 : 1.0 - cos_w0) * 0.5 * gain * inverse_a0;
  return {b0, high ? -2.0 * b0 : 2.0 * b0, b0, -2.0 * cos_w0 * inverse_a0, (1.0 - alpha) * inverse_a0};
}
#endif

// Mitra notch, centred band pass and all pass (phase shift); see docs/FILTERS.md#notch-band-pass-and-phase-shift
#ifdef MICRO_DSP_HAS_BANDWIDTH_FILTER
static Biquad bandwidth_filter(FilterFormula type, double t, double cos_w0) {
  const double inverse_1_plus_t = 1.0 / (1.0 + t);
  const double k = (1.0 - t) * inverse_1_plus_t;
  const double b1 = -2.0 * cos_w0 * inverse_1_plus_t;  // -b (1 + k), the same for the notch and the all pass
  if (type == FilterFormula::NOTCH || type == FilterFormula::NOTCH_RBJ)
    return {inverse_1_plus_t, b1, inverse_1_plus_t, b1, k};
  if (type == FilterFormula::PHASE_SHIFT || type == FilterFormula::PHASE_SHIFT_RBJ)
    return {k, b1, 1.0, b1, k};
  const double b0 = t * inverse_1_plus_t;
  if (type == FilterFormula::BAND_PASS_RBJ)
    return {b0, 0.0, -b0, b1, k};
  return {b0, 0.0, -b0, -2.0 * cos_w0 * std::sqrt(1.0 + t * t) * inverse_1_plus_t, k};
}
#endif

#ifdef MICRO_DSP_HAS_TAN_BANDWIDTH
// pi / 2: design_formula_biquad() rejects a half bandwidth w0 / (2 Q) of this or more, and keeps a band pass inside
// Nyquist (2 x this); see docs/FILTERS.md#impossible-inputs
static constexpr double HALF_PI = 0.5 * PI;

// tan(w0 / (2 Q)) from sin and cos
static double tan_half_bandwidth(double half_bandwidth) {
  double sin_x, cos_x;
  internal::sin_cos(half_bandwidth, sin_x, cos_x);
  return sin_x / cos_x;
}
#endif

#ifdef MICRO_DSP_HAS_PEAKING_3DB_FROM_PEAK
// 3 dB down as an amplitude factor: 10^(-3 / 20)
static constexpr double MINUS_3_DB = 0.70794578438413791080;

// Orfanidis 1996, eq. 11.4.6, peaking filter, Q 3 dB back from peak
// see docs/FILTERS.md#peaking-measured-3-db-from-the-peak
static Biquad peaking_3db_from_peak(double tan_half_bw, double cos_w0, double gain_db) {
  const double g = power_of_ten(gain_db, LN10_DIV_20);
  const double g2 = g * g;
  static constexpr double EDGE_DB = 3.0;  // the band edges are this far from the peak; a smaller gain has none
  double gb2;
  if (gain_db > EDGE_DB) {
    gb2 = g * MINUS_3_DB;
    gb2 *= gb2;
  } else if (gain_db < -EDGE_DB) {
    gb2 = g / MINUS_3_DB;
    gb2 *= gb2;
  } else {
    gb2 = (1.0 + g2) * 0.5;
  }
  const double num = gb2 - 1.0;
  const double den = g2 - gb2;
  const double beta = tan_half_bw * (num * den > 0.0 ? std::sqrt(num / den) : 1.0);
  const double inverse_1_plus_beta = 1.0 / (1.0 + beta);
  const double g_beta = g * beta;
  const double b1 = -2.0 * cos_w0 * inverse_1_plus_beta;
  return {(1.0 + g_beta) * inverse_1_plus_beta, b1, (1.0 - g_beta) * inverse_1_plus_beta, b1,
          (1.0 - beta) * inverse_1_plus_beta};
}
#endif

// 2nd order Chebyshev type I (Orfanidis 1996, 11.6.6) by the bilinear transform
// see docs/FILTERS.md#chebyshev-low-and-high-pass
#ifdef MICRO_DSP_HAS_CHEBYSHEV
static Biquad chebyshev(bool high, double t, double gain_db, double ripple_db) {
  if (ripple_db == 0.0)
    return ALL_PASS_BIQUAD;
  const double u = power_of_ten(std::fabs(ripple_db), LN10_DIV_20);
  const double inverse_2_epsilon = 0.5 / std::sqrt((u - 1.0) * (u + 1.0));
  const double b = u * inverse_2_epsilon;
  const double c = ripple_db > 0.0 ? inverse_2_epsilon : b;
  const double p = std::sqrt(2.0 * b - 1.0);
  const double t2 = t * t;
  const double pt = p * t;
  const double gain = power_of_ten(gain_db, LN10_DIV_20);
  if (high) {
    const double inverse_d = 1.0 / (b + pt + t2);
    const double b0 = c * gain * inverse_d;
    return {b0, -2.0 * b0, b0, (2.0 * t2 - 2.0 * b) * inverse_d, (b - pt + t2) * inverse_d};
  }
  const double bt2 = b * t2;
  const double inverse_d = 1.0 / (1.0 + pt + bt2);
  const double b0 = c * t2 * gain * inverse_d;
  return {b0, 2.0 * b0, b0, (2.0 * bt2 - 2.0) * inverse_d, (1.0 - pt + bt2) * inverse_d};
}
#endif

// RBJ shelf at Q 1/sqrt(2), per the shelf rule; see docs/FILTERS.md#bass-and-treble-shelf
#ifdef MICRO_DSP_HAS_BASS_TREBLE
static Biquad bass_treble_shelf(bool treble, double sin_w0, double cos_w0, double gain_db, ShelfRule rule) {
  if (gain_db == 0.0)
    return ALL_PASS_BIQUAD;
  const double sqrt_a = power_of_ten(gain_db, LN10_DIV_80);
  const double size = std::fabs(gain_db);
  static constexpr double RULE_DB = 6.0;  // the gain from which (FROM_6DB) or beyond which (BEYOND_6DB) the rule acts
  if (rule == ShelfRule::FROM_6DB ? size >= RULE_DB : rule == ShelfRule::BEYOND_6DB && size > RULE_DB) {
    const double a = sqrt_a * sqrt_a;
    const double g4 = a * a;
    const double inverse_g4 = 1.0 / g4;
    const double r = std::sqrt(std::sqrt(gain_db > 0.0 ? g4 - 2.0 * inverse_g4 : inverse_g4 - 2.0 * g4));
    const double t = treble ? sin_w0 / ((1.0 + cos_w0) * r) : r * sin_w0 / (1.0 + cos_w0);
    const double t2 = t * t;
    const double inverse_1_plus_t2 = 1.0 / (1.0 + t2);
    sin_w0 = 2.0 * t * inverse_1_plus_t2;
    cos_w0 = (1.0 - t2) * inverse_1_plus_t2;
  }
  return shelf(treble, sin_w0, cos_w0, sqrt_a, internal::SQRT1_2);
}
#endif

// Mitra 1st order low and high pass, and the all pass; see docs/FILTERS.md#1st-order-filters
#ifdef MICRO_DSP_HAS_FIRST_ORDER
static Biquad first_order(FilterFormula type, double t, double gain_db) {
  const double inverse_1_plus_t = 1.0 / (1.0 + t);
  const double minus_a = (t - 1.0) * inverse_1_plus_t;
#ifdef MICRO_DSP_HAS_ALL_PASS_FIRST_ORDER
  if (type == FilterFormula::ALL_PASS_FIRST_ORDER)
    return {minus_a, 1.0, 0.0, minus_a, 0.0};
#endif
  const bool high = type == FilterFormula::HIGH_PASS_FIRST_ORDER;
  const double gain_inverse_1_plus_t = power_of_ten(gain_db, LN10_DIV_20) * inverse_1_plus_t;
  const double b0 = high ? gain_inverse_1_plus_t : t * gain_inverse_1_plus_t;
  return {b0, high ? -b0 : b0, 0.0, minus_a, 0.0};
}
#endif

// Whether a type's formula uses Q, so Q must be a finite number above 0: every type but the few listed here. A type
// added later is checked unless it is listed, the safe default (a Q of 0 then gives the flat biquad, not a division by
// 0)
static bool uses_q(FilterFormula type) {
  switch (type) {
    case FilterFormula::LOW_PASS_CHEBYSHEV:
    case FilterFormula::HIGH_PASS_CHEBYSHEV:
    case FilterFormula::BASS_SHELF:
    case FilterFormula::TREBLE_SHELF:
    case FilterFormula::LOW_PASS_FIRST_ORDER:
    case FilterFormula::HIGH_PASS_FIRST_ORDER:
    case FilterFormula::ALL_PASS_FIRST_ORDER:
      return false;
    default:
      return true;
  }
}

static Biquad design_standard(FilterFormula type, double sample_rate, double frequency, double gain_db, double q,
                              double ripple_db, [[maybe_unused]] ShelfRule shelf_rule) {
  // impossible inputs give the flat biquad (docs/FILTERS.md#impossible-inputs)
  if (!(sample_rate > 0.0) || !finite(sample_rate) || !(frequency > 0.0) || !(frequency < sample_rate * 0.5))
    return ALL_PASS_BIQUAD;
  if (!finite(gain_db) || !finite(ripple_db))
    return ALL_PASS_BIQUAD;
  if (type == FilterFormula::ALL_PASS || type > FilterFormula::ALL_PASS_FIRST_ORDER)
    return ALL_PASS_BIQUAD;
  if (uses_q(type) && (!(q > 0.0) || !finite(q)))
    return ALL_PASS_BIQUAD;

  // w0, cos(w0) and sin(w0) are calculated here once rather than in each filter
  const double w0 = angular_frequency(sample_rate, frequency);
  // the equalizer,notch, band pass, phase shift, 3 dB peaking do not use sin(w0), so can get cos(w0) alone
  double sin_w0, cos_w0;
#ifdef MICRO_DSP_HAS_SIN_W0
  internal::sin_cos(w0, sin_w0, cos_w0,
                    type != FilterFormula::EQUALIZER && type != FilterFormula::NOTCH &&
                        type != FilterFormula::BAND_PASS && type != FilterFormula::PHASE_SHIFT &&
                        type != FilterFormula::PEAKING_3DB_FROM_PEAK);
#else
  internal::sin_cos(w0, sin_w0, cos_w0, false);
#endif
  // each case is built only when its type is (src/selected_types.h); a type left out gives the flat biquad
  switch (type) {
#ifdef MICRO_DSP_HAS_EQUALIZER
    case FilterFormula::EQUALIZER:
      return equalizer(w0, cos_w0, gain_db, q);
#endif
#ifdef MICRO_DSP_HAS_TAN_BANDWIDTH
#ifdef MICRO_DSP_HAS_NOTCH
    case FilterFormula::NOTCH:
#endif
#ifdef MICRO_DSP_HAS_BAND_PASS
    case FilterFormula::BAND_PASS:
#endif
#ifdef MICRO_DSP_HAS_PHASE_SHIFT
    case FilterFormula::PHASE_SHIFT:
#endif
#ifdef MICRO_DSP_HAS_PEAKING_3DB_FROM_PEAK
    case FilterFormula::PEAKING_3DB_FROM_PEAK:
#endif
    {
      const double half_bandwidth = w0 / (2.0 * q);
      if (!(half_bandwidth < HALF_PI))
        return ALL_PASS_BIQUAD;
      // the centred band pass also needs both band edges w0 -+ half_bandwidth between 0 and Nyquist: otherwise the
      // centring factor cos(w0) / cos(half_bandwidth) is more than 1 and the filter is unstable (always so below Q 0.5)
      // NOLINTNEXTLINE(readability-simplify-boolean-expr): written so that not a number fails
      if (type == FilterFormula::BAND_PASS && !(half_bandwidth < w0 && w0 + half_bandwidth < 2.0 * HALF_PI))
        return ALL_PASS_BIQUAD;
#ifdef MICRO_DSP_HAS_PEAKING_3DB_FROM_PEAK
      if (type == FilterFormula::PEAKING_3DB_FROM_PEAK)
        return peaking_3db_from_peak(tan_half_bandwidth(half_bandwidth), cos_w0, gain_db);
#endif
#if defined(MICRO_DSP_HAS_NOTCH) || defined(MICRO_DSP_HAS_BAND_PASS) || defined(MICRO_DSP_HAS_PHASE_SHIFT)
      return bandwidth_filter(type, tan_half_bandwidth(half_bandwidth), cos_w0);
#else
        return ALL_PASS_BIQUAD;  // not reached
#endif
    }
#endif
#ifdef MICRO_DSP_HAS_NOTCH_RBJ
    case FilterFormula::NOTCH_RBJ:
#endif
#ifdef MICRO_DSP_HAS_PHASE_SHIFT_RBJ
    case FilterFormula::PHASE_SHIFT_RBJ:
#endif
#ifdef MICRO_DSP_HAS_BAND_PASS_RBJ
    case FilterFormula::BAND_PASS_RBJ:
#endif
#ifdef MICRO_DSP_HAS_RBJ_BANDWIDTH
      return bandwidth_filter(type, sin_w0 / (2.0 * q), cos_w0);  // RBJ alpha
#endif
#ifdef MICRO_DSP_HAS_LOW_PASS_CHEBYSHEV
    case FilterFormula::LOW_PASS_CHEBYSHEV:
#endif
#ifdef MICRO_DSP_HAS_HIGH_PASS_CHEBYSHEV
    case FilterFormula::HIGH_PASS_CHEBYSHEV:
#endif
#ifdef MICRO_DSP_HAS_CHEBYSHEV
      return chebyshev(type == FilterFormula::HIGH_PASS_CHEBYSHEV, sin_w0 / (1.0 + cos_w0), gain_db, ripple_db);
#endif
#ifdef MICRO_DSP_HAS_LOW_PASS_FIRST_ORDER
    case FilterFormula::LOW_PASS_FIRST_ORDER:
#endif
#ifdef MICRO_DSP_HAS_HIGH_PASS_FIRST_ORDER
    case FilterFormula::HIGH_PASS_FIRST_ORDER:
#endif
#ifdef MICRO_DSP_HAS_ALL_PASS_FIRST_ORDER
    case FilterFormula::ALL_PASS_FIRST_ORDER:
#endif
#ifdef MICRO_DSP_HAS_FIRST_ORDER
      return first_order(type, sin_w0 / (1.0 + cos_w0), gain_db);
#endif
#ifdef MICRO_DSP_HAS_BASS_SHELF
    case FilterFormula::BASS_SHELF:
#endif
#ifdef MICRO_DSP_HAS_TREBLE_SHELF
    case FilterFormula::TREBLE_SHELF:
#endif
#ifdef MICRO_DSP_HAS_BASS_TREBLE
      return bass_treble_shelf(type == FilterFormula::TREBLE_SHELF, sin_w0, cos_w0, gain_db, shelf_rule);
#endif
#ifdef MICRO_DSP_HAS_PEAKING
    case FilterFormula::PEAKING:
      return peaking(sin_w0, cos_w0, gain_db, q);
#endif
#ifdef MICRO_DSP_HAS_LOW_SHELF
    case FilterFormula::LOW_SHELF:
#endif
#ifdef MICRO_DSP_HAS_HIGH_SHELF
    case FilterFormula::HIGH_SHELF:
#endif
#if defined(MICRO_DSP_HAS_LOW_SHELF) || defined(MICRO_DSP_HAS_HIGH_SHELF)
      return shelf(type == FilterFormula::HIGH_SHELF, sin_w0, cos_w0, power_of_ten(gain_db, LN10_DIV_80), q);
#endif
#ifdef MICRO_DSP_HAS_LOW_PASS
    case FilterFormula::LOW_PASS:
#endif
#ifdef MICRO_DSP_HAS_HIGH_PASS
    case FilterFormula::HIGH_PASS:
#endif
#ifdef MICRO_DSP_HAS_PASS
      return pass(type == FilterFormula::HIGH_PASS, sin_w0, cos_w0, gain_db, q);
#endif
    default:
      return ALL_PASS_BIQUAD;
  }
}

// Fixed point conversion uses only arithmetic, no ldexp, round or fmax; see docs/FILTERS.md#fixed-point

// The range of a 32 bit fixed point word, and the most fraction bits it can have
static constexpr double LARGEST_WORD = INT32_MAX, SMALLEST_WORD = INT32_MIN;
static constexpr uint8_t MAX_FRACTION_BITS = 31;

// The value of 1 in the fixed point format: 2^fraction_bits, or for FULL_SCALE (2^31 - 1) / 2^(31 - fraction_bits),
// which maps the largest value just under 2^(31 - fraction_bits) onto INT32_MAX. Dividing by a power of two is exact
static double fixed_unit(uint8_t fraction_bits, Scale scale) {
  if (fraction_bits > MAX_FRACTION_BITS)
    fraction_bits = MAX_FRACTION_BITS;
  if (scale == Scale::POWER_OF_TWO)
    return static_cast<double>(uint32_t{1} << fraction_bits);
  return LARGEST_WORD / static_cast<double>(uint32_t{1} << (MAX_FRACTION_BITS - fraction_bits));
}

using internal::round_to_int32;  // see src/fixed_point.h

static int32_t scale_to_fixed(double scaled) {
  if (!(scaled < LARGEST_WORD))
    return scaled != scaled ? 0 : INT32_MAX;  // NaN gives 0
  if (!(scaled > SMALLEST_WORD))
    return INT32_MIN;
  return round_to_int32(scaled);
}

int32_t to_fixed_value(double value, uint8_t fraction_bits, Scale scale) {
  return scale_to_fixed(value * fixed_unit(fraction_bits, scale));
}

// The largest integer below the unit, for the stability test on the rounded words: 2^fraction_bits - 1, or for
// FULL_SCALE (2^31 - 1) / 2^(31 - fraction_bits) without its fraction (which it has unless fraction_bits is 31)
static int64_t below_unit(uint8_t fraction_bits, Scale scale) {
  if (scale == Scale::POWER_OF_TWO)
    return static_cast<int64_t>(uint32_t{1} << fraction_bits) - 1;
  const unsigned shift = MAX_FRACTION_BITS - fraction_bits;
  return shift == 0 ? int64_t{INT32_MAX} - 1 : int64_t{INT32_MAX >> shift};
}

Biquad design_formula_biquad(FilterFormula type, double sample_rate, double frequency, double gain_db, double q,
                             double ripple_db, ASign form) {
  Biquad b = design_standard(type, sample_rate, frequency, gain_db, q, ripple_db, ShelfRule::BEYOND_6DB);
  if (form == ASign::NEGATED) {
    b.a1 = -b.a1;
    b.a2 = -b.a2;
  }
  return b;
}

// pi / Fs times the bandwidth or frequency, for the prewarped bandwidth
double q_from_prewarped_bandwidth(double bandwidth_hz, double sample_rate, double frequency) {
  // NOLINTNEXTLINE(readability-simplify-boolean-expr): written so that not a number fails
  if (!(bandwidth_hz > 0.0 && sample_rate > 0.0 && frequency > 0.0 && bandwidth_hz < 0.5 * sample_rate) ||
      !finite(sample_rate))
    return 0.0;
  double sin_x, cos_x;
  internal::sin_cos(0.5 * angular_frequency(sample_rate, bandwidth_hz), sin_x, cos_x);
  return 0.5 * angular_frequency(sample_rate, frequency) * cos_x / sin_x;  // pi f / (Fs tan(pi BW / Fs))
}

double bandwidth_hz_from_octaves(double frequency, double octaves) {
  // NOLINTNEXTLINE(readability-simplify-boolean-expr): written so that not a number fails
  if (!(frequency > 0.0 && octaves > 0.0) || !finite(octaves))
    return 0.0;
  const double h = std::exp(HALF_LN2 * octaves);  // 2^(N / 2)
  return frequency * (h - 1.0 / h);
}

static FilterFormula peak_type(PeakFormula formula) {
  if (formula == PeakFormula::ZOLZER)
    return FilterFormula::EQUALIZER;
  return formula == PeakFormula::ORFANIDIS ? FilterFormula::PEAKING_3DB_FROM_PEAK : FilterFormula::PEAKING;
}

// One switch turns the DacFilter into a formula and its Q from the profile; the formula level does the rest
Biquad design_dac_biquad(DacFilter filter, double sample_rate, double frequency, double gain_db, double q,
                         const DacProfile &dac, double ripple_db) {
  const bool mitra = dac.band == BandFormula::MITRA;
  FilterFormula type = FilterFormula::ALL_PASS;
  switch (filter) {
    case DacFilter::EQ_Q:
      type = peak_type(dac.eq_q);
      break;
    case DacFilter::EQ_BANDWIDTH_HZ:
      type = peak_type(dac.eq_bandwidth);
      q = dac.bandwidth_to_q == BandwidthToQ::PREWARPED ? q_from_prewarped_bandwidth(q, sample_rate, frequency)
                                                        : frequency / q;
      break;
    case DacFilter::PEAKING_EQ:
      type = FilterFormula::PEAKING;
      break;
    case DacFilter::LOW_SHELF:
      type = FilterFormula::LOW_SHELF;
      break;
    case DacFilter::HIGH_SHELF:
      type = FilterFormula::HIGH_SHELF;
      break;
    case DacFilter::BASS_SHELF:
      type = FilterFormula::BASS_SHELF;
      break;
    case DacFilter::TREBLE_SHELF:
      type = FilterFormula::TREBLE_SHELF;
      break;
    case DacFilter::LOW_PASS:
      type = FilterFormula::LOW_PASS;
      break;
    case DacFilter::HIGH_PASS:
      type = FilterFormula::HIGH_PASS;
      break;
    case DacFilter::BUTTERWORTH_LOW_PASS_1:
      type = FilterFormula::LOW_PASS_FIRST_ORDER;
      break;
    case DacFilter::BUTTERWORTH_HIGH_PASS_1:
      type = FilterFormula::HIGH_PASS_FIRST_ORDER;
      break;
    case DacFilter::BUTTERWORTH_LOW_PASS_2:
    case DacFilter::BUTTERWORTH_HIGH_PASS_2:
      type = filter == DacFilter::BUTTERWORTH_LOW_PASS_2 ? FilterFormula::LOW_PASS : FilterFormula::HIGH_PASS;
      q = dac.q_butterworth;
      break;
    case DacFilter::LINKWITZ_RILEY_LOW_PASS_2:
    case DacFilter::LINKWITZ_RILEY_HIGH_PASS_2:
      type = filter == DacFilter::LINKWITZ_RILEY_LOW_PASS_2 ? FilterFormula::LOW_PASS : FilterFormula::HIGH_PASS;
      q = dac.q_linkwitz_riley;
      break;
    case DacFilter::BESSEL_LOW_PASS_2:
    case DacFilter::BESSEL_HIGH_PASS_2:
      type = filter == DacFilter::BESSEL_LOW_PASS_2 ? FilterFormula::LOW_PASS : FilterFormula::HIGH_PASS;
      q = dac.q_bessel;
      break;
    case DacFilter::CHEBYSHEV_LOW_PASS_2:
      type = FilterFormula::LOW_PASS_CHEBYSHEV;
      break;
    case DacFilter::CHEBYSHEV_HIGH_PASS_2:
      type = FilterFormula::HIGH_PASS_CHEBYSHEV;
      break;
    case DacFilter::NOTCH:
      type = mitra ? FilterFormula::NOTCH : FilterFormula::NOTCH_RBJ;
      break;
    case DacFilter::BAND_PASS:
      type = mitra ? FilterFormula::BAND_PASS : FilterFormula::BAND_PASS_RBJ;
      break;
    case DacFilter::PHASE_SHIFT_2:
      type = mitra ? FilterFormula::PHASE_SHIFT : FilterFormula::PHASE_SHIFT_RBJ;
      break;
    case DacFilter::PHASE_SHIFT_1:
      type = FilterFormula::ALL_PASS_FIRST_ORDER;
      break;
    default:  // DacFilter::FLAT and values out of range
      break;
  }
  return design_standard(type, sample_rate, frequency, gain_db, q, ripple_db, dac.shelf_rule);
}

FixedBiquad to_fixed_biquad(const Biquad &biquad, uint8_t fraction_bits, bool negate_a, Scale scale, Overflow overflow,
                            ASign form) {
  // SCALE_NUMERATOR scales b0, b1, b2 together to fit and nothing is clipped; more than 31 fraction bits fails
  // see docs/FILTERS.md#fixed-point
  const FixedBiquad fail{{0, 0, 0, 0, 0}, false, 1.0};
  if (fraction_bits > MAX_FRACTION_BITS)
    return fail;
  const double unit = fixed_unit(fraction_bits, scale);
  double largest = std::fabs(biquad.b0);
  if (std::fabs(biquad.b1) > largest)
    largest = std::fabs(biquad.b1);
  if (std::fabs(biquad.b2) > largest)
    largest = std::fabs(biquad.b2);
  largest *= unit;
  const double fit = overflow == Overflow::SCALE_NUMERATOR && largest > LARGEST_WORD ? LARGEST_WORD / largest : 1.0;
  const double from_input = negate_a != (form == ASign::NEGATED) ? -1.0 : 1.0;  // stored against the input
  const double scaled[5] = {biquad.b0 * fit * unit, biquad.b1 * fit * unit, biquad.b2 * fit * unit,
                            from_input * biquad.a1 * unit, from_input * biquad.a2 * unit};
  // each value rounded and checked against the 32 bit range in integer arithmetic, as pack_biquad() does (the same
  // result as rounding in double precision, without its software calls); no saturation, as scale_to_fixed() has
  int32_t words[5];
  for (int i = 0; i < 5; i++) {
    if (!internal::fits(internal::round_bits(scaled[i], 0), INT32_MAX, words[i]))
      return fail;
  }
  // the rounded filter must still be stable: at low frequencies relative to the sample rate the poles sit so close to
  // z = 1 that rounding a1 and a2 can put them on or outside the unit circle. Tested on the words, standard signs
  const int64_t a1 = negate_a ? -int64_t{words[3]} : int64_t{words[3]};
  const int64_t a2 = negate_a ? -int64_t{words[4]} : int64_t{words[4]};
  if (!internal::stable_words(a1, a2, below_unit(fraction_bits, scale)))
    return fail;
  return {{words[0], words[1], words[2], words[3], words[4]}, true, fit};
}

// One side of the transformed section: s^2 + (w / q) s + w^2 by the bilinear transform, in x = w / k, before
// division by a0: x^2 + x / q + 1, 2 (x^2 - 1), x^2 - x / q + 1. One function for the numerator and the denominator
// Not inlined: linkwitz_transform() calls it twice, and the compiler would copy its double precision arithmetic (a
// software call for each operation on the ESP32) into both places.
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static void bilinear_side(double x, double q, double out[3]) {
  const double x2 = x * x, x_q = x / q;
  out[0] = x2 + x_q + 1.0;
  out[1] = 2.0 * (x2 - 1.0);
  out[2] = x2 - x_q + 1.0;
}

// Linkwitz transform by the bilinear transform prewarped at fc = (f0 + fp) / 2, in x = (f / fc) tan(pi fc / Fs);
// see docs/FILTERS.md#linkwitz-transform
Biquad linkwitz_transform(double f0, double q0, double fp, double qp, double sample_rate) {
  const double nyquist = 0.5 * sample_rate;
  // NOLINTNEXTLINE(readability-simplify-boolean-expr): written so that not a number fails
  if (!(f0 > 0.0 && f0 < nyquist && fp > 0.0 && fp < nyquist && q0 > 0.0 && qp > 0.0) || !finite(sample_rate) ||
      !finite(q0) || !finite(qp))
    return ALL_PASS_BIQUAD;
  const double fc = 0.5 * (f0 + fp);
  double sin_c, cos_c;
  internal::sin_cos(PI * fc / sample_rate, sin_c, cos_c);
  const double t = sin_c / cos_c;  // tan(pi fc / Fs), fc below Nyquist so cos is above 0
  double num[3], den[3];
  bilinear_side(f0 / fc * t, q0, num);
  bilinear_side(fp / fc * t, qp, den);
  const double inv_a0 = 1.0 / den[0];
  return {num[0] * inv_a0, num[1] * inv_a0, num[2] * inv_a0, den[1] * inv_a0, den[2] * inv_a0};
}

}  // namespace micro_dsp
