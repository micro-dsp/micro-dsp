// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The DSP layer (include/micro_dsp_formats.h), in double precision; see docs/FILTERS.md#fixed-point
#include "micro_dsp_formats.h"

#include <cmath>
#include <cstdint>

#include "double_bits.h"

namespace micro_dsp {

// The coefficient c of b, inlined: internal::coefficient_of() is a call when optimizing for size
MICRO_DSP_ALWAYS_INLINE static double coefficient(const Biquad &b, Coefficient c) {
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

namespace {

// +-2^power from its bits (power from -1022 to 1023): exact, with no software floating point call
MICRO_DSP_ALWAYS_INLINE double power_of_two(int power, bool negative) {
  const int32_t sign = negative ? static_cast<int32_t>(0x80000000u) : 0;
  return internal::from_high_word(sign | ((power + 1023) << internal::EXPONENT_SHIFT));
}

// The format's numbers worked out once a pack, so the words are rounded without converting them again
struct Words {
  int64_t largest;       // the largest word
  double largest_value;  // and as a double
  double unit;   // 1.0 in words: 2^fraction_bits, or for SCALE_FULL_SCALE the largest word / 2^(integer_bits - 1)
  double above;  // largest + 0.5: a value rounds to a word only below it
  double below;  // -largest - 1.5: and above it
};

// The format's largest word and its unit (the word for 1.0) for rounding; see docs/API.md#scale
MICRO_DSP_ALWAYS_INLINE Words words_of(const BiquadFormat &format) {
  const FormatConstants &k = format.constants;
  const double largest = static_cast<double>(static_cast<int32_t>(k.largest));  // below 2^31
  const double unit = format.scale == Scale::SCALE_FULL_SCALE ? largest * power_of_two(1 - format.integer_bits, false)
                                                              : power_of_two(format.fraction_bits, false);
  return {k.largest, largest, unit, largest + 0.5, -largest - 1.5};
}

// x rounded half away from zero to a word
MICRO_DSP_NOINLINE bool round_to_word(double x, const Words &w, int32_t &word) {
  if (!internal::between(x, w.below, w.above))
    return false;
  word = internal::round_half_away(x);
  return true;
}

// The factors b0, b1, b2 are multiplied by so the largest is the largest word
MICRO_DSP_ALWAYS_INLINE double numerator_fit(const BiquadFormat &format, const Words &w, const double (&stored)[5]) {
  const FormatConstants &k = format.constants;
  if (format.overflow != Overflow::OVERFLOW_SCALE_NUMERATOR)
    return 1.0;
  double largest_numerator = 0.0;
  for (int i = 0; i < 5; i++) {
    if (((k.numerator_mask >> i) & 1) && std::fabs(stored[i]) > largest_numerator)
      largest_numerator = std::fabs(stored[i]);
  }
  largest_numerator *= w.unit;
  return largest_numerator > w.largest_value ? w.largest_value / largest_numerator : 1.0;
}

// Sets a word so its side's words sum to target rounded; left as it is when that would not fit
MICRO_DSP_NOINLINE void derive_word(double target, int64_t others, const Words &w, int32_t &word) {
  int32_t sum;
  if (!round_to_word(target, w, sum))
    return;
  const int64_t derived = int64_t{sum} - others;
  if (derived <= w.largest && derived >= -w.largest - 1)
    word = static_cast<int32_t>(derived);
}

// Adjusts a1 and b1 so the rounded words keep the design's gain at 0 Hz; see docs/FILTERS.md#fixed-point
MICRO_DSP_ALWAYS_INLINE void keep_sums(const BiquadFormat &format, const Biquad &biquad, ASign form, double fit,
                                       const Words &w, int32_t (&words)[5]) {
  const FormatConstants &k = format.constants;
  const double a_factor = internal::coefficient_of(format.multiply_by, Coefficient::COEFFICIENT_A1);
  const double b_factor = internal::coefficient_of(format.multiply_by, Coefficient::COEFFICIENT_B0);
  const double a_sum = (form == ASign::A_SIGN_NEGATED ? -1.0 : 1.0) * (biquad.a1 + biquad.a2);  // standard form, less 1
  derive_word(a_sum * a_factor * w.unit, words[k.a2_position], w, words[k.a1_position]);
  const double denominator = 1.0 + a_sum;
  if (!internal::positive(denominator))
    return;
  // 1 + a1 + a2 as written, in the numerator's words: b_factor / a_factor (+-1, the sums kept) turns a words into b
  const double a_words = static_cast<double>(int64_t{words[k.a1_position]} + words[k.a2_position]);
  const bool same_sign = ((k.negative_mask >> k.b0_position) & 1) == ((k.negative_mask >> k.a1_position) & 1);
  const double written = b_factor * w.unit + (same_sign ? a_words : -a_words);
  double b_sum = biquad.b0 + biquad.b1 + biquad.b2;
  if (fit != 1.0)
    b_sum *= fit;
  derive_word(b_sum / denominator * written, int64_t{words[k.b0_position]} + words[k.b2_position], w,
              words[k.b1_position]);
}

// The plain coefficient: words[position] times 1 / its factor (exact, as the factor is a power of two)
MICRO_DSP_ALWAYS_INLINE double plain_coefficient(const FormatConstants &k, const int32_t (&words)[5],
                                                 uint8_t position) {
  const double inverse = power_of_two(-k.factor_power[position], (k.negative_mask >> position) & 1);
  return static_cast<double>(words[position]) * inverse;
}

// Is rounded filter stable: |a2| < 1 and |a1| < 1 + a2 on the plain a1, a2
MICRO_DSP_ALWAYS_INLINE bool stable(const BiquadFormat &format, const Words &w, const int32_t (&words)[5]) {
  const FormatConstants &k = format.constants;
  const double a1 = plain_coefficient(k, words, k.a1_position);
  const double a2 = plain_coefficient(k, words, k.a2_position);
  return std::fabs(a2) < w.unit && std::fabs(a1) < w.unit + a2;
}

// The bytes: each word's number, most significant byte first in big endian, and 0 in the padding
MICRO_DSP_ALWAYS_INLINE void write_bytes(const BiquadFormat &format, const int32_t (&words)[5], uint8_t *out) {
  const FormatConstants &k = format.constants;
  const unsigned length = format.coefficient_length_bytes;
  for (unsigned i = 0; i < 5; i++) {
    uint8_t *byte = out + i * length;
    const uint32_t word = static_cast<uint32_t>(words[i]);
    for (unsigned j = 0; j < length; j++) {
      const unsigned at = j - k.first;  // byte of the number, or (wrapping round) padding before it
      const unsigned significance = format.endian == Endian::ENDIAN_BIG ? k.value_bytes - 1 - at : at;
      byte[j] = at < k.value_bytes ? static_cast<uint8_t>(word >> (8 * significance)) : 0;
    }
  }
}

// Scales and rounds the coefficients to the format's words, checks stability, writes the bytes; see
// docs/FILTERS.md#fixed-point
MICRO_DSP_ALWAYS_INLINE PackResult pack(const BiquadFormat &format, const Biquad &biquad, ASign form,
                                        std::span<uint8_t> out) {
  const FormatConstants &k = format.constants;
  const PackResult fail{1.0, 0, false};
  if (!k.valid || out.size() < internal::packed_biquad_bytes(format))
    return fail;
  const Words w = words_of(format);
  double stored[5];
  for (int i = 0; i < 5; i++) {
    const bool is_numerator = (k.numerator_mask >> i) & 1;
    // times its factor +-2^k: a sign change, and for k not 0 an exact multiplication; a1, a2 held negated: negated
    const bool negate = (((k.negative_mask >> i) & 1) != 0) != (form == ASign::A_SIGN_NEGATED && !is_numerator);
    double value = coefficient(biquad, format.write_order[i]);
    if (k.factor_power[i] != 0)
      value *= power_of_two(k.factor_power[i], false);
    stored[i] = negate ? -value : value;
  }
  const double fit = numerator_fit(format, w, stored);
  int32_t words[5];
  for (int i = 0; i < 5; i++) {
    const double value = (fit != 1.0 && ((k.numerator_mask >> i) & 1) ? stored[i] * fit : stored[i]) * w.unit;
    if (!round_to_word(value, w, words[i]))
      return fail;  // does not fit, or not a number
  }
  if (k.sums_kept)
    keep_sums(format, biquad, form, fit, w, words);
  if (!stable(format, w, words))
    return fail;
  write_bytes(format, words, out.data());
  return {fit, internal::packed_biquad_bytes(format), true};
}

}  // namespace

PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, ASign form, std::span<uint8_t> out) noexcept {
  return pack(format, biquad, form, out);
}

// The compiler knows FORMAT, so it leaves out what that format does not use; one line below for each format
template<const BiquadFormat &FORMAT>
PackResult pack_biquad(const Biquad &biquad, ASign form, std::span<uint8_t> out) noexcept {
  return pack(FORMAT, biquad, form, out);
}
template PackResult pack_biquad<TI_TAS58XX_EQ_FORMAT>(const Biquad &, ASign, std::span<uint8_t>) noexcept;
template PackResult pack_biquad<TI_TAS57XX_EQ_FORMAT>(const Biquad &, ASign, std::span<uint8_t>) noexcept;
template PackResult pack_biquad<TI_TAS57XX_BASS_ENHANCER_FORMAT>(const Biquad &, ASign, std::span<uint8_t>) noexcept;
template PackResult pack_biquad<TI_AIC32X4_EQ_FORMAT>(const Biquad &, ASign, std::span<uint8_t>) noexcept;

}  // namespace micro_dsp
