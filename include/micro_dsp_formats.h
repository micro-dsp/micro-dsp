// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The DSP layer: stores a biquad as the bytes a DSP's processing block holds; see docs/API.md#dsp-layer
// adding a DAC; see docs/ADDING_A_DAC.md
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "micro_dsp.h"

namespace micro_dsp {

// ---- A processing block's format: how it stores one biquad ----

/// Which coefficient of H(z); prefixed, as B0 is a macro in ESP-IDF and Arduino headers
enum class Coefficient : uint8_t { COEFFICIENT_B0, COEFFICIENT_B1, COEFFICIENT_B2, COEFFICIENT_A1, COEFFICIENT_A2 };
/// Byte order of each stored coefficient
enum class Endian : uint8_t { ENDIAN_BIG, ENDIAN_LITTLE };  // not named since BIG_ENDIAN is a macro on some systems
/// Where the spare bytes go when the number is shorter than coefficient_length_bytes
enum class Padding : uint8_t { PADDING_NONE, PADDING_BEFORE, PADDING_AFTER };

/// What pack_biquad() works out from a format's fields, filled by BiquadFormat's constructor
/// see docs/API.md#biquadformat
struct FormatConstants {
  int64_t largest = 0;          // the largest integer of the format: 2^(integer_bits + fraction_bits - 1) - 1
  int8_t factor_power[5] = {};  // k for write position i's factor, +-2^k
  uint8_t value_bytes = 0;      // bytes of the number: (integer_bits + fraction_bits + 7) / 8
  uint8_t first = 0;            // where the number's bytes start in a coefficient (after any padding before)
  uint8_t numerator_mask = 0;   // bit i set: write position i holds b0, b1 or b2
  uint8_t negative_mask = 0;    // bit i set: write position i's factor is negative
  uint8_t a1_position = 0;
  uint8_t a2_position = 0;
  uint8_t b0_position = 0;
  uint8_t b1_position = 0;
  uint8_t b2_position = 0;
  // the four flags share one byte (largest first and the flags packed: no padding, 24 bytes)
  bool valid : 1 = false;       // the format's fields are consistent: pack_biquad() fails when false
  bool big_endian : 1 = false;  // endian == Endian::ENDIAN_BIG
  bool full_scale : 1 = false;  // scale == Scale::SCALE_FULL_SCALE; see docs/FILTERS.md
  bool sums_kept : 1 = false;   // if b1 and a1 rounded to keep the sums; see docs/FILTERS.md#fixed-point
};

}  // namespace micro_dsp

// NOLINTNEXTLINE(readability-identifier-naming): the C name
struct micro_dsp_format;

namespace micro_dsp {

using BiquadFormat = ::micro_dsp_format;

namespace internal {

constexpr double coefficient_of(const Biquad &b, Coefficient c) {
  return c == Coefficient::COEFFICIENT_B0   ? b.b0
         : c == Coefficient::COEFFICIENT_B1 ? b.b1
         : c == Coefficient::COEFFICIENT_B2 ? b.b2
         : c == Coefficient::COEFFICIENT_A1 ? b.a1
                                            : b.a2;
}

/// Maximum bits of a format's number, and the most bytes of a stored coefficient
inline constexpr unsigned MAX_VALUE_BITS = 32;
inline constexpr unsigned MAX_COEFFICIENT_BYTES = 8;

/// NOT_POWER_OF_TWO for any other factor, which no format is allowed
inline constexpr int NOT_POWER_OF_TWO = 99;
inline constexpr double SMALLEST_POWER_OF_TWO = 0x1p-8, LARGEST_POWER_OF_TWO = 0x1p8;
constexpr int power_of_two_exponent(double factor) {
  double m = factor < 0.0 ? -factor : factor;
  // also 0, infinity and not a number (written so that not a number fails both comparisons)
  if (!(m >= SMALLEST_POWER_OF_TWO && m <= LARGEST_POWER_OF_TWO))  // NOLINT(readability-simplify-boolean-expr)
    return NOT_POWER_OF_TWO;
  int k = 0;
  while (m >= 2.0) {
    m *= 0.5;
    k++;
  }
  while (m < 1.0) {
    m *= 2.0;
    k--;
  }
  return m == 1.0 ? k : NOT_POWER_OF_TWO;
}

constexpr FormatConstants constants_of(const BiquadFormat &f);

// Not constexpr: BiquadFormat calls it, so constexpr format whose fields are not consistent does not compile
inline void invalid_biquad_format() {}

}  // namespace internal

}  // namespace micro_dsp

