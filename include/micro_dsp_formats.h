// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The DSP layer: stores a biquad as the bytes a DSP's processing block holds; see docs/API.md#dsp-layer
// adding a DAC; see docs/ADDING_A_DAC.md
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

#include "micro_dsp.h"

namespace micro_dsp {

// ---- A processing block's format: how it stores one biquad ----

/// Which coefficient of H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2); prefixed, as B0 is a macro in
/// ESP-IDF's sys/termios.h and Arduino's binary.h
enum class Coefficient : uint8_t { COEFF_B0, COEFF_B1, COEFF_B2, COEFF_A1, COEFF_A2 };
/// Byte order of each stored coefficient
enum class Endian : uint8_t { BIG, LITTLE };  // not named BIG_ENDIAN as that is a macro on some systems
/// Where the spare bytes go when the number is shorter than coefficient_length_bytes (they are 0)
enum class Padding : uint8_t { NONE, BEFORE, AFTER };

/// What pack_biquad() works out from a format's fields. BiquadFormat's constructor fills it (at compile time for a
/// constexpr format), so it is not worked out again on every call; a format's author does not set it (see
/// docs/API.md#biquadformat)
struct FormatConstants {
  bool valid = false;          // the format's fields are consistent: pack_biquad() fails when false
  bool big_endian = false;     // endian == Endian::BIG
  bool full_scale = false;     // scale == Scale::FULL_SCALE: the unit is not a power of two, so it is multiplied
  uint8_t value_bytes = 0;     // bytes of the number: (integer_bits + fraction_bits + 7) / 8
  uint8_t first = 0;           // where the number's bytes start in a coefficient (after any padding before)
  uint8_t numerator_mask = 0;  // bit i set: write position i holds b0, b1 or b2
  uint8_t power_mask = 0;      // bit i set: write position i's factor is a power of two (or minus one): no multiply
  uint8_t negative_mask = 0;   // bit i set: write position i's factor is negative
  uint8_t a1_position = 0;     // write positions of a1 and a2
  uint8_t a2_position = 0;
  int8_t factor_power[5] = {};   // k for a factor of +-2^k (power_mask), added to the exponent; 0 for any other factor
  int8_t unit_power = 0;         // the unit as a power of two: fraction_bits for POWER_OF_TWO; 0 for FULL_SCALE
  int64_t largest = 0;           // the largest integer of the format: 2^(integer_bits + fraction_bits - 1) - 1
  int64_t below_unit = 0;        // the largest integer below unit: a stable filter's rounded |a2| is at most this
  double largest_integer = 0.0;  // largest as a double
  double unit = 0.0;  // the value of 1.0: 2^fraction_bits, or for FULL_SCALE largest_integer / 2^(integer_bits - 1)
};

struct BiquadFormat;

namespace internal {

constexpr double coefficient_of(const Biquad &b, Coefficient c) {
  return c == Coefficient::COEFF_B0   ? b.b0
         : c == Coefficient::COEFF_B1 ? b.b1
         : c == Coefficient::COEFF_B2 ? b.b2
         : c == Coefficient::COEFF_A1 ? b.a1
                                      : b.a2;
}

/// The most bits of a format's number, and the most bytes of a stored coefficient
inline constexpr unsigned MAX_VALUE_BITS = 32;
inline constexpr unsigned MAX_COEFFICIENT_BYTES = 8;

/// k when |factor| is 2^k, for |k| up to 60; NOT_POWER_OF_TWO for any other factor
inline constexpr int NOT_POWER_OF_TWO = 99;
inline constexpr double SMALLEST_POWER_OF_TWO = 0x1p-60, LARGEST_POWER_OF_TWO = 0x1p60;
constexpr int power_of_two_exponent(double factor) {
  double m = factor < 0.0 ? -factor : factor;
  // also 0, infinity and not a number (written so that not a number fails both comparisons)
  if (!(m >= SMALLEST_POWER_OF_TWO && m <= LARGEST_POWER_OF_TWO))  // NOLINT(readability-simplify-boolean-expr)
    return NOT_POWER_OF_TWO;
  int k = 0;
  while (m >= 2.0)
    m *= 0.5, k++;
  while (m < 1.0)
    m *= 2.0, k--;
  return m == 1.0 ? k : NOT_POWER_OF_TWO;
}

constexpr FormatConstants constants_of(const BiquadFormat &f);

// Not constexpr: BiquadFormat's constructor calls it for a format that is not valid, so a constexpr format whose fields
// are not consistent does not compile
inline void invalid_biquad_format() {}

}  // namespace internal

/// How one processing block of a DAC (named as its datasheet names it) stores a biquad. Define one as
/// `inline constexpr BiquadFormat NAME{...};`, the fields below in order: the constructor works out the constants
/// pack_biquad() needs, at compile time, and a format whose fields are not consistent does not compile. The fields
/// are read only, so the constants always describe them
struct BiquadFormat {
  constexpr BiquadFormat(const char *chip_family, const char *processing_block, uint8_t integer_bits,
                         uint8_t fraction_bits, Scale scale, uint8_t coefficient_length_bytes, Padding padding,
                         Endian endian, Overflow overflow, Biquad multiply_by, const Coefficient (&write_order)[5])
      : chip_family(chip_family),
        processing_block(processing_block),
        integer_bits(integer_bits),
        fraction_bits(fraction_bits),
        scale(scale),
        coefficient_length_bytes(coefficient_length_bytes),
        padding(padding),
        endian(endian),
        overflow(overflow),
        multiply_by(multiply_by),
        write_order{write_order[0], write_order[1], write_order[2], write_order[3], write_order[4]},
        constants(internal::constants_of(*this)) {
    if (!constants.valid)
      internal::invalid_biquad_format();
  }

