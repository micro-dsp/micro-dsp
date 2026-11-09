// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

#include <cfloat>
#include <cmath>
#include <cstddef>

#include "fixed_point.h"
#include "micro_dsp.h"
#include "trig.h"

// The response of a biquad or a chain of them: magnitude_db(), chain_magnitude_db() and the peak search
// chain_peak_db(); see docs/FILTERS.md#magnitude and docs/FILTERS.md#peak-search

namespace micro_dsp {

using internal::finite;
using internal::PI;

// |N|^2 of one side (b0,b1,b2 or 1,a1,a2) at phi = sin^2(pi f / Fs): RBJ cookbook form, precise at low frequencies;
// see docs/FILTERS.md#magnitude. Written as sum_squared + phi (a phi - b), where the three terms depend on the
// coefficients only, so a search that evaluates many frequencies works them out once. In double precision (SideTerms)
// and, for the peak search's sweep, in single precision (SideTermsF)
template<typename T> struct SideTermsOf {
  T sum_squared, a, b;
};
using SideTerms = SideTermsOf<double>;
using SideTermsF = SideTermsOf<float>;

// The terms of one side, in double precision. Not inlined: it is called for each side of every biquad, and the
// compiler would copy its double precision arithmetic (a software call for each operation on the ESP32) into each place
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static SideTerms side_terms(double c0, double c1, double c2) {
  const double sum = c0 + c1 + c2, c0_c2 = c0 * c2;
  return {sum * sum, 16.0 * c0_c2, 4.0 * (c0 * c1 + 4.0 * c0_c2 + c1 * c2)};
}

// One biquad's |H|^2 from the terms of its numerator and denominator, in either precision: the one place the formula
// is written. Kept at or above 1e-20 (-200 dB), as rounding can take the value at a zero of the response slightly
// below 0
template<typename T> MICRO_DSP_ALWAYS_INLINE T ratio_of(const SideTermsOf<T> &n, const SideTermsOf<T> &d, T phi) {
  static constexpr T FLOOR = static_cast<T>(1e-20);
  const T ratio = (n.sum_squared + phi * (n.a * phi - n.b)) / (d.sum_squared + phi * (d.a * phi - d.b));
  return ratio > FLOOR ? ratio : FLOOR;
}

// Each biquad's |H|^2 in the chain evaluations below. Single precision: inlined, the sweep's inner loop, where the
// ESP32 does each operation in hardware. Double precision: not inlined, so every chain evaluation shares one copy of
// its software calls
static inline float ratio_squared(const SideTermsF &n, const SideTermsF &d, float phi) { return ratio_of(n, d, phi); }
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static double ratio_squared(const SideTerms &n, const SideTerms &d, double phi) {
  return ratio_of(n, d, phi);
}

// The product of the chain's |H|^2 at phi, from terms worked out beforehand: numerator and denominator of each biquad
// in turn
template<typename T> static T chain_magnitude_squared(const SideTermsOf<T> *terms, size_t count, T phi) {
  T product = 1;
  for (size_t i = 0; i < count; i++)
    product *= ratio_squared(terms[2 * i], terms[2 * i + 1], phi);
  return product;
}

// The same product from the biquads, working out each biquad's terms at this phi
static double chain_magnitude_squared(const Biquad *biquads, size_t count, double phi) {
  double product = 1.0;
  for (size_t i = 0; i < count; i++) {
    const Biquad &b = biquads[i];
    product *= ratio_squared(side_terms(b.b0, b.b1, b.b2), side_terms(1.0, b.a1, b.a2), phi);
  }
  return product;
}

// phi = sin^2(pi f / Fs), inputs already checked
static double phi_at(double frequency, double sample_rate) {
  double sin_half, cos_half;
  internal::sin_cos(PI * frequency / sample_rate, sin_half, cos_half);
  return sin_half * sin_half;
}

static bool valid_rate(double sample_rate) { return sample_rate > 0.0 && finite(sample_rate); }

// 10 log10(x) from log alone (log10 calls log, so this saves log10's code)
static double ten_log10(double x) {
  static constexpr double TEN_DIV_LN10 = 4.34294481903251827651;  // 10 / ln(10)
  return TEN_DIV_LN10 * std::log(x);
}

double magnitude_db(const Biquad &biquad, double frequency, double sample_rate) {
  return chain_magnitude_db(&biquad, 1, frequency, sample_rate);
}

double chain_magnitude_db(const Biquad *biquads, size_t count, double frequency, double sample_rate) {
  // NOLINTNEXTLINE(readability-simplify-boolean-expr): written so that not a number fails
  if (!valid_rate(sample_rate) || !(frequency >= 0.0 && frequency <= 0.5 * sample_rate) ||
      (biquads == nullptr && count != 0))
    return std::nan("");
  return ten_log10(chain_magnitude_squared(biquads, count, phi_at(frequency, sample_rate)));
}

// Below any |H|^2: the value of a point not seen yet, in the peak search
static constexpr double NO_VALUE = -1.0;

// The longest chain whose terms are worked out once, before the sweep: the terms of a biquad do not depend on the
// frequency, so a sweep of about 370 points need not repeat them. They are kept in arrays on the stack (no
// allocation), which sets the limit; a longer chain is evaluated from its biquads at every point. Biquads that do
// nothing are not counted, see flat_biquad()
static constexpr size_t MAX_PRECOMPUTED_BIQUADS = 16;

// The levels of a rescan: each halves the step of the level before, down to steps 1/64 as wide as the sweep's
static constexpr unsigned RESCAN_LEVELS = 6;

// A biquad with b0 = 1, b1 = a1 and b2 = a2 has the same numerator and denominator, so its |H|^2 is exactly 1 at every
// frequency and it can be left out of a peak search without changing a bit of the result. A DAC has more biquads than
// a setting uses (the unused ones are flat), and a peak 0 dB filter is flat too
static bool flat_biquad(const Biquad &b) { return b.b0 == 1.0 && b.b1 == b.a1 && b.b2 == b.a2; }

// What chain_peak_db() evaluates: the chain, and for a chain of up to MAX_PRECOMPUTED_BIQUADS biquads its terms
// (double, for the rescans; single, for the sweep, unless a term does not fit single precision). The single precision
// terms are used because the ESP32 has a single precision FPU, and does double precision in software (about 100 times
// slower)
struct PeakSearch {
  const Biquad *biquads;
  size_t count;
  size_t active;             // the biquads that are not flat: the number of biquads in terms and single
  const SideTerms *terms;    // null: not worked out
  const SideTermsF *single;  // null: the sweep is in double precision
  double sample_rate;
  float angle;                       // pi / Fs, for the single precision sine
  double level_step[RESCAN_LEVELS];  // the step of each rescan level, worked out once per search
};

// |H|^2 in double precision
static double magnitude_squared(const PeakSearch &s, double f) {
  const double phi = phi_at(f, s.sample_rate);
  return s.terms != nullptr ? chain_magnitude_squared(s.terms, s.active, phi)
                            : chain_magnitude_squared(s.biquads, s.count, phi);
}

// |H|^2 for the sweep, as a single precision number: the sweep only finds where the peaks are, and the ESP32 compares
// and multiplies single precision numbers in hardware, double precision ones in software. Calculated in single
// precision if the chain allows it
static float sweep_magnitude_squared(const PeakSearch &s, double f) {
  if (s.single == nullptr) {
    const double m = magnitude_squared(s, f);
    return m < FLT_MAX ? static_cast<float>(m) : FLT_MAX;
  }
  const float sine = std::sin(s.angle * static_cast<float>(f));
  return chain_magnitude_squared(s.single, s.active, sine * sine);
}

// The rescan of a sweep peak, in double precision: from the point before the peak, steps half as wide, finds the peak
// at that level, and repeats from the point before it, for RESCAN_LEVELS levels.
// The highest value seen is kept in best, and at what frequency in best_f.
// A level's points 0, 2 and 4 are the level before's last three points, so their values are reused, not recomputed.
static void rescan_peak(const PeakSearch &s, double from, double stop, double &best, double &best_f) {
  // the last three points of the level before and their values: this level's points 0, 2 and 4 are those from first
  // on (none for level 1). Kept where they are, not copied: on the ESP32 a copy of a few doubles is a call to memcpy
  double known_f[3] = {}, known_m[3] = {};
  unsigned first = 0, known = 0;
  for (const double step : s.level_step) {
    double f = from, f_before = from, f_previous = from, m_before = NO_VALUE, m_previous = NO_VALUE;
    for (unsigned point = 0;; point++) {
      // this point's value: from the level before (points 0, 2, 4), else worked out
      double m;
      if (point % 2 == 0 && point / 2 < known) {
        f = known_f[first + point / 2], m = known_m[first + point / 2];
      } else {
        if (!(f < stop))
          f = stop;
        if (known > 0 && f == known_f[2]) {
          m = known_m[2];  // stop, reached by the level before as well (its last point)
        } else {
          m = magnitude_squared(s, f);
          if (m > best)
            best = m, best_f = f;
        }
      }
      // the peak of this level: the previous point, if not lower than both neighbours; or the last point, if rising
      const bool last = !(f < stop);
      const bool peak = m_previous >= m_before && m_previous >= m;
      if (peak || (last && m >= m_previous)) {
        // keep the points the next level reuses: from the point before the peak (from the peak if first or last)
        first = peak && point >= 2 ? 0 : (point >= 1 ? 1 : 2);
        known = 3 - first;
        known_f[0] = f_before, known_m[0] = m_before, known_f[1] = f_previous, known_m[1] = m_previous;
        known_f[2] = f, known_m[2] = m;
        from = known_f[first];
        break;
      }
      if (last)
        return;
      // step on: this point becomes the previous one
      f_before = f_previous, m_before = m_previous, f_previous = f, m_previous = m;
      f *= step;
    }
  }
}

// A sweep peak waiting for its rescan: where the rescan starts (the point before the peak), the peak's sweep value and
// its number in the sweep
struct SweepPeak {
  double from;
  float m;
  size_t index;
};

// The sweep peaks kept for rescanning after the sweep, when the highest sweep point is known
// A peak found when the list is full is rescanned at once
static constexpr size_t MAX_WAITING_PEAKS = 4;

// The highest gain of the chain from f_start to f_stop, and where it is; see docs/FILTERS.md#peak-search
// 1. Sweep: |H|^2 of the whole chain at f_start, then at every
//    step of 2^(1 / steps_per_octave) in frequency, and last at f_stop (or Nyquist, if lower).
//    Chains of up to MAX_PRECOMPUTED_BIQUADS non-flat biquads are swept in single precision, longer ones in double.
// 2. Peak: a point that rises by 1e-5 over the one before, is not lower than the one after (the last point needs only
//    to rise) and is within 20 dB of the highest sweep point; and the highest sweep point. The true peak lies near one
//    but a sweep step can land beside a sharp peak and read it low.
// 3. Rescan, after the sweep, in double precision: see rescan_peak()
ChainPeak chain_peak_db(const Biquad *biquads, size_t count, double sample_rate, double f_start, double f_stop,
                        unsigned steps_per_octave) {
  static constexpr float RISE = 1.00001f;  // a sweep peak must rise this much: single precision noise is not a peak
  static constexpr float WITHIN = 0.01f;   // and be within 20 dB of the highest sweep point
  // inputs: the sweep ends at f_stop or Nyquist, whichever is lower
  const double stop = f_stop < 0.5 * sample_rate ? f_stop : 0.5 * sample_rate;
  if (!valid_rate(sample_rate) || !(f_start > 0.0) || !(f_stop >= f_start) || !(f_start <= stop) ||
      steps_per_octave == 0 || (biquads == nullptr && count != 0))
    return {std::nan(""), std::nan("")};
  SideTerms terms[2 * MAX_PRECOMPUTED_BIQUADS];
  SideTermsF single[2 * MAX_PRECOMPUTED_BIQUADS];
  PeakSearch s = {biquads, count, 0, nullptr, nullptr, sample_rate, static_cast<float>(PI / sample_rate), {}};
  // the sweep's step, and each rescan level's: the sweep's step to the power 2^-level
  const double ln_step = internal::LN2 / steps_per_octave;
  const double step = std::exp(ln_step);
  for (unsigned level = 1; level <= RESCAN_LEVELS; level++)
    s.level_step[level - 1] = std::exp(ln_step / static_cast<double>(1u << level));
  // count the biquads that are not flat; up to MAX_PRECOMPUTED_BIQUADS of them get their terms worked out once
  size_t active = 0;
  for (size_t i = 0; i < count; i++)
    active += flat_biquad(biquads[i]) ? 0 : 1;
  if (active <= MAX_PRECOMPUTED_BIQUADS) {
    bool fits_single = true;
    size_t k = 0;
    // double precision terms of each side, flat biquads left out (for the rescans)
    for (size_t i = 0; i < count; i++) {
      if (flat_biquad(biquads[i]))
        continue;
      terms[2 * k] = side_terms(biquads[i].b0, biquads[i].b1, biquads[i].b2);
      terms[2 * k + 1] = side_terms(1.0, biquads[i].a1, biquads[i].a2);
      k++;
    }
    s.active = active;
    // single precision copies for the sweep, unless a term does not fit single precision
    for (size_t i = 0; i < 2 * active; i++) {
      fits_single = fits_single && std::fabs(terms[i].sum_squared) <= FLT_MAX && std::fabs(terms[i].a) <= FLT_MAX &&
                    std::fabs(terms[i].b) <= FLT_MAX;
      single[i] = {static_cast<float>(terms[i].sum_squared), static_cast<float>(terms[i].a),
                   static_cast<float>(terms[i].b)};
    }
    s.terms = terms;
    s.single = fits_single ? single : nullptr;
  }
  // the best value the rescans find (|H|^2) with its frequency
  double best = NO_VALUE, best_f = f_start;
  // the highest sweep point so far, its number, the point before it, and whether it has been rescanned
  float top = static_cast<float>(NO_VALUE);
  double top_from = f_start;
  size_t top_index = 0, index = 0;
  bool top_done = false;
  // sweep peaks wait here for their rescan, so the 20 dB are counted from the highest point of the whole sweep
  SweepPeak waiting[MAX_WAITING_PEAKS];
  size_t waiting_count = 0;
  // a peak found: listed, or rescanned at once when the list is full
  const auto found_peak = [&](double from, float m, size_t peak_index) {
    if (waiting_count < MAX_WAITING_PEAKS) {
      waiting[waiting_count++] = {from, m, peak_index};
      return;
    }
    rescan_peak(s, from, stop, best, best_f);
    top_done = top_done || peak_index == top_index;
  };
  // the two points before this one
  float m_before = static_cast<float>(NO_VALUE), m_previous = static_cast<float>(NO_VALUE);
  double f = f_start, f_before = f_start, f_previous = f_start;
  // the sweep: f_start, every step, then stop
  for (;;) {
    const bool last = !(f < stop);
    if (last)
      f = stop;
    const float m = sweep_magnitude_squared(s, f);
    // a new highest point, not yet rescanned
    if (m > top)
      top = m, top_index = index, top_from = index > 0 ? f_previous : f, top_done = false;
    // the previous point is a peak if it rises, and the one after is not higher
    if (index > 0 && m_previous > m_before * RISE && m_previous >= m && m_previous >= WITHIN * top)
      found_peak(index > 1 ? f_before : f_previous, m_previous, index - 1);
    if (last) {
      // the last point is a peak if it rises
      if ((index == 0 || m > m_previous * RISE) && m >= WITHIN * top)
        found_peak(index > 0 ? f_previous : f, m, index);
      break;
    }
    // step on: this point becomes the previous one
    m_before = m_previous, m_previous = m, f_before = f_previous, f_previous = f;
    index++;
    f *= step;
  }
  // rescan the waiting peaks that are within 20 dB of the highest sweep point
  for (size_t i = 0; i < waiting_count; i++) {
    if (waiting[i].m >= WITHIN * top) {
      rescan_peak(s, waiting[i].from, stop, best, best_f);
      top_done = top_done || waiting[i].index == top_index;
    }
  }
  // the highest sweep point is always rescanned, even if it is a gentle top that does not rise
  if (!top_done)
    rescan_peak(s, top_from, stop, best, best_f);
  // the best rescan value, in dB
  return {ten_log10(best), best_f};
}

}  // namespace micro_dsp