/// How one processing block of a DSP stores a biquad: `inline constexpr BiquadFormat NAME{...};`, and one that is not
/// consistent does not compile. The C struct, at global scope: a C handle is its address; see docs/API.md#biquadformat
// NOLINTNEXTLINE(readability-identifier-naming): the C name
struct micro_dsp_format {
  constexpr micro_dsp_format(const char *chip_family_in, const char *processing_block_in, uint8_t integer_bits_in,
                             uint8_t fraction_bits_in, micro_dsp::Scale scale_in, uint8_t coefficient_length_bytes_in,
                             micro_dsp::Padding padding_in, micro_dsp::Endian endian_in,
                             micro_dsp::Overflow overflow_in, micro_dsp::Biquad multiply_by_in,
                             const micro_dsp::Coefficient (&write_order_in)[5])
      : chip_family(chip_family_in),
        processing_block(processing_block_in),
        integer_bits(integer_bits_in),
        fraction_bits(fraction_bits_in),
        scale(scale_in),
        coefficient_length_bytes(coefficient_length_bytes_in),
        padding(padding_in),
        endian(endian_in),
        overflow(overflow_in),
        multiply_by(multiply_by_in),
        write_order{write_order_in[0], write_order_in[1], write_order_in[2], write_order_in[3], write_order_in[4]},
        constants(micro_dsp::internal::constants_of(*this)) {
    if (!this->constants.valid)
      micro_dsp::internal::invalid_biquad_format();
  }

  const char *const chip_family;       // "TI TAS58xx (TAS5805M, TAS5825M)"
  const char *const processing_block;  // "EQ"
  const uint8_t integer_bits;          // 5 for 5.27, 1 for 1.23 (includes the sign bit)
  const uint8_t fraction_bits;         // 27 for 5.27, 23 for 1.23
  const micro_dsp::Scale scale;  // SCALE_POWER_OF_TWO: 1.0 = 2^fraction_bits; SCALE_FULL_SCALE: the largest value maps
                                 // to the largest integer of the integer_bits + fraction_bits format
  const uint8_t coefficient_length_bytes;  // bytes per coefficient: one biquad is 5 x this
  const micro_dsp::Padding padding;
  const micro_dsp::Endian endian;
  const micro_dsp::Overflow overflow;           // applied to the stored values, after multiply_by
  const micro_dsp::Biquad multiply_by;          // each coefficient's sign and scaling
  const micro_dsp::Coefficient write_order[5];  // the order the DSP reads them
  const micro_dsp::FormatConstants constants;   // worked out by the constructor from the fields above
};

