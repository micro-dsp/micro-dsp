// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// For the tests: the five words pack_biquad() writes for a format of 32 bit words (fraction_bits 0 to 31, big endian,
// a1 and a2 negated for negate_a), read back from its bytes. The tests measure the library's words through it.
#pragma once

#include <cstdint>

#include "micro_dsp.h"
#include "micro_dsp_formats.h"

namespace fixed_words {

struct Words {
  int32_t b0, b1, b2, a1, a2;
};

struct Result {
  Words coefficients;      // all 0 when ok is false
  bool ok;                 // pack_biquad()'s ok
  double numerator_scale;  // pack_biquad()'s numerator_scale
};

/// The format: 32 bit words with fraction_bits fraction bits, a1 and a2 negated for negate_a
inline micro_dsp::BiquadFormat format_of(uint8_t fraction_bits, bool negate_a, micro_dsp::Scale scale,
                                         micro_dsp::Overflow overflow) {
  using micro_dsp::Coefficient;
  const double a = negate_a ? -1.0 : 1.0;
  return micro_dsp::BiquadFormat{"test",
                                 "32 bit words",
                                 static_cast<uint8_t>(32 - fraction_bits),
                                 fraction_bits,
                                 scale,
                                 4,
                                 micro_dsp::Padding::PADDING_NONE,
                                 micro_dsp::Endian::ENDIAN_BIG,
                                 overflow,
                                 {1.0, 1.0, 1.0, a, a},
                                 {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2,
                                  Coefficient::COEFFICIENT_A1, Coefficient::COEFFICIENT_A2}};
}

/// The words of b packed in that format (fraction_bits above 31 is no 32 bit format: not ok)
inline Result pack(const micro_dsp::Biquad &b, uint8_t fraction_bits, bool negate_a = false,
                   micro_dsp::Scale scale = micro_dsp::Scale::SCALE_POWER_OF_TWO,
                   micro_dsp::Overflow overflow = micro_dsp::Overflow::OVERFLOW_SCALE_NUMERATOR,
                   micro_dsp::ASign form = micro_dsp::ASign::A_SIGN_STANDARD) {
  const Result fail{{0, 0, 0, 0, 0}, false, 1.0};
  if (fraction_bits > 31)
    return fail;
  uint8_t bytes[20];
  const micro_dsp::PackResult r =
      micro_dsp::pack_biquad(format_of(fraction_bits, negate_a, scale, overflow), b, form, bytes);
  if (!r.ok)
    return fail;
  int32_t w[5];
  for (int i = 0; i < 5; i++) {
    const uint8_t *p = bytes + 4 * i;
    w[i] = static_cast<int32_t>(uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | uint32_t{p[3]});
  }
  return {{w[0], w[1], w[2], w[3], w[4]}, true, r.numerator_scale};
}

}  // namespace fixed_words
