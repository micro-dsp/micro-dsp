// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

#include "micro_dsp.h"

#include <cmath>
#include <cstdint>
#include <limits>

#include "design_internal.h"
#include "double_bits.h"
#include "selected_types.h"
#include "trig.h"

// Filter design, Linkwitz transform, helpers and to_fixed_word() in double precision; see docs/FILTERS.md

namespace micro_dsp {

using internal::between;
using internal::FilterFormula;
using internal::finite;
using internal::PI_RAD;
using internal::positive;
using internal::within;
static constexpr double TWO_PI_RAD = 2.0 * PI_RAD;
static constexpr double HALF_LN2 = 0.5 * internal::LN2;  // for 2^(N / 2) = exp(N ln(2) / 2)

// ln(10) / N for 10^(g / N) = exp(g * ln(10) / N); literals: std::numbers::ln10 / N is one bit away
static constexpr double LN10_DIV_20 = 0.11512925464970228420;
#ifdef MICRO_DSP_HAS_PEAKING
static constexpr double LN10_DIV_40 = 0.05756462732485114210;
#endif
#ifdef MICRO_DSP_HAS_SHELF
static constexpr double LN10_DIV_80 = 0.02878231366242557105;
#endif

// 10^(gain_db / N) with ln10_div_n = ln(10) / N; 0 dB is exactly 1; not inlined
MICRO_DSP_NOINLINE
static double power_of_ten(double gain_db, double ln10_div_n) {
  return gain_db == 0.0 ? 1.0 : std::exp(gain_db * ln10_div_n);
}

// w0 = 2 pi f0 / Fs
static double angular_frequency(double sample_rate, double frequency) { return TWO_PI_RAD * frequency / sample_rate; }

double db_to_linear(double gain_db) noexcept { return power_of_ten(gain_db, LN10_DIV_20); }

// A gain that is not finite is taken as 1.0 with polarity kept returns ok false
DesignResult design_gain_biquad(double gain_db, bool invert) noexcept {
  double gain = db_to_linear(gain_db);
  const bool ok = finite(gain);
  if (!ok)
    gain = 1.0;
  return {{invert ? -gain : gain, 0.0, 0.0, 0.0, 0.0}, ok};
}

// Finite number above 0, else 0
MICRO_DSP_NOINLINE static double positive_or_zero(double x) { return positive(x) ? x : 0.0; }

// RBJ cookbook bandwidth in octaves to Q; sinh from exp; written so that NaN gives 0
double q_from_octaves(double sample_rate, double octaves, double center_frequency) noexcept {
  if (!positive(octaves) || !positive(sample_rate) || !between(center_frequency, 0.0, 0.5 * sample_rate))
    return 0.0;
  const double w0 = angular_frequency(sample_rate, center_frequency);
  double sin_w0, cos_w0;
  internal::sin_cos(w0, sin_w0, cos_w0);
  const double e = std::exp(HALF_LN2 * octaves * w0 / sin_w0);
  return positive_or_zero(1.0 / (e - 1.0 / e));
}

// First order all pass corner for a delay: tan(pi fc / Fs) = 1 / (Fs T) at DC, or sin(pi f / Fs) cos(pi f T) /
// (cos(pi f / Fs) sin(pi f T)) for the phase of the delay at f; see docs/API.md#all_pass_frequency_from_delay
double all_pass_frequency_from_delay(double sample_rate, double delay_seconds, double at_frequency) noexcept {
  if (!positive(delay_seconds) || !positive(sample_rate) || !within(at_frequency, 0.0, 0.5 * sample_rate) ||
      at_frequency == 0.5 * sample_rate)
    return 0.0;
  double t = 1.0 / (sample_rate * delay_seconds);
  if (at_frequency > 0.0) {
    const double x = PI_RAD * at_frequency * delay_seconds;
    if (!between(x, 0.0, 0.5 * PI_RAD))  // a delay of half a period or more has no match
      return 0.0;
    double sin_x, cos_x, sin_f, cos_f;
    internal::sin_cos(x, sin_x, cos_x);
    internal::sin_cos(PI_RAD * at_frequency / sample_rate, sin_f, cos_f);
    t = sin_f * cos_x / (cos_f * sin_x);
  }
  const double frequency = sample_rate / PI_RAD * std::atan(t);
  return between(frequency, 0.0, 0.5 * sample_rate) ? frequency : 0.0;
}

// Zolzer peak filter from an all pass section; see docs/FILTERS.md#equalizer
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

// Mitra notch, centred band pass and all pass; see docs/FILTERS.md#notch-band-pass-and-all-pass
#ifdef MICRO_DSP_HAS_BANDWIDTH_FILTER
static Biquad bandwidth_filter(FilterFormula type, double t, double cos_w0) {
  const double inverse_1_plus_t = 1.0 / (1.0 + t);
  const double k = (1.0 - t) * inverse_1_plus_t;
  const double b1 = -2.0 * cos_w0 * inverse_1_plus_t;  // -b (1 + k), the same for the notch and the all pass
  if (type == FilterFormula::FILTER_FORMULA_NOTCH || type == FilterFormula::FILTER_FORMULA_NOTCH_RBJ)
    return {inverse_1_plus_t, b1, inverse_1_plus_t, b1, k};
  if (type == FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER ||
      type == FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ)
    return {k, b1, 1.0, b1, k};
  const double b0 = t * inverse_1_plus_t;
  if (type == FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ)
    return {b0, 0.0, -b0, b1, k};
  return {b0, 0.0, -b0, -2.0 * cos_w0 * std::sqrt(1.0 + t * t) * inverse_1_plus_t, k};
}
#endif

#ifdef MICRO_DSP_HAS_TAN_HALF_BANDWIDTH
// pi / 2: a half bandwidth this wide or wider is an impossible input; see docs/FILTERS.md#impossible-inputs
static constexpr double HALF_PI_RAD = 0.5 * PI_RAD;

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

// Orfanidis 1996, peaking filter, Q 3 dB back from peak; see docs/FILTERS.md#peaking-measured-3-db-from-the-peak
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

#ifdef MICRO_DSP_HAS_PEAKING_ANALOG_MATCHED
// Orfanidis 1997 peak with the Nyquist gain of the RBJ analog peak; see
// docs/FILTERS.md#peaking-matched-to-its-analog-response
static Biquad peaking_analog_matched(double w0, double cos_w0, double gain_db, double q, bool &ok) {
  const double g = power_of_ten(std::fabs(gain_db), LN10_DIV_20);  // peak amplitude of the boost, 1 or more
  const double p = g * g;
  const double x = (PI_RAD / w0) * (PI_RAD / w0);
  const double y = (1.0 - x) * (1.0 - x);
  const double inverse_q2 = 1.0 / (q * q);
  const double g1_squared = (y + x * g * inverse_q2) / (y + x * inverse_q2 / g);  // the analog peak's gain at Nyquist
  const double g1 = std::sqrt(g1_squared);
  const double gb2 = g1 * g;  // the bandwidth gain squared: GB = sqrt(G1 G)
  if (gb2 <= 1.0)
    return FLAT_BIQUAD;  // 0 dB
  const double half_bandwidth = 0.5 * w0 * std::sqrt((g - g1) * inverse_q2 / (gb2 - 1.0));
  if (!between(half_bandwidth, 0.0, HALF_PI_RAD)) {
    ok = false;
    return FLAT_BIQUAD;
  }
  const double r = std::sqrt((p - g1_squared) / (p - 1.0));
  const double w2 = r * (1.0 - cos_w0) / (1.0 + cos_w0);
  const double f11 = gb2 - g1_squared;
  const double s = std::sqrt((gb2 - 1.0) * f11);
  const double dw = (1.0 + (gb2 - 1.0) / s * w2) * tan_half_bandwidth(half_bandwidth);
  const double c = f11 * dw * dw - 2.0 * w2 * (gb2 - g1 - s);
  const double d = 2.0 * w2 * (p - g1 - (p - 1.0) * r);
  const double inverse_f = 1.0 / (p - gb2);
  const double a = std::sqrt((c + d) * inverse_f);
  const double b = std::sqrt((p * c + gb2 * d) * inverse_f);
  const double inverse_n = 1.0 / (1.0 + w2 + a);
  const double b0 = (g1 + w2 + b) * inverse_n, b1 = -2.0 * (g1 - w2) * inverse_n, b2 = (g1 + w2 - b) * inverse_n;
  const double a1 = -2.0 * (1.0 - w2) * inverse_n, a2 = (1.0 + w2 - a) * inverse_n;
  if (gain_db > 0.0)
    return {b0, b1, b2, a1, a2};
  const double inverse_b0 = 1.0 / b0;  // a cut is the inverse of the boost (Orfanidis eq. 39)
  return {inverse_b0, a1 * inverse_b0, a2 * inverse_b0, b1 * inverse_b0, b2 * inverse_b0};
}
#endif

// 2nd order Chebyshev type I (Orfanidis 11.6.6); see docs/FILTERS.md#chebyshev-low-and-high-pass
#ifdef MICRO_DSP_HAS_CHEBYSHEV
static Biquad chebyshev(bool high, double t, double gain_db, double ripple_db) {
  const double u = power_of_ten(ripple_db, LN10_DIV_20);
  const double inverse_2_epsilon = 0.5 / std::sqrt((u - 1.0) * (u + 1.0));
  const double b = u * inverse_2_epsilon;
  const double c = inverse_2_epsilon;  // b / u: the ripple peaks at the gain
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
    return FLAT_BIQUAD;
  const double sqrt_a = power_of_ten(gain_db, LN10_DIV_80);
  const double size = std::fabs(gain_db);
  static constexpr double RULE_DB = 6.0;  // gain used by shelf rules
  if (rule == ShelfRule::SHELF_RULE_FROM_6DB ? size >= RULE_DB
                                             : rule == ShelfRule::SHELF_RULE_BEYOND_6DB && size > RULE_DB) {
    const double big_a = sqrt_a * sqrt_a;
    const double g = big_a * big_a;  // 10^(gain / 20)
    const double inverse_g = 1.0 / g;
    // the rule's frequency factor on the tan(w0 / 2) axis; see docs/FILTERS.md#the-shelf-rule
    const double r = std::sqrt(std::sqrt(gain_db > 0.0 ? g - 2.0 * inverse_g : inverse_g - 2.0 * g));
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
  if (type == FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER)
    return {minus_a, 1.0, 0.0, minus_a, 0.0};
#endif
  const bool high = type == FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER;
  const double gain_inverse_1_plus_t = power_of_ten(gain_db, LN10_DIV_20) * inverse_1_plus_t;
  const double b0 = high ? gain_inverse_1_plus_t : t * gain_inverse_1_plus_t;
  return {b0, high ? -b0 : b0, 0.0, minus_a, 0.0};
}
#endif

// Whether a type's formula uses Q (then it must be finite and above 0); see docs/FILTERS.md#impossible-inputs
static bool uses_q(FilterFormula type) {
  switch (type) {
    case FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV:
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV:
    case FilterFormula::FILTER_FORMULA_BASS_SHELF:
    case FilterFormula::FILTER_FORMULA_TREBLE_SHELF:
    case FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER:
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER:
    case FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER:
      return false;
    default:
      return true;
  }
}

// An impossible input gives flat biquad with ok false; docs/FILTERS.md#impossible-inputs
static Biquad impossible(bool &ok) {
  ok = false;
  return FLAT_BIQUAD;
}

// Build a biquad of a standard filter design
static Biquad design_standard(FilterFormula type, double sample_rate, double frequency, [[maybe_unused]] double gain_db,
                              [[maybe_unused]] double q, [[maybe_unused]] double ripple_db,
                              [[maybe_unused]] ShelfRule shelf_rule, bool &ok) {
  // impossible inputs give the flat biquad with ok false; docs/FILTERS.md#impossible-inputs
  if (!positive(sample_rate) || !between(frequency, 0.0, sample_rate * 0.5))
    return impossible(ok);
  if (!finite(gain_db) || !finite(ripple_db))
    return impossible(ok);
  if (type == FilterFormula::FILTER_FORMULA_ALL_PASS)  // the flat filter asked for
    return FLAT_BIQUAD;
  if (uses_q(type) && !positive(q))
    return impossible(ok);

  // w0, cos(w0) and sin(w0) are calculated here once rather than in each filter
  const double w0 = angular_frequency(sample_rate, frequency);
  // the equalizer, notch, band pass, all pass, 3 dB and analog-matched peaking need cos(w0) alone
  double sin_w0, cos_w0;
#ifdef MICRO_DSP_HAS_SIN_W0
  internal::sin_cos(w0, sin_w0, cos_w0,
                    type != FilterFormula::FILTER_FORMULA_EQUALIZER && type != FilterFormula::FILTER_FORMULA_NOTCH &&
                        type != FilterFormula::FILTER_FORMULA_BAND_PASS &&
                        type != FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER &&
                        type != FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK &&
                        type != FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED);
#else
  internal::sin_cos(w0, sin_w0, cos_w0, false);
#endif
  // each case is built only when its type is (src/selected_types.h); a type left out gives the flat biquad
  switch (type) {
#ifdef MICRO_DSP_HAS_EQUALIZER
    case FilterFormula::FILTER_FORMULA_EQUALIZER:
      return equalizer(w0, cos_w0, gain_db, q);
#endif
#ifdef MICRO_DSP_HAS_TAN_BANDWIDTH
#ifdef MICRO_DSP_HAS_NOTCH
    case FilterFormula::FILTER_FORMULA_NOTCH:
#endif
#ifdef MICRO_DSP_HAS_BAND_PASS
    case FilterFormula::FILTER_FORMULA_BAND_PASS:
#endif
#ifdef MICRO_DSP_HAS_ALL_PASS_SECOND_ORDER
    case FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER:
#endif
#ifdef MICRO_DSP_HAS_PEAKING_3DB_FROM_PEAK
    case FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK:
#endif
    {
      const double half_bandwidth = w0 / (2.0 * q);
      if (!between(half_bandwidth, 0.0, HALF_PI_RAD))
        return impossible(ok);
      // check stability of  centred band pass; see docs/FILTERS.md#impossible-inputs
      if (type == FilterFormula::FILTER_FORMULA_BAND_PASS &&
          (!between(half_bandwidth, 0.0, w0) || !between(w0 + half_bandwidth, 0.0, 2.0 * HALF_PI_RAD)))
        return impossible(ok);
#ifdef MICRO_DSP_HAS_PEAKING_3DB_FROM_PEAK
      if (type == FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK)
        return peaking_3db_from_peak(tan_half_bandwidth(half_bandwidth), cos_w0, gain_db);
#endif
#if defined(MICRO_DSP_HAS_NOTCH) || defined(MICRO_DSP_HAS_BAND_PASS) || defined(MICRO_DSP_HAS_ALL_PASS_SECOND_ORDER)
      return bandwidth_filter(type, tan_half_bandwidth(half_bandwidth), cos_w0);
#else
        return impossible(ok);  // not reached
#endif
    }
#endif
#ifdef MICRO_DSP_HAS_NOTCH_RBJ
    case FilterFormula::FILTER_FORMULA_NOTCH_RBJ:
#endif
#ifdef MICRO_DSP_HAS_ALL_PASS_SECOND_ORDER_RBJ
    case FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ:
#endif
#ifdef MICRO_DSP_HAS_BAND_PASS_RBJ
    case FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ:
#endif
#ifdef MICRO_DSP_HAS_RBJ_BANDWIDTH
      return bandwidth_filter(type, sin_w0 / (2.0 * q), cos_w0);  // RBJ alpha
#endif
#ifdef MICRO_DSP_HAS_LOW_PASS_CHEBYSHEV
    case FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV:
#endif
#ifdef MICRO_DSP_HAS_HIGH_PASS_CHEBYSHEV
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV:
#endif
#ifdef MICRO_DSP_HAS_CHEBYSHEV
      if (!positive(ripple_db))  // the ripple must be above 0
        return impossible(ok);
      return chebyshev(type == FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV, sin_w0 / (1.0 + cos_w0), gain_db,
                       ripple_db);
#endif
#ifdef MICRO_DSP_HAS_LOW_PASS_FIRST_ORDER
    case FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER:
#endif
#ifdef MICRO_DSP_HAS_HIGH_PASS_FIRST_ORDER
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER:
#endif
#ifdef MICRO_DSP_HAS_ALL_PASS_FIRST_ORDER
    case FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER:
#endif
#ifdef MICRO_DSP_HAS_FIRST_ORDER
      return first_order(type, sin_w0 / (1.0 + cos_w0), gain_db);
#endif
#ifdef MICRO_DSP_HAS_BASS_SHELF
    case FilterFormula::FILTER_FORMULA_BASS_SHELF:
#endif
#ifdef MICRO_DSP_HAS_TREBLE_SHELF
    case FilterFormula::FILTER_FORMULA_TREBLE_SHELF:
#endif
#ifdef MICRO_DSP_HAS_BASS_TREBLE
      return bass_treble_shelf(type == FilterFormula::FILTER_FORMULA_TREBLE_SHELF, sin_w0, cos_w0, gain_db, shelf_rule);
#endif
#ifdef MICRO_DSP_HAS_PEAKING
    case FilterFormula::FILTER_FORMULA_PEAKING:
      return peaking(sin_w0, cos_w0, gain_db, q);
#endif
#ifdef MICRO_DSP_HAS_PEAKING_ANALOG_MATCHED
    case FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED:
      return peaking_analog_matched(w0, cos_w0, gain_db, q, ok);
#endif
#ifdef MICRO_DSP_HAS_LOW_SHELF
    case FilterFormula::FILTER_FORMULA_LOW_SHELF:
#endif
#ifdef MICRO_DSP_HAS_HIGH_SHELF
    case FilterFormula::FILTER_FORMULA_HIGH_SHELF:
#endif
#if defined(MICRO_DSP_HAS_LOW_SHELF) || defined(MICRO_DSP_HAS_HIGH_SHELF)
      return shelf(type == FilterFormula::FILTER_FORMULA_HIGH_SHELF, sin_w0, cos_w0, power_of_ten(gain_db, LN10_DIV_80),
                   q);
#endif
#ifdef MICRO_DSP_HAS_LOW_PASS
    case FilterFormula::FILTER_FORMULA_LOW_PASS:
#endif
#ifdef MICRO_DSP_HAS_HIGH_PASS
    case FilterFormula::FILTER_FORMULA_HIGH_PASS:
#endif
#ifdef MICRO_DSP_HAS_PASS
      return pass(type == FilterFormula::FILTER_FORMULA_HIGH_PASS, sin_w0, cos_w0, gain_db, q);
#endif
    default:
      return impossible(ok);
  }
}

// A failed design: the flat biquad with ok false, written in place, else copy result is a call to memcpy on ESP32
static DesignResult failed_design() { return {FLAT_BIQUAD, false}; }
static void set_failed(DesignResult &r) {
  r.biquad.b0 = 1.0;
  r.biquad.b1 = 0.0;
  r.biquad.b2 = 0.0;
  r.biquad.a1 = 0.0;
  r.biquad.a2 = 0.0;
  r.ok = false;
}

// The five coefficients all finite (a test of the bits, no floating point call)
static bool all_finite(const Biquad &b) {
  return finite(b.b0) && finite(b.b1) && finite(b.b2) && finite(b.a1) && finite(b.a2);
}

// Make a biquad for the design: built where it is returned; declared in design_internal.h so the tests can reach it
DesignResult internal::design_formula(double sample_rate, FilterFormula type, double frequency, double gain_db,
                                      double q, double ripple_db, ShelfRule shelf_rule) noexcept {
  bool ok = true;
  DesignResult r{design_standard(type, sample_rate, frequency, gain_db, q, ripple_db, shelf_rule, ok), ok};
  if (!r.ok || !all_finite(r.biquad))
    set_failed(r);
  return r;
}

// Fixed point conversion uses only arithmetic, no ldexp, round or fmax; see docs/FILTERS.md#fixed-point

// Range of a 32 bit fixed point word, and the most fraction bits it can have
static constexpr double LARGEST_WORD = std::numeric_limits<int32_t>::max();
static constexpr double SMALLEST_WORD = std::numeric_limits<int32_t>::min();
static constexpr uint8_t MAX_FRACTION_BITS = 31;

// The value of 1 for to_fixed_word, dividing by a power of two is exact; see docs/API.md#scale
static double fixed_unit(uint8_t fraction_bits, Scale scale) {
  if (fraction_bits > MAX_FRACTION_BITS)
    fraction_bits = MAX_FRACTION_BITS;
  if (scale == Scale::SCALE_POWER_OF_TWO)
    return static_cast<double>(uint32_t{1} << fraction_bits);
  return LARGEST_WORD / static_cast<double>(uint32_t{1} << (MAX_FRACTION_BITS - fraction_bits));
}

static int32_t scale_to_fixed(double scaled) {
  if (internal::is_nan(scaled))
    return 0;
  if (scaled >= LARGEST_WORD)
    return INT32_MAX;
  if (scaled <= SMALLEST_WORD)
    return INT32_MIN;
  return internal::round_half_away(scaled);
}

int32_t to_fixed_word(double value, uint8_t fraction_bits, Scale scale) noexcept {
  return scale_to_fixed(value * fixed_unit(fraction_bits, scale));
}

// Declared in design_internal.h so the tests can reach it; defined here, beside design_biquad() which uses it
double internal::q_from_prewarped_bandwidth(double bandwidth_hz, double sample_rate, double frequency) noexcept {
  const double nyquist = 0.5 * sample_rate;
  if (!positive(sample_rate) || !between(bandwidth_hz, 0.0, nyquist) || !between(frequency, 0.0, nyquist))
    return 0.0;
  double sin_x, cos_x;
  internal::sin_cos(0.5 * angular_frequency(sample_rate, bandwidth_hz), sin_x, cos_x);
  return positive_or_zero(0.5 * angular_frequency(sample_rate, frequency) * cos_x / sin_x);
}

double bandwidth_hz_from_octaves(double octaves, double center_frequency) noexcept {
  if (!positive(center_frequency) || !positive(octaves))
    return 0.0;
  const double h = std::exp(HALF_LN2 * octaves);  // 2^(N / 2)
  return positive_or_zero(center_frequency * (h - 1.0 / h));
}

// The rule: Q = f / BW, or the bandwidth measured on the prewarped axis; see docs/FILTERS.md#equalizer-bandwidth
double internal::q_from_bandwidth_hz(double sample_rate, BandwidthToQ rule, double bandwidth_hz,
                                     double center_frequency) noexcept {
  if (rule == BandwidthToQ::BANDWIDTH_TO_Q_PREWARPED)
    return q_from_prewarped_bandwidth(bandwidth_hz, sample_rate, center_frequency);
  if (rule != BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW || !positive(sample_rate) || !positive(bandwidth_hz) ||
      !between(center_frequency, 0.0, 0.5 * sample_rate))
    return 0.0;
  return positive_or_zero(center_frequency / bandwidth_hz);
}

static FilterFormula equalizer_formula(EqualizerFormula formula) {
  if (formula == EqualizerFormula::EQUALIZER_FORMULA_ZOLZER)
    return FilterFormula::FILTER_FORMULA_EQUALIZER;
  return formula == EqualizerFormula::EQUALIZER_FORMULA_ORFANIDIS ? FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK
                                                                  : FilterFormula::FILTER_FORMULA_PEAKING;
}

// Are profile's choices all within their enumerations (a profile is plain data, so a C caller's own can hold any value)
static bool valid_profile(const DacProfile &dac) {
  return dac.equalizer_by_q <= EqualizerFormula::EQUALIZER_FORMULA_ORFANIDIS &&
         dac.equalizer_by_bandwidth <= EqualizerFormula::EQUALIZER_FORMULA_ORFANIDIS &&
         dac.bandwidth_to_q <= BandwidthToQ::BANDWIDTH_TO_Q_PREWARPED &&
         dac.band_formula <= BandFormula::BAND_FORMULA_MITRA && dac.shelf_rule <= ShelfRule::SHELF_RULE_FROM_6DB;
}

// Designs a FilterType with the profile's conventions: the profile picks the formula and Q to design with;
// see docs/API.md#design_biquad, docs/ADDING_A_DAC.md#the-dac-profile-from-the-manufacturers-tuning-software
DesignResult design_biquad(double sample_rate, const DacProfile &dac, FilterType type, double frequency,
                           const FilterSettings &settings) noexcept {
  // a type out of range or not built, a profile with a value out of range, and both widths given
  if (type > FilterType::FILTER_TYPE_ALL_PASS_2 || !((MICRO_DSP_BUILT_TYPES >> static_cast<uint8_t>(type)) & 1u) ||
      !valid_profile(dac) || (settings.q != 0.0 && settings.bandwidth_hz != 0.0))
    return failed_design();
  const bool mitra = dac.band_formula == BandFormula::BAND_FORMULA_MITRA;
  double q = settings.q;
  FilterFormula formula = FilterFormula::FILTER_FORMULA_ALL_PASS;
  switch (type) {
    case FilterType::FILTER_TYPE_EQUALIZER_BY_Q:
      formula = equalizer_formula(dac.equalizer_by_q);
      break;
#if MICRO_DSP_TYPE_EQUALIZER_BY_BANDWIDTH  // the one type with a calculation of its own: left out when not selected
    case FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH:
      formula = equalizer_formula(dac.equalizer_by_bandwidth);
      q = internal::q_from_bandwidth_hz(sample_rate, dac.bandwidth_to_q, settings.bandwidth_hz, frequency);
      break;
#endif
    case FilterType::FILTER_TYPE_PEAKING_EQ:
      formula = FilterFormula::FILTER_FORMULA_PEAKING;
      break;
    case FilterType::FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED:
      formula = FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED;
      break;
    case FilterType::FILTER_TYPE_BASS_SHELF:
      formula = FilterFormula::FILTER_FORMULA_BASS_SHELF;
      break;
    case FilterType::FILTER_TYPE_TREBLE_SHELF:
      formula = FilterFormula::FILTER_FORMULA_TREBLE_SHELF;
      break;
    case FilterType::FILTER_TYPE_LOW_SHELF:
      formula = FilterFormula::FILTER_FORMULA_LOW_SHELF;
      break;
    case FilterType::FILTER_TYPE_HIGH_SHELF:
      formula = FilterFormula::FILTER_FORMULA_HIGH_SHELF;
      break;
    case FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_1:
      formula = FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER;
      break;
    case FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1:
      formula = FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER;
      break;
    case FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2:
      formula = FilterFormula::FILTER_FORMULA_LOW_PASS;
      break;
    case FilterType::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2:
      formula = FilterFormula::FILTER_FORMULA_HIGH_PASS;
      break;
    case FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2:
    case FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2:
      formula = type == FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2 ? FilterFormula::FILTER_FORMULA_LOW_PASS
                                                                       : FilterFormula::FILTER_FORMULA_HIGH_PASS;
      q = dac.q_butterworth;
      break;
    case FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2:
    case FilterType::FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2:
      formula = type == FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2 ? FilterFormula::FILTER_FORMULA_LOW_PASS
                                                                          : FilterFormula::FILTER_FORMULA_HIGH_PASS;
      q = dac.q_linkwitz_riley;
      break;
    case FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2:
    case FilterType::FILTER_TYPE_BESSEL_HIGH_PASS_2:
      formula = type == FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2 ? FilterFormula::FILTER_FORMULA_LOW_PASS
                                                                  : FilterFormula::FILTER_FORMULA_HIGH_PASS;
      q = dac.q_bessel;
      break;
    case FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2:
      formula = FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV;
      break;
    case FilterType::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2:
      formula = FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV;
      break;
    case FilterType::FILTER_TYPE_NOTCH:
      formula = mitra ? FilterFormula::FILTER_FORMULA_NOTCH : FilterFormula::FILTER_FORMULA_NOTCH_RBJ;
      q = internal::q_from_bandwidth_hz(sample_rate, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, settings.bandwidth_hz,
                                        frequency);
      break;
    case FilterType::FILTER_TYPE_BAND_PASS:
      formula = mitra ? FilterFormula::FILTER_FORMULA_BAND_PASS : FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ;
      q = internal::q_from_bandwidth_hz(sample_rate, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, settings.bandwidth_hz,
                                        frequency);
      break;
    case FilterType::FILTER_TYPE_ALL_PASS_2:
      formula = mitra ? FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER
                      : FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ;
      q = internal::q_from_bandwidth_hz(sample_rate, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, settings.bandwidth_hz,
                                        frequency);
      break;
    case FilterType::FILTER_TYPE_ALL_PASS_1:
      formula = FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER;
      break;
    default:  // values out of range, already refused above
      return failed_design();
  }
  return internal::design_formula(sample_rate, formula, frequency, settings.gain_db, q, settings.ripple_db,
                                  dac.shelf_rule);
}

// One side of the transformed section, not inlined (called twice); see docs/FILTERS.md#linkwitz-transform
MICRO_DSP_NOINLINE
static void bilinear_side(double x, double q, double out[3]) {
  const double x2 = x * x, x_q = x / q;
  out[0] = x2 + x_q + 1.0;
  out[1] = 2.0 * (x2 - 1.0);
  out[2] = x2 - x_q + 1.0;
}

// Linkwitz transform by the bilinear transform prewarped; see docs/FILTERS.md#linkwitz-transform
static Biquad linkwitz_transform(double sample_rate, double f0, double q0, double fp, double qp, bool &ok) {
  const double nyquist = 0.5 * sample_rate;
  if (!positive(sample_rate) || !between(f0, 0.0, nyquist) || !between(fp, 0.0, nyquist) || !positive(q0) ||
      !positive(qp))
    return impossible(ok);
  const double fc = 0.5 * (f0 + fp);
  double sin_c, cos_c;
  internal::sin_cos(PI_RAD * fc / sample_rate, sin_c, cos_c);
  const double t = sin_c / cos_c;  // tan(pi fc / Fs), fc below Nyquist so cos is above 0
  double num[3], den[3];
  bilinear_side(f0 / fc * t, q0, num);
  bilinear_side(fp / fc * t, qp, den);
  const double inv_a0 = 1.0 / den[0];
  return {num[0] * inv_a0, num[1] * inv_a0, num[2] * inv_a0, den[1] * inv_a0, den[2] * inv_a0};
}

// Calculate linkwitz transform, built where it is returned
DesignResult design_linkwitz_transform(double sample_rate, double f0, double q0, double fp, double qp) noexcept {
  bool ok = true;
  DesignResult r{linkwitz_transform(sample_rate, f0, q0, fp, qp, ok), ok};
  if (!r.ok || !all_finite(r.biquad))
    set_failed(r);
  return r;
}

}  // namespace micro_dsp