namespace micro_dsp {

namespace internal {

/// Everything pack_biquad() derives from the format's fields
constexpr FormatConstants constants_of(const BiquadFormat &f) {
  FormatConstants k{};
  const unsigned value_bits = f.integer_bits + f.fraction_bits;
  const unsigned value_bytes = (value_bits + 7) / 8;
  const unsigned length = f.coefficient_length_bytes;
  k.valid = value_bits >= 2 && value_bits <= MAX_VALUE_BITS && f.integer_bits >= 1 && length >= value_bytes &&
            length <= MAX_COEFFICIENT_BYTES && (f.padding != Padding::PADDING_NONE || length == value_bytes);
  // write_order names each coefficient once, and each factor is +-2^k, k from -8 to 8
  unsigned seen = 0;
  for (const Coefficient coefficient : f.write_order) {
    const unsigned c = static_cast<unsigned>(coefficient);
    const int power = power_of_two_exponent(coefficient_of(f.multiply_by, coefficient));
    k.valid = k.valid && c < 5 && (seen & (1u << c)) == 0 && power != NOT_POWER_OF_TWO;
    seen |= c < 5 ? 1u << c : 0u;
  }
  if (!k.valid)
    return k;
  k.largest = static_cast<int64_t>((uint64_t{1} << (value_bits - 1)) - 1);
  k.full_scale = f.scale == Scale::SCALE_FULL_SCALE;
  k.value_bytes = static_cast<uint8_t>(value_bytes);
  k.first = static_cast<uint8_t>(f.padding == Padding::PADDING_BEFORE ? length - value_bytes : 0);
  k.big_endian = f.endian == Endian::ENDIAN_BIG;
  for (int i = 0; i < 5; i++) {
    const Coefficient c = f.write_order[i];
    if (c == Coefficient::COEFFICIENT_A1)
      k.a1_position = static_cast<uint8_t>(i);
    if (c == Coefficient::COEFFICIENT_A2)
      k.a2_position = static_cast<uint8_t>(i);
    if (c == Coefficient::COEFFICIENT_B0 || c == Coefficient::COEFFICIENT_B1 || c == Coefficient::COEFFICIENT_B2)
      k.numerator_mask = static_cast<uint8_t>(k.numerator_mask | (1u << i));
    const double factor = coefficient_of(f.multiply_by, c);
    k.factor_power[i] = static_cast<int8_t>(power_of_two_exponent(factor));
    if (factor < 0.0)
      k.negative_mask = static_cast<uint8_t>(k.negative_mask | (1u << i));
    if (c == Coefficient::COEFFICIENT_B0)
      k.b0_position = static_cast<uint8_t>(i);
    if (c == Coefficient::COEFFICIENT_B1)
      k.b1_position = static_cast<uint8_t>(i);
    if (c == Coefficient::COEFFICIENT_B2)
      k.b2_position = static_cast<uint8_t>(i);
  }
  // the sums are kept where five factors are same power of two
  // with one sign for b0, b1, b2 and one sign for a1, a2
  const int power = k.factor_power[k.b0_position];
  k.sums_kept = true;
  for (const int8_t factor_power : k.factor_power)
    k.sums_kept = k.sums_kept && factor_power == power;
  const auto negative = [&k](unsigned position) { return ((k.negative_mask >> position) & 1) != 0; };
  k.sums_kept = k.sums_kept && negative(k.b0_position) == negative(k.b1_position) &&
                negative(k.b0_position) == negative(k.b2_position) &&
                negative(k.a1_position) == negative(k.a2_position);
  return k;
}

}  // namespace internal

/// Largest biquad any format writes: 5 coefficients of up to 8 bytes
inline constexpr size_t MAX_PACKED_BIQUAD_BYTES = 5 * internal::MAX_COEFFICIENT_BYTES;

/// Result of pack_biquad()
struct [[nodiscard]] PackResult {
  double numerator_scale;  // factor b0, b1, b2 multiplied by to fit (Overflow::OVERFLOW_SCALE_NUMERATOR); else 1.0
  uint8_t bytes_written;   // 5 x coefficient_length_bytes, 0 when ok is false
  bool ok;                 // false: a coefficient is not a number or does not fit, or the rounded filter is unstable
};

namespace internal {
/// Bytes one biquad makes with this format
constexpr uint8_t packed_biquad_bytes(const BiquadFormat &format) noexcept {
  return 5 * format.coefficient_length_bytes;
}
}  // namespace internal

/// Stores a biquad in the format; out holds 5 x coefficient_length_bytes, form is how a1, a2 are signed; see
/// docs/API.md#pack_biquad
PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, ASign form, std::span<uint8_t> out) noexcept;
/// pack_biquad() with a1 and a2 in the standard sign (ASign::A_SIGN_STANDARD)
inline PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, std::span<uint8_t> out) noexcept {
  return pack_biquad(format, biquad, ASign::A_SIGN_STANDARD, out);
}

/// pack_biquad() with the format named in the call, for the formats below: the code the format does not use is left
/// out; pack_biquad<TI_TAS58XX_EQ_FORMAT>(biquad, out); see docs/API.md#pack_biquad
template<const BiquadFormat &FORMAT>
PackResult pack_biquad(const Biquad &biquad, ASign form, std::span<uint8_t> out) noexcept;
template<const BiquadFormat &FORMAT> PackResult pack_biquad(const Biquad &biquad, std::span<uint8_t> out) noexcept {
  return pack_biquad<FORMAT>(biquad, ASign::A_SIGN_STANDARD, out);
}

