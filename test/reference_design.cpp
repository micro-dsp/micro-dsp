// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The first, unoptimised version of design_formula_biquad() (named design() until 2026-10-31), written directly from
// the published formulas. It is kept as the reference the optimised src/micro_dsp.cpp is checked against
// (test/parity.cpp): both must give the same fixed point coefficients. The bass and treble shelves, 1st order low and
// high pass and the 2nd order all pass, then the Orfanidis peaking filter, the RBJ notch, all pass and band pass and the
// 1st order all pass were added later, written the same way (tan and atan used directly, no optimisation).
#include "reference_design.h"

#include <cmath>

namespace micro_dsp::reference {

static constexpr double PI = 3.14159265358979323846;

// w0 = 2 pi f0 / Fs
static double angular_frequency(double sample_rate, double frequency) { return 2.0 * PI * frequency / sample_rate; }

static double db_to_linear(double gain_db) { return std::pow(10.0, gain_db / 20.0); }

// Second order peak filter built from an all pass section, from U. Zolzer (ed.), "DAFX: Digital Audio Effects",
// section 2.3.2 "Peak Filters" (same section number in the 2002 and 2011 editions):
//   H(z) = 1 + (V0 - 1) / 2 * (1 - A(z)),  A(z) = (-a + d (1 - a) z^-1 + z^-2) / (1 + d (1 - a) z^-1 - a z^-2)
//   d = -cos(w0), boost: a = (t - 1) / (t + 1), cut: a = (t - V0) / (t + V0)
// Zolzer has t = tan(pi fb / Fs) with the bandwidth fb = f0 / Q. The manufacturer's tuning software uses t = pi fb / Fs
// without the tan, so that is used here to give the same coefficients.
static Biquad equalizer(double sample_rate, double frequency, double gain_db, double q) {
  const double v0 = db_to_linear(gain_db);
  const double w0 = angular_frequency(sample_rate, frequency);
  const double t = w0 / (2.0 * q);
  const double a = gain_db < 0.0 ? (t - v0) / (t + v0) : (t - 1.0) / (t + 1.0);
  const double h = (v0 - 1.0) * 0.5;
  const double d1 = -std::cos(w0) * (1.0 - a);  // d (1 - a)
  return {1.0 + h * (1.0 + a), d1, -a - h * (1.0 + a), d1, -a};
}

// Analog-matched peak: S. J. Orfanidis, "Digital Parametric Equalizer Design with Prescribed Nyquist-Frequency Gain", JAES
// 45(6), 1997, Appendix B (peq.m) with G0 = 1, for the RBJ analog peak H(s) = (s^2 + s A / Q + 1) / (s^2 + s / (A Q) + 1),
// A = 10^(dB / 40), G = A^2. The bandwidth gain is GB = sqrt(G1 G) (his section 5), G1 the analog peak's gain at Nyquist.
// The band edges Dw at that level follow from H; a cut is the inverse of the boost (his eq. 39).
static Biquad peaking_analog_matched(double sample_rate, double frequency, double gain_db, double q) {
  if (gain_db == 0.0)
    return FLAT_BIQUAD;
  const double a = std::pow(10.0, std::fabs(gain_db) / 40.0);
  const double g = a * a, w0 = angular_frequency(sample_rate, frequency);
  const double x = (PI / w0) * (PI / w0);
  const double g1 = std::sqrt(((1.0 - x) * (1.0 - x) + x * a * a / (q * q)) /
                              ((1.0 - x) * (1.0 - x) + x / (a * a * q * q)));
  const double gb = std::sqrt(g1 * g);
  const double dw = w0 * std::sqrt((a * a / (q * q) - gb * gb / (a * a * q * q)) / (gb * gb - 1.0));
  const double f = std::fabs(g * g - gb * gb), g00 = std::fabs(g * g - 1.0), f00 = std::fabs(gb * gb - 1.0);
  const double g01 = std::fabs(g * g - g1), g11 = std::fabs(g * g - g1 * g1);
  const double f01 = std::fabs(gb * gb - g1), f11 = std::fabs(gb * gb - g1 * g1);
  const double w2 = std::sqrt(g11 / g00) * std::tan(w0 / 2.0) * std::tan(w0 / 2.0);
  const double dww = (1.0 + std::sqrt(f00 / f11) * w2) * std::tan(dw / 2.0);
  const double c = f11 * dww * dww - 2.0 * w2 * (f01 - std::sqrt(f00 * f11));
  const double d = 2.0 * w2 * (g01 - std::sqrt(g00 * g11));
  const double aa = std::sqrt((c + d) / f), bb = std::sqrt((g * g * c + gb * gb * d) / f);
  const double n = 1.0 + w2 + aa;
  const double b0 = (g1 + w2 + bb) / n, b1 = -2.0 * (g1 - w2) / n, b2 = (g1 + w2 - bb) / n;
  const double a1 = -2.0 * (1.0 - w2) / n, a2 = (1.0 + w2 - aa) / n;
  if (gain_db > 0.0)
    return {b0, b1, b2, a1, a2};
  return {1.0 / b0, a1 / b0, a2 / b0, b1 / b0, b2 / b0};
}

// RBJ cookbook peakingEQ (R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter coefficients")
static Biquad peaking(double sample_rate, double frequency, double gain_db, double q) {
  const double big_a = std::pow(10.0, gain_db / 40.0);
  const double w0 = angular_frequency(sample_rate, frequency);
  const double alpha = std::sin(w0) / (2.0 * q);
  const double cos_w0 = std::cos(w0);
  const double a0 = 1.0 + alpha / big_a;
  return {(1.0 + alpha * big_a) / a0, -2.0 * cos_w0 / a0, (1.0 - alpha * big_a) / a0, -2.0 * cos_w0 / a0,
          (1.0 - alpha / big_a) / a0};
}

// RBJ cookbook lowShelf and highShelf; the high shelf is the low shelf with cos(w0) and the signs of b1 and a1
// negated
static Biquad shelf(bool high, double sample_rate, double frequency, double gain_db, double q) {
  const double big_a = std::pow(10.0, gain_db / 40.0);
  const double w0 = angular_frequency(sample_rate, frequency);
  const double sign = high ? -1.0 : 1.0;
  const double c = sign * std::cos(w0);
  const double s = 2.0 * std::sqrt(big_a) * std::sin(w0) / (2.0 * q);  // 2 sqrt(A) alpha
  const double a0 = (big_a + 1.0) + (big_a - 1.0) * c + s;
  return {big_a * ((big_a + 1.0) - (big_a - 1.0) * c + s) / a0,
          sign * 2.0 * big_a * ((big_a - 1.0) - (big_a + 1.0) * c) / a0,
          big_a * ((big_a + 1.0) - (big_a - 1.0) * c - s) / a0, sign * -2.0 * ((big_a - 1.0) + (big_a + 1.0) * c) / a0,
          ((big_a + 1.0) + (big_a - 1.0) * c - s) / a0};
}

// RBJ cookbook LPF and HPF, with the gain applied to b0, b1, b2
static Biquad pass(bool high, double sample_rate, double frequency, double gain_db, double q) {
  const double gain = db_to_linear(gain_db);
  const double w0 = angular_frequency(sample_rate, frequency);
  const double alpha = std::sin(w0) / (2.0 * q);
  const double cos_w0 = std::cos(w0);
  const double a0 = 1.0 + alpha;
  const double b0 = (high ? 1.0 + cos_w0 : 1.0 - cos_w0) * 0.5 * gain / a0;
  return {b0, high ? -2.0 * b0 : 2.0 * b0, b0, -2.0 * cos_w0 / a0, (1.0 - alpha) / a0};
}

// Second order notch and band pass, from S. K. Mitra, "Digital Signal Processing: A Computer-Based Approach",
// 2nd edition, section 4.5 "Simple Digital Filters":
//   band pass: (1 - k) / 2 * (1 - z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
//   notch:     (1 + k) / 2 * (1 - 2 b z^-1 + z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
//   k = (1 - t) / (1 + t), t = tan(pi BW / Fs), bandwidth BW = f0 / Q
// The notch uses b = cos(w0). The band pass places w0 midway between the band edges w1, w2 = w0 -+ pi BW / Fs, as the
// manufacturer's tuning software does, with b = cos((w2 + w1) / 2) / cos((w2 - w1) / 2) = cos(w0) / cos(pi BW / Fs),
// the lowpass to bandpass relation of A. G. Constantinides, "Spectral transformations for digital filters", Proc. IEE,
// vol. 117, 1970, pp. 1585-1590. 1 / cos(x) = sqrt(1 + tan(x)^2).
// The 2nd order all pass (Mitra section 4.6) the notch is built from, A(z) = 2 notch - 1:
//   A(z) = (k - b (1 + k) z^-1 + z^-2) / (1 - b (1 + k) z^-1 + k z^-2),  b = cos(w0)
static Biquad bandwidth_filter(FilterFormula type, double sample_rate, double frequency, double q) {
  const double w0 = angular_frequency(sample_rate, frequency);
  const double t = std::tan(w0 / (2.0 * q));
  const double inverse_1_plus_t = 1.0 / (1.0 + t);
  const double cos_w0 = std::cos(w0);
  const double k = (1.0 - t) * inverse_1_plus_t;
  if (type == FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER) {
    const double b1 = -cos_w0 * (1.0 + k);
    return {k, b1, 1.0, b1, k};
  }
  if (type == FilterFormula::FILTER_FORMULA_NOTCH) {
    const double b1 = -2.0 * cos_w0 * inverse_1_plus_t;  // -2 b (1 + k) / 2
    return {inverse_1_plus_t, b1, inverse_1_plus_t, b1, k};
  }
  const double b0 = t * inverse_1_plus_t;
  return {b0, 0.0, -b0, -2.0 * cos_w0 * std::sqrt(1.0 + t * t) * inverse_1_plus_t, k};
}

// 2nd order Chebyshev type I. Analog prototype with ripple r dB, u = 10^(r / 20), epsilon = sqrt(u^2 - 1):
//   H(s) = c / (s^2 + p s + b)  (s in units of the ripple band edge)
//   b = u / (2 epsilon)  pole product, p = sqrt(2 b - 1)  pole sum, c = b / u (DC gain 1 / u, the ripple peaks at the gain)
// The bilinear transform with T = tan(pi f / Fs) maps the band edge to f:
//   low pass:  D = 1 + p T + b T^2, b0 = c T^2 / D, a1 = (2 b T^2 - 2) / D, a2 = (1 - p T + b T^2) / D
//   high pass: D = b + p T + T^2,   b0 = c / D,     a1 = (2 T^2 - 2 b) / D, a2 = (b - p T + T^2) / D
// b1 = +/-2 b0 and b2 = b0. The gain scales b0, b1, b2.
static Biquad chebyshev(bool high, double sample_rate, double frequency, double gain_db, double ripple_db) {
  if (!(ripple_db > 0.0))  // the ripple must be above 0
    return FLAT_BIQUAD;
  const double u = std::pow(10.0, ripple_db / 20.0);
  const double epsilon = std::sqrt((u - 1.0) * (u + 1.0));
  const double b = u / (2.0 * epsilon);
  const double c = 1.0 / (2.0 * epsilon);
  const double p = std::sqrt(2.0 * b - 1.0);
  const double t = std::tan(angular_frequency(sample_rate, frequency) * 0.5);
  const double t2 = t * t;
  const double pt = p * t;
  const double gain = db_to_linear(gain_db);
  if (high) {
    const double d = b + pt + t2;
    const double b0 = c * gain / d;
    return {b0, -2.0 * b0, b0, (2.0 * t2 - 2.0 * b) / d, (b - pt + t2) / d};
  }
  const double d = 1.0 + pt + b * t2;
  const double b0 = c * t2 * gain / d;
  return {b0, 2.0 * b0, b0, (2.0 * b * t2 - 2.0) / d, (1.0 - pt + b * t2) / d};
}

// 1st order low and high pass, from S. K. Mitra, "Digital Signal Processing: A Computer-Based Approach", 2nd
// edition, section 4.5 "Simple Digital Filters": low pass (1 - a) / 2 * (1 + z^-1) / (1 - a z^-1), high pass
// (1 + a) / 2 * (1 - z^-1) / (1 - a z^-1), a = (1 - sin(wc)) / cos(wc) = (1 - t) / (1 + t) with t = tan(wc / 2)
// (the tan form has no division by cos(wc), which is 0 at Fs / 4). The gain scales b0 and b1.
static Biquad first_order(bool high, double sample_rate, double frequency, double gain_db) {
  const double t = std::tan(angular_frequency(sample_rate, frequency) * 0.5);
  const double a = (1.0 - t) / (1.0 + t);
  const double b0 = (high ? (1.0 + a) / 2.0 : (1.0 - a) / 2.0) * db_to_linear(gain_db);
  return {b0, high ? -b0 : b0, 0.0, -a, 0.0};
}

// 1st order all pass: low pass minus high pass of the pair above, A(z) = (-a + z^-1) / (1 - a z^-1)
static Biquad all_pass_first_order(double sample_rate, double frequency) {
  const double t = std::tan(angular_frequency(sample_rate, frequency) * 0.5);
  const double a = (1.0 - t) / (1.0 + t);
  return {-a, 1.0, 0.0, -a, 0.0};
}

// RBJ cookbook notch, APF and BPF (constant 0 dB peak gain), alpha = sin(w0) / (2 Q), a0 = 1 + alpha:
//   notch: b0 = 1, b1 = -2 cos(w0), b2 = 1;  APF: b0 = 1 - alpha, b1 = -2 cos(w0), b2 = 1 + alpha;
//   BPF: b0 = alpha, b1 = 0, b2 = -alpha;  all: a1 = -2 cos(w0), a2 = 1 - alpha; every coefficient divided by a0
static Biquad rbj_bandwidth_filter(FilterFormula type, double sample_rate, double frequency, double q) {
  const double w0 = angular_frequency(sample_rate, frequency);
  const double alpha = std::sin(w0) / (2.0 * q);
  const double a0 = 1.0 + alpha;
  const double a1 = -2.0 * std::cos(w0) / a0;
  const double a2 = (1.0 - alpha) / a0;
  if (type == FilterFormula::FILTER_FORMULA_NOTCH_RBJ)
    return {1.0 / a0, a1, 1.0 / a0, a1, a2};
  if (type == FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ)
    return {(1.0 - alpha) / a0, a1, (1.0 + alpha) / a0, a1, a2};
  return {alpha / a0, 0.0, -alpha / a0, a1, a2};
}

// Peaking filter with Q measured 3 dB back from the peak: S. J. Orfanidis, "Introduction to Signal Processing",
// section 11.4, G0 = 1, bandwidth Dw = w0 / Q at the level GB = G 10^(-+3/20) above 3 dB, else GB^2 = (1 + G^2) / 2:
//   beta = tan(Dw / 2) sqrt((GB^2 - 1) / (G^2 - GB^2)) (1 when that is 0 / 0, at 0 dB)
//   b0 = (1 + G beta) / (1 + beta), b1 = a1 = -2 cos(w0) / (1 + beta), b2 = (1 - G beta) / (1 + beta),
//   a2 = (1 - beta) / (1 + beta)
static Biquad peaking_3db_from_peak(double sample_rate, double frequency, double gain_db, double q) {
  const double w0 = angular_frequency(sample_rate, frequency);
  const double g = db_to_linear(gain_db);
  const double gb =
      std::fabs(gain_db) > 3.0 ? db_to_linear(gain_db - std::copysign(3.0, gain_db)) : std::sqrt((1.0 + g * g) / 2.0);
  const double num = gb * gb - 1.0;
  const double den = g * g - gb * gb;
  const double beta = std::tan(w0 / (2.0 * q)) * (num * den > 0.0 ? std::sqrt(num / den) : 1.0);
  const double a0 = 1.0 + beta;
  const double a1 = -2.0 * std::cos(w0) / a0;
  return {(1.0 + g * beta) / a0, a1, (1.0 - g * beta) / a0, a1, (1.0 - beta) / a0};
}

// Bass and treble shelf: the RBJ lowShelf / highShelf with Q = 1 / sqrt(2), with the frequency moved so that it names
// the half gain point up to +-6 dB and the point 3 dB short of the full gain beyond (derivation in
// src/micro_dsp.cpp): the shelf frequency f' has tan(pi f' / Fs) = r tan(pi f / Fs), r = (V - 2 / V)^(1/4) for
// the bass shelf and 1 / r for the treble shelf, V = 10^(|gain| / 20)
static Biquad bass_treble_shelf(bool treble, double sample_rate, double frequency, double gain_db) {
  if (gain_db == 0.0)
    return FLAT_BIQUAD;
  double shelf_frequency = frequency;
  if (std::fabs(gain_db) > 6.0) {
    const double v = db_to_linear(std::fabs(gain_db));
    const double r = std::pow(v - 2.0 / v, 0.25);
    shelf_frequency = sample_rate / PI * std::atan((treble ? 1.0 / r : r) * std::tan(PI * frequency / sample_rate));
  }
  return shelf(treble, sample_rate, shelf_frequency, gain_db, 1.0 / std::sqrt(2.0));
}

Biquad design_formula_biquad(double sample_rate, FilterFormula type, double frequency, double gain_db, double q,
                             double ripple_db) {
  if (!(sample_rate > 0.0) || !std::isfinite(sample_rate) || !(frequency > 0.0) || !(frequency < sample_rate * 0.5))
    return FLAT_BIQUAD;
  if (!std::isfinite(gain_db) || !std::isfinite(ripple_db))
    return FLAT_BIQUAD;
  const bool uses_q =
      type != FilterFormula::FILTER_FORMULA_ALL_PASS && type != FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV &&
      type != FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV && type != FilterFormula::FILTER_FORMULA_BASS_SHELF &&
      type != FilterFormula::FILTER_FORMULA_TREBLE_SHELF &&
      type != FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER &&
      type != FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER &&
      type != FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER;
  if (uses_q && (!(q > 0.0) || !std::isfinite(q)))
    return FLAT_BIQUAD;
  // a half bandwidth of pi / 2 or more has no usable tan (see src/micro_dsp.cpp): impossible input
  const bool tan_bandwidth =
      type == FilterFormula::FILTER_FORMULA_NOTCH || type == FilterFormula::FILTER_FORMULA_BAND_PASS ||
      type == FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER ||
      type == FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK;
  const double w0 = angular_frequency(sample_rate, frequency);
  if (tan_bandwidth && !(w0 / (2.0 * q) < PI / 2.0))
    return FLAT_BIQUAD;
  // the centred band pass: both band edges between 0 and Nyquist
  if (type == FilterFormula::FILTER_FORMULA_BAND_PASS && !(w0 / (2.0 * q) < w0 && w0 + w0 / (2.0 * q) < PI))
    return FLAT_BIQUAD;
  switch (type) {
    case FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK:
      return peaking_3db_from_peak(sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED:
      return peaking_analog_matched(sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_NOTCH_RBJ:
    case FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ:
    case FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ:
      return rbj_bandwidth_filter(type, sample_rate, frequency, q);
    case FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER:
      return all_pass_first_order(sample_rate, frequency);
    case FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER:
      return first_order(false, sample_rate, frequency, gain_db);
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER:
      return first_order(true, sample_rate, frequency, gain_db);
    case FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER:
      return bandwidth_filter(FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, sample_rate, frequency, q);
    case FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV:
      return chebyshev(false, sample_rate, frequency, gain_db, ripple_db);
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV:
      return chebyshev(true, sample_rate, frequency, gain_db, ripple_db);
    case FilterFormula::FILTER_FORMULA_BASS_SHELF:
      return bass_treble_shelf(false, sample_rate, frequency, gain_db);
    case FilterFormula::FILTER_FORMULA_TREBLE_SHELF:
      return bass_treble_shelf(true, sample_rate, frequency, gain_db);
    case FilterFormula::FILTER_FORMULA_EQUALIZER:
      return equalizer(sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_PEAKING:
      return peaking(sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_LOW_SHELF:
      return shelf(false, sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_HIGH_SHELF:
      return shelf(true, sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_LOW_PASS:
      return pass(false, sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_HIGH_PASS:
      return pass(true, sample_rate, frequency, gain_db, q);
    case FilterFormula::FILTER_FORMULA_NOTCH:
      return bandwidth_filter(FilterFormula::FILTER_FORMULA_NOTCH, sample_rate, frequency, q);
    case FilterFormula::FILTER_FORMULA_BAND_PASS:
      return bandwidth_filter(FilterFormula::FILTER_FORMULA_BAND_PASS, sample_rate, frequency, q);
    case FilterFormula::FILTER_FORMULA_ALL_PASS:
    default:
      return FLAT_BIQUAD;
  }
}

int32_t to_fixed_biquad(double value, uint8_t fraction_bits, Scale scale) {
  // FULL_SCALE maps the largest value just under 2^(31 - fraction_bits) onto INT32_MAX
  const double scaled = scale == Scale::SCALE_POWER_OF_TWO ? std::ldexp(value, fraction_bits)
                                                           : value * std::ldexp(2147483647.0, fraction_bits - 31);
  if (!(scaled < 2147483647.0))
    return scaled != scaled ? 0 : INT32_MAX;  // NaN gives 0
  if (!(scaled > -2147483648.0))
    return INT32_MIN;
  return static_cast<int32_t>(std::round(scaled));
}

FixedCoefficients to_fixed_biquad(const Biquad &biquad, uint8_t fraction_bits, bool negate_a, Scale scale) {
  // If b0, b1 or b2 does not fit, all three are scaled down together so the largest is INT32_MAX
  const double unit = scale == Scale::SCALE_POWER_OF_TWO ? std::ldexp(1.0, fraction_bits)
                                                         : std::ldexp(2147483647.0, fraction_bits - 31);
  const double largest = std::fmax(std::fabs(biquad.b0), std::fmax(std::fabs(biquad.b1), std::fabs(biquad.b2))) * unit;
  const double fit = largest > 2147483647.0 ? 2147483647.0 / largest : 1.0;
  const double sign = negate_a ? -1.0 : 1.0;
  return {reference::to_fixed_biquad(biquad.b0 * fit, fraction_bits, scale),
          reference::to_fixed_biquad(biquad.b1 * fit, fraction_bits, scale),
          reference::to_fixed_biquad(biquad.b2 * fit, fraction_bits, scale),
          reference::to_fixed_biquad(sign * biquad.a1, fraction_bits, scale),
          reference::to_fixed_biquad(sign * biquad.a2, fraction_bits, scale)};
}

// The double precision Linkwitz transform: the bilinear transform prewarped at fc = (f0 + fp) / 2, in
// x = (f / fc) tan(pi fc / Fs); each side x^2 + x / q + 1, 2 (x^2 - 1), x^2 - x / q + 1, over the denominator's first
Biquad linkwitz_transform(double f0, double q0, double fp, double qp, double sample_rate) {
  const double nyquist = 0.5 * sample_rate;
  if (!(f0 > 0.0 && f0 < nyquist && fp > 0.0 && fp < nyquist && q0 > 0.0 && qp > 0.0) || !std::isfinite(sample_rate) ||
      !std::isfinite(q0) || !std::isfinite(qp))
    return FLAT_BIQUAD;
  const double fc = 0.5 * (f0 + fp);
  const double t = std::tan(PI * fc / sample_rate);
  const auto side = [](double x, double q, double out[3]) {
    out[0] = x * x + x / q + 1.0;
    out[1] = 2.0 * (x * x - 1.0);
    out[2] = x * x - x / q + 1.0;
  };
  double num[3], den[3];
  side(f0 / fc * t, q0, num);
  side(fp / fc * t, qp, den);
  return {num[0] / den[0], num[1] / den[0], num[2] / den[0], den[1] / den[0], den[2] / den[0]};
}

}  // namespace micro_dsp::reference