  const char *const chip_family;           // "TI TAS58xx (TAS5805M, TAS5825M)"
  const char *const processing_block;      // "EQ"
  const uint8_t integer_bits;              // 5 for 5.27, 1 for 1.23 (includes the sign bit)
  const uint8_t fraction_bits;             // 27 for 5.27, 23 for 1.23
  const Scale scale;                       // POWER_OF_TWO: 1.0 = 2^fraction_bits; FULL_SCALE: the largest value maps
                                           // to the largest integer of the integer_bits + fraction_bits format
  const uint8_t coefficient_length_bytes;  // bytes per coefficient: one biquad is 5 x this
  const Padding padding;
  const Endian endian;
  const Overflow overflow;           // applied to the stored values, after multiply_by
  const Biquad multiply_by;          // each coefficient's sign and scaling: 1, -1 (negated), 0.5 (halved) ...
  const Coefficient write_order[5];  // the order the DAC reads them
  const FormatConstants constants;   // worked out by the constructor from the fields above
};

namespace internal {

/// Everything pack_biquad() derives from the format's fields
constexpr FormatConstants constants_of(const BiquadFormat &f) {
  FormatConstants k{};
  const unsigned value_bits = f.integer_bits + f.fraction_bits;
  const unsigned value_bytes = (value_bits + 7) / 8;
  const unsigned length = f.coefficient_length_bytes;
  k.valid = value_bits >= 2 && value_bits <= MAX_VALUE_BITS && f.integer_bits >= 1 && length >= value_bytes &&
            length <= MAX_COEFFICIENT_BYTES && (f.padding != Padding::NONE || length == value_bytes);
  // write_order names each coefficient once, and each factor is a finite number other than 0
  unsigned seen = 0;
  for (const Coefficient coefficient : f.write_order) {
    const unsigned c = static_cast<unsigned>(coefficient);
    const double factor = coefficient_of(f.multiply_by, coefficient);
    const bool finite = factor >= -std::numeric_limits<double>::max() && factor <= std::numeric_limits<double>::max();
    k.valid = k.valid && c < 5 && (seen & (1u << c)) == 0 && finite && factor != 0.0;
    seen |= c < 5 ? 1u << c : 0u;
  }
  if (!k.valid)
    return k;
  k.largest = static_cast<int64_t>((uint64_t{1} << (value_bits - 1)) - 1);
  k.largest_integer = static_cast<double>(k.largest);
  k.full_scale = f.scale == Scale::FULL_SCALE;
  k.unit = k.full_scale ? k.largest_integer / static_cast<double>(uint64_t{1} << (f.integer_bits - 1))
                        : static_cast<double>(uint64_t{1} << f.fraction_bits);
  k.unit_power = static_cast<int8_t>(k.full_scale ? 0 : f.fraction_bits);
  const int64_t whole_unit = static_cast<int64_t>(k.unit);
  k.below_unit = static_cast<double>(whole_unit) == k.unit ? whole_unit - 1 : whole_unit;
  k.value_bytes = static_cast<uint8_t>(value_bytes);
  k.first = static_cast<uint8_t>(f.padding == Padding::BEFORE ? length - value_bytes : 0);
  k.big_endian = f.endian == Endian::BIG;
  for (int i = 0; i < 5; i++) {
    const Coefficient c = f.write_order[i];
    if (c == Coefficient::COEFF_A1)
      k.a1_position = static_cast<uint8_t>(i);
    if (c == Coefficient::COEFF_A2)
      k.a2_position = static_cast<uint8_t>(i);
    if (c == Coefficient::COEFF_B0 || c == Coefficient::COEFF_B1 || c == Coefficient::COEFF_B2)
      k.numerator_mask = static_cast<uint8_t>(k.numerator_mask | (1u << i));
    const double factor = coefficient_of(f.multiply_by, c);
    const int power = power_of_two_exponent(factor);
    if (power != NOT_POWER_OF_TWO) {
      k.power_mask = static_cast<uint8_t>(k.power_mask | (1u << i));
      k.factor_power[i] = static_cast<int8_t>(power);
    }
    if (factor < 0.0)
      k.negative_mask = static_cast<uint8_t>(k.negative_mask | (1u << i));
  }
  return k;
}

}  // namespace internal

/// The largest biquad any format writes: 5 coefficients of up to 8 bytes
inline constexpr size_t MAX_PACKED_BIQUAD_BYTES = 5 * internal::MAX_COEFFICIENT_BYTES;

/// Result of pack_biquad()
struct PackResult {
  bool ok;                 // false: a coefficient is not a number or does not fit, or the rounded filter is unstable;
                           // nothing is written then
  double numerator_scale;  // factor b0, b1, b2 were multiplied by to fit (Overflow::SCALE_NUMERATOR); 1.0 otherwise
  uint8_t bytes;           // bytes written: 5 x coefficient_length_bytes
};

/// Bytes one biquad takes in this format
constexpr uint8_t packed_biquad_bytes(const BiquadFormat &format) { return 5 * format.coefficient_length_bytes; }

/// Stores a biquad in the format; out holds packed_biquad_bytes(format) bytes
PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, uint8_t *out, ASign form = ASign::STANDARD);

