// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// A peak search written for the tests, in double precision throughout and sharing no code with the library: the
// reference for search_peak_gain_db(), whose sweep is in single precision. The same method: a sweep at steps_per_octave
// steps to an octave from f_start to f_stop (or Nyquist); every sweep point above the one before it and not below the
// one after it, within 20 dB of the highest point, and the highest point itself, refined by a golden-section search
// between its neighbours (12 steps); then each biquad's narrow pole frequency, refined one step
// either side. With along, every step runs on the highest level along the chain: at its input (1) or after any
// biquad. Used by test/peak_search.cpp.
#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

#include "micro_dsp.h"

namespace peak_reference {

struct Terms {
  double sum_squared, a, b;
};

// |N|^2 of one side (c0 + c1 z^-1 + c2 z^-2) at phi = sin^2(pi f / Fs), RBJ cookbook form
inline Terms terms_of(double c0, double c1, double c2) {
  const double sum = c0 + c1 + c2, c0_c2 = c0 * c2;
  return {sum * sum, 16.0 * c0_c2, 4.0 * (c0 * c1 + 4.0 * c0_c2 + c1 * c2)};
}

class Chain {
 public:
  Chain(const micro_dsp::Biquad *biquads, size_t count, double sample_rate, bool along)
      : sample_rate_(sample_rate), along_(along) {
    for (size_t i = 0; i < count; i++) {
      numerator_.push_back(terms_of(biquads[i].b0, biquads[i].b1, biquads[i].b2));
      denominator_.push_back(terms_of(1.0, biquads[i].a1, biquads[i].a2));
    }
  }
  double magnitude_squared(double f) const {
    const double sine = std::sin(3.14159265358979323846 * f / sample_rate_), phi = sine * sine;
    double product = 1.0, top = 1.0;
    for (size_t i = 0; i < numerator_.size(); i++) {
      const double n = numerator_[i].sum_squared + phi * (numerator_[i].a * phi - numerator_[i].b);
      const double d = denominator_[i].sum_squared + phi * (denominator_[i].a * phi - denominator_[i].b);
      const double ratio = n / d;
      product *= ratio > 1e-20 ? ratio : 1e-20;  // the floor of calculate_gain_db(): rounding at a zero
      top = product > top ? product : top;
    }
    return along_ ? top : product;
  }

 private:
  double sample_rate_;
  bool along_;
  std::vector<Terms> numerator_, denominator_;
};

struct Found {
  double m;  // |H|^2
  double f;
};

// one sweep peak at f refined: f itself, then a golden-section search between its neighbours lo and hi
inline void refine(const Chain &chain, double lo, double f, double hi, Found &best) {
  const double r = 0.61803398874989484820;
  const auto keep = [&best](double x, double m) {
    if (m > best.m)
      best = {m, x};
  };
  keep(f, chain.magnitude_squared(f));
  double x1 = hi - r * (hi - lo), x2 = lo + r * (hi - lo);
  double m1 = chain.magnitude_squared(x1), m2 = chain.magnitude_squared(x2);
  keep(x1, m1);
  keep(x2, m2);
  for (int i = 0; i < 12; i++) {
    if (m1 >= m2) {
      hi = x2, x2 = x1, m2 = m1, x1 = hi - r * (hi - lo), m1 = chain.magnitude_squared(x1);
      keep(x1, m1);
    } else {
      lo = x1, x1 = x2, m1 = m2, x2 = lo + r * (hi - lo), m2 = chain.magnitude_squared(x2);
      keep(x2, m2);
    }
  }
}

// the highest gain in dB and where; NaN for impossible inputs
struct Peak {
  double gain_db, frequency;
};

inline Peak double_peak_search(const micro_dsp::Biquad *biquads, size_t count, double sample_rate, double f_start,
                               double f_stop, unsigned steps_per_octave = 24, bool along = false) {
  const double stop = f_stop < 0.5 * sample_rate ? f_stop : 0.5 * sample_rate;
  if (!(sample_rate > 0.0) || !(f_start > 0.0) || !(f_start <= stop) || steps_per_octave == 0)
    return {std::nan(""), std::nan("")};
  const Chain chain(biquads, count, sample_rate, along);
  const double ln_step = 0.69314718055994530942 / steps_per_octave, step = std::exp(ln_step);
  std::vector<double> grid, m;
  for (double f = f_start; f < stop; f *= step)
    grid.push_back(f);
  grid.push_back(stop);
  for (double f : grid)
    m.push_back(chain.magnitude_squared(f));
  const size_t n = grid.size();
  size_t top = 0;
  for (size_t i = 1; i < n; i++)
    top = m[i] > m[top] ? i : top;
  Found best{-1.0, f_start};
  for (size_t i = 0; i < n; i++) {
    const bool rises = i == 0 || m[i] > m[i - 1] * 1.00001;
    const bool not_falling = i + 1 == n || m[i] >= m[i + 1];
    if (i == top || (rises && not_falling && m[i] >= 0.01 * m[top]))
      refine(chain, grid[i > 0 ? i - 1 : 0], grid[i], grid[i + 1 < n ? i + 1 : i], best);
  }
  // each biquad with narrow poles: where its denominator is smallest, refined one step either side when the gain
  // there is within 0.8 of the best so far
  for (size_t i = 0; i < count; i++) {
    const micro_dsp::Biquad &b = biquads[i];
    if (b.b0 == 1.0 && b.b1 == b.a1 && b.b2 == b.a2)
      continue;
    const Terms d = terms_of(1.0, b.a1, b.a2);
    if (!(d.a > 0.0))
      continue;  // no smallest value: a2 is 0 or below
    const double phi = d.b / (2.0 * d.a);
    if (!(phi > 0.0 && phi < 1.0) || !(d.sum_squared + phi * (d.a * phi - d.b) <= phi * phi * (1.0 - phi)))
      continue;
    const double f = std::asin(std::sqrt(phi)) * sample_rate / 3.14159265358979323846;
    if (f > f_start && f < stop && chain.magnitude_squared(f) >= 0.8 * best.m)
      refine(chain, std::fmax(f / step, f_start), f, std::fmin(f * step, stop), best);
  }
  return {10.0 * std::log10(best.m), best.f};
}

}  // namespace peak_reference
