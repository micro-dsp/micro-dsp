// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

#include <cfloat>
#include <cmath>
#include <cstddef>
#include <limits>

#include "double_bits.h"
#include "micro_dsp.h"
#include "trig.h"

// Response from chain of biquads: calculate_gain_db(), peak search, search_peak_gain_db()
// see docs/FILTERS.md#magnitude and docs/FILTERS.md#peak-search

namespace micro_dsp {

using internal::finite;
using internal::is_nan;
using internal::positive;
using internal::PI_RAD;
using internal::within;

// ---- helpers, this file only (static): |H|^2 of a chain and its dB, for both public functions ----

// One side's |N|^2 as terms of phi = sin^2(pi f / Fs), in double and single precision; see docs/FILTERS.md#magnitude
template<typename T> struct MagnitudeTermsOf { T constant, quadratic, linear; };
using MagnitudeTerms = MagnitudeTermsOf<double>;
using MagnitudeTermsF = MagnitudeTermsOf<float>;

// The terms of one side, in double precision. Not inlined: it is called for each side of every biquad, and the
// compiler would copy its double precision arithmetic (a software call for each operation on the ESP32) into each place
MICRO_DSP_NOINLINE
static MagnitudeTerms magnitude_terms(double c0, double c1, double c2) {
  const double sum = c0 + c1 + c2, c0_c2 = c0 * c2;
  return {sum * sum, 16.0 * c0_c2, 4.0 * (c0 * c1 + 4.0 * c0_c2 + c1 * c2)};
}

// One side's |N|^2 at phi from its terms, in either precision; see docs/FILTERS.md#magnitude
template<typename T> MICRO_DSP_ALWAYS_INLINE static T side_squared(const MagnitudeTermsOf<T> &t, T phi) {
  return t.constant + phi * (t.quadratic * phi - t.linear);
}

// One biquad's |H|^2 in single precision (the sweep), kept at or above 1e-20 (-200 dB)
MICRO_DSP_ALWAYS_INLINE static float biquad_gain_squared(const MagnitudeTermsF &n, const MagnitudeTermsF &d,
                                                         float phi) {
  const float ratio = side_squared(n, phi) / side_squared(d, phi);
  return ratio > 1e-20f ? ratio : 1e-20f;
}

// The chain's |H|^2 at phi from its worked out terms: single precision for the sweep, double for the refinement;
// along: the highest |H|^2 along the chain, at its input (1) or after any biquad; see docs/FILTERS.md#peak-search
static float gain_squared(const MagnitudeTermsF *terms, size_t count, float phi, bool along) {
  float product = 1.0f, top = 1.0f;
  for (size_t i = 0; i < count; i++) {
    product *= biquad_gain_squared(terms[2 * i], terms[2 * i + 1], phi);
    if (!along || product > top)
      top = product;
  }
  return top;
}
MICRO_DSP_NOINLINE static double side_squared_shared(const MagnitudeTerms &t, double phi) {
  return side_squared(t, phi);
}
// double: numerators and denominators multiplied, then one division (a software call on the ESP32) after the last
// biquad; along: after each biquad above the highest so far (one multiplication a biquad)
static double gain_squared(const MagnitudeTerms *terms, size_t count, double phi, bool along) {
  double numerator = 1.0, denominator = 1.0, top = 1.0;
  for (size_t i = 0; i < count; i++) {
    numerator *= side_squared_shared(terms[2 * i], phi);
    denominator *= side_squared_shared(terms[2 * i + 1], phi);
    if (along ? numerator > top * denominator : i + 1 == count)
      top = numerator / denominator;
  }
  return top > 1e-20 ? top : 1e-20;
}

// The same product from the biquads, working out each biquad's terms at this phi
static double gain_squared(const Biquad *biquads, size_t count, double phi) {
  double numerator = 1.0, denominator = 1.0;
  for (size_t i = 0; i < count; i++) {
    const Biquad &b = biquads[i];
    numerator *= side_squared_shared(magnitude_terms(b.b0, b.b1, b.b2), phi);
    denominator *= side_squared_shared(magnitude_terms(1.0, b.a1, b.a2), phi);
  }
  const double ratio = numerator / denominator;
  return ratio > 1e-20 ? ratio : 1e-20;
}

// phi = sin^2(w / 2) = sin^2(pi f / Fs), inputs already checked
static double sin2_half_w_of(double frequency, double sample_rate) {
  double sin_half, cos_half;
  internal::sin_cos(PI_RAD * frequency / sample_rate, sin_half, cos_half);
  return sin_half * sin_half;
}

static bool valid_rate(double sample_rate) { return positive(sample_rate); }

// True when every coefficient is finite and, with stable_too, every biquad is stable; not inlined: called twice
MICRO_DSP_NOINLINE
static bool usable(std::span<const Biquad> biquads, bool stable_too) {
  for (const Biquad &b : biquads) {
    if (!(finite(b.b0) && finite(b.b1) && finite(b.b2) && finite(b.a1) && finite(b.a2)))
      return false;
    if (stable_too && (std::fabs(b.a2) >= 1.0 || std::fabs(b.a1) >= 1.0 + b.a2))  // finite here, so no NaN
      return false;
  }
  return true;
}

// ln(x) by a short series, in place of the maths library's log (about 1 KB); see docs/FILTERS.md#magnitude
MICRO_DSP_NOINLINE static double natural_log(double x) {
  if (!finite(x))
    return x;
  const int32_t high = internal::high_word(x);
  int exponent = ((high >> internal::EXPONENT_SHIFT) & internal::EXPONENT_MASK) - 1023;
  // the mantissa as m in [1, 2), moved to [sqrt(1/2), sqrt(2)) (0x6a09e: the top mantissa bits of sqrt(2))
  int32_t mantissa_high = (high & 0x000fffff) | 0x3ff00000;
  if ((high & 0x000fffff) >= 0x6a09e) {
    mantissa_high -= 0x00100000;
    exponent++;
  }
  const double m = internal::with_high_word(x, mantissa_high);
  const double t = (m - 1.0) / (m + 1.0), t2 = t * t;
  double sum = 1.0 / 19.0;
  for (int k = 17; k >= 1; k -= 2)
    sum = 1.0 / k + t2 * sum;
  return 2.0 * t * sum + exponent * internal::LN2;
}

// 10 log10(x)
static double db_of_gain_squared(double x) {
  static constexpr double TEN_DIV_LN10 = 4.34294481903251827651;  // 10 / ln(10); std::numbers' is one bit away
  return TEN_DIV_LN10 * natural_log(x);
}

// ---- helpers, this file only (static): the peak search ----

// Below any |H|^2: the value before the first point
static constexpr double NO_VALUE = -1.0;

// Most biquads that are not flat the peak search takes (their terms are kept on the stack); see peak_search_fits()
static constexpr size_t MAX_PEAK_SEARCH_BIQUADS = 16;

// The sweep's steps an octave, and the lowest start frequency
static constexpr unsigned STEPS_PER_OCTAVE = 24;
static constexpr double MIN_START_HZ = 1.0;

// Golden-section steps that refine each peak of the sweep, and 1 / the golden ratio
static constexpr unsigned GOLDEN_STEPS = 12;
static constexpr double INV_GOLDEN = 0.61803398874989484820;

// True for a flat biquad (|H| = 1 everywhere), which the peak search leaves out
static bool flat_biquad(const Biquad &b) { return b.b0 == 1.0 && b.b1 == b.a1 && b.b2 == b.a2; }

// The number of biquads that are not flat
static size_t active_count(std::span<const Biquad> biquads) {
  size_t active = 0;
  for (const Biquad &b : biquads)
    active += flat_biquad(b) ? 0U : 1U;
  return active;
}

// What search_peak_gain_db() evaluates: the terms of the biquads that are not flat
struct PeakSearch {
  uint16_t active;                // the biquads that are not flat: the number of biquads in terms and single
  bool along;                     // the highest level along the chain, not its gain at the end
  const MagnitudeTerms *terms;    // both sides of each, in double precision
  const MagnitudeTermsF *single;  // null: the sweep is in double precision
  float angle;                    // pi / Fs, for the single precision sine (here: no padding on the ESP32)
  double sample_rate;
};

// |H|^2 in double precision (along: the highest level along the chain)
static double gain_squared_at(const PeakSearch &s, double f) {
  return gain_squared(s.terms, s.active, sin2_half_w_of(f, s.sample_rate), s.along);
}

// sin(x) for 0 <= x <= pi/2 in single precision, error below 2e-9 (Abramowitz and Stegun 4.3.97): the sweep's angle
// pi f / Fs stays in that range, so the maths library's sinf and its argument reduction are not needed
MICRO_DSP_ALWAYS_INLINE static float sine_quarter(float x) {
  const float x2 = x * x;
  return x * (1.0f + x2 * (-0.1666666664f +
                           x2 * (0.0083333315f + x2 * (-0.0001984090f + x2 * (0.0000027526f + x2 * -0.0000000239f)))));
}

// |H|^2 for the sweep as a float: the sweep only finds where the peaks are, and the ESP32 does floats in hardware;
// see docs/FILTERS.md#peak-search
static float sweep_gain_squared_at(const PeakSearch &s, double f) {
  if (s.single == nullptr) {
    const double m = gain_squared_at(s, f);
    return m < static_cast<double>(FLT_MAX) ? static_cast<float>(m) : FLT_MAX;
  }
  const float sine = sine_quarter(s.angle * static_cast<float>(f));
  return gain_squared(s.single, s.active, sine * sine, s.along);
}

// The frequency where phi = sin^2(pi f / Fs), 0 < phi < 1: bisection on the single precision sine, no asin linked
static double frequency_of(const PeakSearch &s, float phi) {
  float lo = 0.0f, hi = static_cast<float>(0.5 * s.sample_rate);
  for (unsigned i = 0; i < 32; i++) {
    const float mid = 0.5f * (lo + hi), sine = sine_quarter(s.angle * mid);
    (sine * sine < phi ? lo : hi) = mid;
  }
  return 0.5f * (lo + hi);
}

// One peak of the sweep at f, refined in double precision: f itself, then a golden-section search between its
// neighbours lo and hi; best and best_f keep the highest |H|^2 found and where
static void refine_peak(const PeakSearch &s, double lo, double f, double hi, double &best, double &best_f) {
  const auto keep = [&best, &best_f](double x, double m) {
    if (m > best) {
      best = m;
      best_f = x;
    }
  };
  keep(f, gain_squared_at(s, f));
  double x1 = hi - INV_GOLDEN * (hi - lo), x2 = lo + INV_GOLDEN * (hi - lo);
  double m1 = gain_squared_at(s, x1), m2 = gain_squared_at(s, x2);
  keep(x1, m1);
  keep(x2, m2);
  for (unsigned i = 0; i < GOLDEN_STEPS; i++) {
    if (m1 >= m2) {  // the top is below x2
      hi = x2, x2 = x1, m2 = m1;
      x1 = hi - INV_GOLDEN * (hi - lo);
      m1 = gain_squared_at(s, x1);
      keep(x1, m1);
    } else {
      lo = x1, x1 = x2, m1 = m2;
      x2 = lo + INV_GOLDEN * (hi - lo);
      m2 = gain_squared_at(s, x2);
      keep(x2, m2);
    }
  }
}

// ---- the public functions, declared in include/micro_dsp.h; see docs/API.md ----

// The gain of the list at a frequency in dB; see docs/FILTERS.md#magnitude
double calculate_gain_db(double sample_rate, std::span<const Biquad> biquads, double frequency) noexcept {
  if (!valid_rate(sample_rate) || !within(frequency, 0.0, 0.5 * sample_rate) || !usable(biquads, false))
    return std::numeric_limits<double>::quiet_NaN();
  return db_of_gain_squared(gain_squared(biquads.data(), biquads.size(), sin2_half_w_of(frequency, sample_rate)));
}

// True when the peak search takes the list: at most MAX_PEAK_SEARCH_BIQUADS biquads that are not flat
bool peak_search_fits(std::span<const Biquad> biquads) noexcept {
  return active_count(biquads) <= MAX_PEAK_SEARCH_BIQUADS;
}

// The highest gain of the list from f_start to f_stop (along: the highest level along it), and where: a single
// precision sweep, each peak refined in double precision; see docs/FILTERS.md#peak-search
PeakResult search_peak_gain_db(double sample_rate, std::span<const Biquad> biquads, double f_start, double f_stop,
                               bool along) noexcept {
  static constexpr float RISE = 1.00001f;     // a sweep peak must rise this much: single precision noise is not a peak
  static constexpr float WITHIN = 0.01f;      // and be within 20 dB of the highest sweep point
  static constexpr double SEED_WITHIN = 0.8;  // a pole frequency is refined within 1 dB of the best so far
  // one result, filled in and returned in place (a copy of it is a call to memcpy on the ESP32)
  PeakResult result;
  result.ok = false;
  result.gain_db = std::numeric_limits<double>::quiet_NaN();
  result.frequency = result.gain_db;
  const Biquad *const list = biquads.data();
  const size_t count = biquads.size();
  // the sweep ends at f_stop or Nyquist; ok false for a start below 1 Hz (it bounds the sweep), a biquad not finite or
  // not stable, more than MAX_PEAK_SEARCH_BIQUADS not flat
  const double stop = f_stop < 0.5 * sample_rate ? f_stop : 0.5 * sample_rate;
  // (stop is at most f_stop, so a start within [MIN_START_HZ, stop] also has f_stop at or above it)
  if (!valid_rate(sample_rate) || is_nan(f_stop) || !within(f_start, MIN_START_HZ, stop) || !usable(biquads, true) ||
      !peak_search_fits(biquads))
    return result;
  MagnitudeTerms terms[2 * MAX_PEAK_SEARCH_BIQUADS];
  MagnitudeTermsF single[2 * MAX_PEAK_SEARCH_BIQUADS];
  // double precision terms of each side, worked out once, flat biquads left out
  size_t active = 0;
  for (size_t i = 0; i < count; i++) {
    if (flat_biquad(list[i]))
      continue;
    terms[2 * active] = magnitude_terms(list[i].b0, list[i].b1, list[i].b2);
    terms[2 * active + 1] = magnitude_terms(1.0, list[i].a1, list[i].a2);
    active++;
  }
  // single precision copies for the sweep, unless a term does not fit single precision
  bool fits_single = true;
  for (size_t i = 0; i < 2 * active; i++) {
    fits_single = fits_single && std::fabs(terms[i].constant) <= static_cast<double>(FLT_MAX) &&
                  std::fabs(terms[i].quadratic) <= static_cast<double>(FLT_MAX) &&
                  std::fabs(terms[i].linear) <= static_cast<double>(FLT_MAX);
    single[i] = {static_cast<float>(terms[i].constant), static_cast<float>(terms[i].quadratic),
                 static_cast<float>(terms[i].linear)};
  }
  const float angle = static_cast<float>(PI_RAD / sample_rate);
  const PeakSearch s = {static_cast<uint16_t>(active),  along, terms,
                        fits_single ? single : nullptr, angle, sample_rate};
  // the sweep's points: f_start, every 1/24 octave, then stop
  const double step = std::exp(internal::LN2 / STEPS_PER_OCTAVE);
  // pass 1: the highest sweep point, and its number
  float top = static_cast<float>(NO_VALUE);
  size_t top_index = 0, index = 0;
  for (double f = f_start;; f *= step, index++) {
    const bool last = f >= stop;
    if (last)
      f = stop;
    const float m = sweep_gain_squared_at(s, f);
    if (m > top) {
      top = m;
      top_index = index;
    }
    if (last)
      break;
  }
  // pass 2: refine each peak between its neighbours; a peak is a rising point not below the next one and within
  // 20 dB of the highest, plus the highest point itself
  double best = NO_VALUE, best_f = f_start;
  float m_before = static_cast<float>(NO_VALUE), m_previous = static_cast<float>(NO_VALUE);
  double f_before = f_start, f_previous = f_start;
  index = 0;
  for (double f = f_start;; f *= step, index++) {
    const bool last = f >= stop;
    if (last)
      f = stop;
    const float m = sweep_gain_squared_at(s, f);
    if (index > 0 &&
        (index - 1 == top_index || (m_previous > m_before * RISE && m_previous >= m && m_previous >= WITHIN * top)))
      refine_peak(s, f_before, f_previous, f, best, best_f);
    if (last) {
      if (index == top_index || (m > m_previous * RISE && m >= WITHIN * top))
        refine_peak(s, f_previous, f, f, best, best_f);
      break;
    }
    m_before = m_previous;
    m_previous = m;
    f_before = f_previous;
    f_previous = f;
  }
  // pass 3: narrow poles can make a peak the sweep misses (narrow boosts side by side): each biquad's pole frequency
  // is refined too when the gain there is within 1 dB of the best so far; see docs/FILTERS.md#peak-search
  for (size_t i = 0; i < count; i++) {
    if (flat_biquad(list[i]))
      continue;
    // |A|^2 = constant - linear phi + quadratic phi^2 has a smallest value (quadratic above 0) at phi = linear /
    // (2 quadratic); narrow (pole Q about 4 or more) when that value is at most phi^2 (1 - phi)
    const MagnitudeTerms d = magnitude_terms(1.0, list[i].a1, list[i].a2);
    if (!positive(d.quadratic))
      continue;
    const double phi = d.linear / (2.0 * d.quadratic);
    if (phi > 0.0 && phi < 1.0 && side_squared(d, phi) <= phi * phi * (1.0 - phi)) {
      const double f = frequency_of(s, static_cast<float>(phi));
      if (f > f_start && f < stop && gain_squared_at(s, f) >= SEED_WITHIN * best)
        refine_peak(s, f / step > f_start ? f / step : f_start, f, f * step < stop ? f * step : stop, best, best_f);
    }
  }
  result.ok = true;
  result.gain_db = db_of_gain_squared(best);
  result.frequency = best_f;
  return result;
}

}  // namespace micro_dsp
