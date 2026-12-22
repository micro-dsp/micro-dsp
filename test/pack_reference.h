// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// pack_biquad() written plainly, in double precision throughout with std::round (half away from zero), sharing no
// code with the library: the reference test/pack_reference.cpp checks the library against. reference_float() is the same in single precision, to
// measure what packing in float would gain and cost.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include "micro_dsp_formats.h"

namespace pack_reference {

using micro_dsp::ASign;
using micro_dsp::Biquad;
using micro_dsp::BiquadFormat;
using micro_dsp::Coefficient;
using micro_dsp::PackResult;

inline double coefficient(const Biquad &b, Coefficient c) {
  switch (c) {
    case Coefficient::COEFFICIENT_B0:
      return b.b0;
    case Coefficient::COEFFICIENT_B1:
      return b.b1;
    case Coefficient::COEFFICIENT_B2:
      return b.b2;
    case Coefficient::COEFFICIENT_A1:
      return b.a1;
    default:
      return b.a2;
  }
}

inline bool numerator(Coefficient c) {
  return c == Coefficient::COEFFICIENT_B0 || c == Coefficient::COEFFICIENT_B1 || c == Coefficient::COEFFICIENT_B2;
}

// the format's largest integer and value of 1.0
template<typename T = double> inline T largest_of(const BiquadFormat &f) {
  return std::ldexp(T(1), f.integer_bits + f.fraction_bits - 1) - T(1);
}
template<typename T = double> inline T unit_of(const BiquadFormat &f) {
  return f.scale == micro_dsp::Scale::SCALE_POWER_OF_TWO ? std::ldexp(T(1), f.fraction_bits)
                                                         : largest_of<T>(f) / std::ldexp(T(1), f.integer_bits - 1);
}

// every step in T, rounding with std::round (half away from zero); the coefficients are converted to T first
template<typename T>
inline PackResult reference_in(const BiquadFormat &f, const Biquad &b, uint8_t *out, ASign form,
                               bool check_stability = true) {
  const PackResult fail{1.0, 0, false};
  const T largest = largest_of<T>(f), unit = unit_of<T>(f);
  T stored[5], largest_numerator = T(0);
  for (int i = 0; i < 5; i++) {
    const Coefficient c = f.write_order[i];
    stored[i] = static_cast<T>(coefficient(b, c)) * static_cast<T>(coefficient(f.multiply_by, c));
    if (form == ASign::A_SIGN_NEGATED && !numerator(c))
      stored[i] = -stored[i];
    if (numerator(c) && std::fabs(stored[i]) > largest_numerator)
      largest_numerator = std::fabs(stored[i]);
  }
  largest_numerator *= unit;
  const bool scaled_down = f.overflow == micro_dsp::Overflow::OVERFLOW_SCALE_NUMERATOR && largest_numerator > largest;
  const T fit = scaled_down ? largest / largest_numerator : T(1);
  int32_t words[5];
  T a1 = T(0), a2 = T(0);
  for (int i = 0; i < 5; i++) {
    const Coefficient c = f.write_order[i];
    const T scaled = (scaled_down && numerator(c) ? stored[i] * fit : stored[i]) * unit;
    if (!(scaled < largest + T(0.5) && scaled > -largest - T(1.5)))
      return fail;
    words[i] = static_cast<int32_t>(std::round(scaled));
    if (c == Coefficient::COEFFICIENT_A1)
      a1 = static_cast<T>(words[i]) / static_cast<T>(f.multiply_by.a1);
    if (c == Coefficient::COEFFICIENT_A2)
      a2 = static_cast<T>(words[i]) / static_cast<T>(f.multiply_by.a2);
  }
  if (check_stability && !(std::fabs(a2) < unit && std::fabs(a1) < unit + a2))
    return fail;
  const unsigned value_bytes = (f.integer_bits + f.fraction_bits + 7) / 8, length = f.coefficient_length_bytes;
  const unsigned first = f.padding == micro_dsp::Padding::PADDING_BEFORE ? length - value_bytes : 0;
  for (int i = 0; i < 5; i++) {
    uint8_t *p = out + i * length;
    std::memset(p, 0, length);
    for (unsigned j = 0; j < value_bytes; j++) {
      const uint8_t byte = static_cast<uint8_t>(static_cast<uint32_t>(words[i]) >> (8 * (value_bytes - 1 - j)));
      p[f.endian == micro_dsp::Endian::ENDIAN_BIG ? first + j : first + value_bytes - 1 - j] = byte;
    }
  }
  return {static_cast<double>(fit), static_cast<uint8_t>(5 * length), true};
}

// the reference: every step in double precision, each word rounded on its own (the plain rounding)
inline PackResult reference(const BiquadFormat &f, const Biquad &b, uint8_t *out, ASign form = ASign::A_SIGN_STANDARD) {
  return reference_in<double>(f, b, out, form);
}

// |x| is 2^k for some whole k
inline bool power_of_two(double x) {
  int exponent;
  return x != 0.0 && std::isfinite(x) && std::frexp(x, &exponent) == (x < 0.0 ? -0.5 : 0.5);
}

// The reference for the library since P4 (docs/FILTERS.md#fixed-point, "rounding that keeps the sums"): as
// reference(), then b1 and a1 taken from the rounded sums b0 + b1 + b2 and 1 + a1 + a2 (scaled as the words are), so
// each sum is within half a step of the exact value. For a side whose factors are the same power of two, as the
// library does; a side with other factors keeps its words
inline PackResult reference_keep_sums(const BiquadFormat &f, const Biquad &b, uint8_t *out,
                                      ASign form = ASign::A_SIGN_STANDARD) {
  // the words rounded on their own, the stability of the filter judged after the sums are kept (a per-word a1 can be
  // unstable where the derived one is not)
  uint8_t plain[micro_dsp::MAX_PACKED_BIQUAD_BYTES];
  const PackResult r = reference_in<double>(f, b, plain, form, false);
  if (!r.ok)
    return r;
  const double largest = largest_of<double>(f), unit = unit_of<double>(f);
  const unsigned value_bytes = (f.integer_bits + f.fraction_bits + 7) / 8, length = f.coefficient_length_bytes;
  const unsigned first = f.padding == micro_dsp::Padding::PADDING_BEFORE ? length - value_bytes : 0;
  // the words back from the bytes, by write position
  int64_t words[5];
  for (int i = 0; i < 5; i++) {
    uint32_t w = 0;
    for (unsigned j = 0; j < value_bytes; j++)
      w = (w << 8) |
          plain[i * length + (f.endian == micro_dsp::Endian::ENDIAN_BIG ? first + j : first + value_bytes - 1 - j)];
    const unsigned bits = 8 * value_bytes;
    int64_t s = w;
    if (bits < 64 && ((w >> (bits - 1)) & 1u))
      s -= int64_t{1} << bits;
    words[i] = s;
  }
  int at[5] = {};  // write position by Coefficient value
  for (int i = 0; i < 5; i++)
    at[static_cast<int>(f.write_order[i])] = i;
  const double fb = coefficient(f.multiply_by, Coefficient::COEFFICIENT_B0),
               fa = coefficient(f.multiply_by, Coefficient::COEFFICIENT_A1);
  // the library keeps the sums for a format whose five factors are the same power of two, one sign per side
  const bool b_same = power_of_two(fb) && coefficient(f.multiply_by, Coefficient::COEFFICIENT_B1) == fb &&
                      coefficient(f.multiply_by, Coefficient::COEFFICIENT_B2) == fb && std::fabs(fa) == std::fabs(fb);
  const bool a_same = b_same && coefficient(f.multiply_by, Coefficient::COEFFICIENT_A2) == fa;
  const double a_sum = (form == ASign::A_SIGN_NEGATED ? -1.0 : 1.0) * (b.a1 + b.a2);  // standard form
  const double b_sum = (b.b0 + b.b1 + b.b2) * r.numerator_scale;
  // a derived word that would not fit keeps the word rounded on its own, as the library does
  const auto derive = [&](double scaled, int position, int64_t others) {
    if (!(scaled < largest + 0.5 && scaled > -largest - 1.5))
      return;
    const int64_t word = static_cast<int64_t>(std::round(scaled)) - others;
    if (word <= static_cast<int64_t>(largest) && word >= -static_cast<int64_t>(largest) - 1)
      words[position] = word;
  };
  if (a_same)
    derive(a_sum * fa * unit, at[3], words[at[4]]);
  const double denominator = 1.0 + a_sum;
  if (b_same && a_same && denominator > 0.0) {
    const double written = fb * unit + fb / fa * static_cast<double>(words[at[3]] + words[at[4]]);
    derive(b_sum / denominator * written, at[1], words[at[0]] + words[at[2]]);
  } else if (b_same) {
    derive(b_sum * fb * unit, at[1], words[at[0]] + words[at[2]]);
  }
  // stable, on the words (as the library checks after its rounding)
  double a1 = 0.0, a2 = 0.0;
  for (int i = 0; i < 5; i++) {
    if (f.write_order[i] == Coefficient::COEFFICIENT_A1)
      a1 = static_cast<double>(words[i]) / f.multiply_by.a1;
    if (f.write_order[i] == Coefficient::COEFFICIENT_A2)
      a2 = static_cast<double>(words[i]) / f.multiply_by.a2;
  }
  if (!(std::fabs(a2) < unit && std::fabs(a1) < unit + a2))
    return {1.0, 0, false};
  for (int i = 0; i < 5; i++) {
    uint8_t *p = out + i * length;
    std::memset(p, 0, length);
    for (unsigned j = 0; j < value_bytes; j++) {
      const uint8_t byte = static_cast<uint8_t>(static_cast<uint32_t>(words[i]) >> (8 * (value_bytes - 1 - j)));
      p[f.endian == micro_dsp::Endian::ENDIAN_BIG ? first + j : first + value_bytes - 1 - j] = byte;
    }
  }
  return r;
}

// the same in single precision
inline PackResult reference_float(const BiquadFormat &f, const Biquad &b, uint8_t *out,
                                  ASign form = ASign::A_SIGN_STANDARD) {
  return reference_in<float>(f, b, out, form);
}

}  // namespace pack_reference
