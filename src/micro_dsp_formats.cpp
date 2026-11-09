// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The DSP layer (include/micro_dsp_formats.h)
// A separate file, so a caller that uses only design_formula_biquad() and to_fixed_biquad() links none of it
#include "micro_dsp_formats.h"

#include <cmath>
#include <cstdint>

#include "fixed_point.h"

namespace micro_dsp {

using internal::fits;
using internal::Rounded;
using internal::round_bits;

// The plain a1 or a2 (x unit) from the integer stored at a write position, the factor undone, as an exact integer: for
// a factor of 1, -1, 0.5 or -0.5 (a power of two that undoes to a doubling at most); false for any other factor
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static bool undo_factor_exact(const FormatConstants &k, unsigned position, int32_t word, int64_t &plain) {
  const int power = k.factor_power[position];
  if (!((k.power_mask >> position) & 1) || power < -1 || power > 0)
    return false;
  const int64_t value = power == 0 ? word : 2 * static_cast<int64_t>(word);
  plain = ((k.negative_mask >> position) & 1) ? -value : value;
  return true;
}

// The coefficient c of b, inlined: internal::coefficient_of() is a call when optimizing for size
MICRO_DSP_ALWAYS_INLINE double coefficient(const Biquad &b, Coefficient c) {
  switch (c) {
    case Coefficient::COEFF_B0:
      return b.b0;
    case Coefficient::COEFF_B1:
      return b.b1;
    case Coefficient::COEFF_B2:
      return b.b2;
    case Coefficient::COEFF_A1:
      return b.a1;
    default:
      return b.a2;
  }
}

// The format's constants come from its constructor. A factor that is a power of two and a POWER_OF_TWO unit are
// added to the exponent, not multiplied, so the TAS58xx format needs one software multiplication per coefficient (its
// unit) and a power of two format none
PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, uint8_t *out, ASign form) {
  const FormatConstants &k = format.constants;
  const PackResult fail{false, 1.0, 0};
  if (out == nullptr || !k.valid)
    return fail;
  const unsigned length = format.coefficient_length_bytes;
  const uint64_t largest = static_cast<uint64_t>(k.largest);

  // each coefficient scaled to the format and rounded; a numerator above the largest integer, with SCALE_NUMERATOR,
  // is left for the scaling below
  int32_t words[5];
  bool too_large = false;
  for (int i = 0; i < 5; i++) {
    const bool is_numerator = (k.numerator_mask >> i) & 1;
    double value = coefficient(biquad, format.write_order[i]);
    if ((k.power_mask >> i) & 1) {
      if ((k.negative_mask >> i) & 1)
        value = -value;
    } else {
      value *= internal::coefficient_of(format.multiply_by, format.write_order[i]);
    }
    if (form == ASign::NEGATED && !is_numerator)
      value = -value;  // the input's a1, a2 are already negated
    if (k.full_scale)
      value *= k.unit;
    const Rounded r = round_bits(value, k.factor_power[i] + k.unit_power);
    if (is_numerator && format.overflow == Overflow::SCALE_NUMERATOR &&
        (r.whole > largest || (r.whole == largest && r.fraction))) {
      too_large = true;
      continue;
    }
    if (!fits(r, k.largest, words[i]))
      return fail;
  }

  // SCALE_NUMERATOR: if a stored b0, b1 or b2 does not fit, all three are scaled down together so the largest is the
  // largest integer (to_fixed_biquad() does the same for the plain form)
  double fit = 1.0;
  if (too_large) {
    double stored[5] = {};
    double largest_numerator = 0.0;
    for (int i = 0; i < 5; i++) {
      if (!((k.numerator_mask >> i) & 1))
        continue;
      // the numerator times its factor (exact for a power of two, so the same as the sign change or exponent above)
      const Coefficient c = format.write_order[i];
      stored[i] = internal::coefficient_of(biquad, c) * internal::coefficient_of(format.multiply_by, c);
      if (std::fabs(stored[i]) > largest_numerator)
        largest_numerator = std::fabs(stored[i]);
    }
    largest_numerator *= k.unit;
    const bool scaled_down = largest_numerator > k.largest_integer;
    if (scaled_down)
      fit = k.largest_integer / largest_numerator;
    for (int i = 0; i < 5; i++) {
      if (!((k.numerator_mask >> i) & 1))
        continue;
      double value = scaled_down ? stored[i] * fit : stored[i];
      if (k.full_scale)
        value *= k.unit;
      if (!fits(round_bits(value, k.unit_power), k.largest, words[i]))
        return fail;
    }
  }

  // the rounded filter must still be stable (see to_fixed_biquad()): exactly, in integers, for factors of 1, -1, 0.5,
  // -0.5
  int64_t a1 = 0, a2 = 0;
  if (undo_factor_exact(k, k.a1_position, words[k.a1_position], a1) &&
      undo_factor_exact(k, k.a2_position, words[k.a2_position], a2)) {
    if (!internal::stable_words(a1, a2, k.below_unit))
      return fail;
  } else {
    // another factor: the plain a1, a2 in double (dividing by 1, -1, 0.5 or -0.5 is exact as well)
    const double rounded_a1 = words[k.a1_position] / format.multiply_by.a1;
    const double rounded_a2 = words[k.a2_position] / format.multiply_by.a2;
    if (!internal::rounded_stable(rounded_a1, rounded_a2, k.unit))
      return fail;
  }

  // the bytes: each coefficient's number, most significant byte first in big endian, and 0 in the padding
  for (int i = 0; i < 5; i++) {
    uint8_t *p = out + i * length;
    const uint32_t word = static_cast<uint32_t>(words[i]);
    for (unsigned j = 0; j < length; j++) {
      const unsigned at = j - k.first;  // byte of the number, or (wrapping round) padding before it
      const unsigned significance = k.big_endian ? k.value_bytes - 1 - at : at;
      p[j] = at < k.value_bytes ? static_cast<uint8_t>(word >> (8 * significance)) : 0;
    }
  }
  return {true, fit, static_cast<uint8_t>(5 * length)};
}

}  // namespace micro_dsp