// ---- Texas Instruments DACs ----

// The names in the formats below: a constant each, so a firmware holds only those of the formats it uses
namespace internal {
inline constexpr char TAS58XX_FAMILY[] = "TI TAS58xx (TAS5805M, TAS5825M)";
inline constexpr char TAS57XX_FAMILY[] = "TI TAS57xx (TAS5754M, TAS5756M)";
inline constexpr char AIC32X4_FAMILY[] = "TI TLV320AIC32x4 (TLV320AIC3204)";
inline constexpr char EQ_BLOCK[] = "EQ";
inline constexpr char BASS_ENHANCER_BLOCK[] = "bass enhancer";
inline constexpr char DAC_BIQUADS_BLOCK[] = "DAC biquads";
}  // namespace internal

// TAS5805M, TAS5825M: 5.27, b0 b1 b2 -a1 -a2, 4 bytes big endian, 1.0 = (2^31 - 1) / 16
inline constexpr BiquadFormat TI_TAS58XX_EQ_FORMAT{
    internal::TAS58XX_FAMILY,
    internal::EQ_BLOCK,
    5,
    27,
    Scale::SCALE_FULL_SCALE,
    4,
    Padding::PADDING_NONE,
    Endian::ENDIAN_BIG,
    Overflow::OVERFLOW_SCALE_NUMERATOR,
    Biquad{1.0, 1.0, 1.0, -1.0, -1.0},
    {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1,
     Coefficient::COEFFICIENT_A2}};

// TAS5754M, TAS5756M: 1.23 in the top 3 of 4 bytes, big endian; b0, b1 / 2, b2, -a1 / 2, -a2
inline constexpr BiquadFormat TI_TAS57XX_EQ_FORMAT{
    internal::TAS57XX_FAMILY,
    internal::EQ_BLOCK,
    1,
    23,
    Scale::SCALE_FULL_SCALE,
    4,
    Padding::PADDING_AFTER,
    Endian::ENDIAN_BIG,
    Overflow::OVERFLOW_SCALE_NUMERATOR,
    Biquad{1.0, 0.5, 1.0, -0.5, -1.0},
    {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1,
     Coefficient::COEFFICIENT_A2}};

// TAS5754M, TAS5756M bass enhancer: as the EQ, stored -a1 / 2, -a2, b0 / 2, b1 / 4, b2 / 2 (the DSP doubles them)
inline constexpr BiquadFormat TI_TAS57XX_BASS_ENHANCER_FORMAT{
    internal::TAS57XX_FAMILY,
    internal::BASS_ENHANCER_BLOCK,
    1,
    23,
    Scale::SCALE_FULL_SCALE,
    4,
    Padding::PADDING_AFTER,
    Endian::ENDIAN_BIG,
    Overflow::OVERFLOW_SCALE_NUMERATOR,
    Biquad{0.5, 0.25, 0.5, -0.5, -1.0},
    {Coefficient::COEFFICIENT_A1, Coefficient::COEFFICIENT_A2, Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
     Coefficient::COEFFICIENT_B2}};

// TLV320AIC3204 DAC biquads (TI SLAA557): 1.23 in the top 3 of 4 registers, big endian; N0, N1, N2, D1, D2 are
// b0, b1 / 2, b2, -a1 / 2, -a2
inline constexpr BiquadFormat TI_AIC32X4_EQ_FORMAT{
    internal::AIC32X4_FAMILY,
    internal::DAC_BIQUADS_BLOCK,
    1,
    23,
    Scale::SCALE_FULL_SCALE,
    4,
    Padding::PADDING_AFTER,
    Endian::ENDIAN_BIG,
    Overflow::OVERFLOW_SCALE_NUMERATOR,
    Biquad{1.0, 0.5, 1.0, -0.5, -1.0},
    {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1,
     Coefficient::COEFFICIENT_A2}};

}  // namespace micro_dsp