// ---- Texas Instruments ----

// TAS5805M, TAS5825M: 5.27, b0 b1 b2 -a1 -a2, 4 bytes big endian, 1.0 = (2^31 - 1) / 16
inline constexpr BiquadFormat TI_TAS58XX_EQ{"TI TAS58xx (TAS5805M, TAS5825M)",
                                            "EQ",
                                            5,
                                            27,
                                            Scale::FULL_SCALE,
                                            4,
                                            Padding::NONE,
                                            Endian::BIG,
                                            Overflow::SCALE_NUMERATOR,
                                            Biquad{1.0, 1.0, 1.0, -1.0, -1.0},
                                            {Coefficient::COEFF_B0, Coefficient::COEFF_B1, Coefficient::COEFF_B2,
                                             Coefficient::COEFF_A1, Coefficient::COEFF_A2}};

// TAS5754M, TAS5756M: 1.23 in the top 3 of 4 bytes, big endian; b0, b1 / 2, b2, -a1 / 2, -a2
inline constexpr BiquadFormat TI_TAS57XX_EQ{"TI TAS57xx (TAS5754M, TAS5756M)",
                                            "EQ",
                                            1,
                                            23,
                                            Scale::FULL_SCALE,
                                            4,
                                            Padding::AFTER,
                                            Endian::BIG,
                                            Overflow::SCALE_NUMERATOR,
                                            Biquad{1.0, 0.5, 1.0, -0.5, -1.0},
                                            {Coefficient::COEFF_B0, Coefficient::COEFF_B1, Coefficient::COEFF_B2,
                                             Coefficient::COEFF_A1, Coefficient::COEFF_A2}};

// TAS5754M, TAS5756M bass enhancer: as the EQ, stored -a1 / 2, -a2, b0 / 2, b1 / 4, b2 / 2 (the DSP doubles them)
inline constexpr BiquadFormat TI_TAS57XX_BASS_ENHANCER{
    "TI TAS57xx (TAS5754M, TAS5756M)",
    "bass enhancer",
    1,
    23,
    Scale::FULL_SCALE,
    4,
    Padding::AFTER,
    Endian::BIG,
    Overflow::SCALE_NUMERATOR,
    Biquad{0.5, 0.25, 0.5, -0.5, -1.0},
    {Coefficient::COEFF_A1, Coefficient::COEFF_A2, Coefficient::COEFF_B0, Coefficient::COEFF_B1,
     Coefficient::COEFF_B2}};

}  // namespace micro_dsp
