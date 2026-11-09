// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Internal (not part of the API): reading the bits of a double, and the rounding and the checks shared by
// to_fixed_biquad() and the DSP formats
#pragma once

#include <cstdint>
#include <cstring>
#include <limits>

// Inlined even when optimizing for size: for the few small functions on hot paths, where a call costs more than the
// function (on the ESP32 a call deep in the stack also spills and refills a register window)
#if defined(__GNUC__)
#define MICRO_DSP_ALWAYS_INLINE inline __attribute__((always_inline))
#else
#define MICRO_DSP_ALWAYS_INLINE inline
#endif

namespace micro_dsp::internal {

// The high 32 bits of an IEEE 754 double: the sign (bit 31), the exponent (11 bits from bit 20, biased by 1023) and
// the top 20 of the mantissa's 52 bits, whose leading 1 is not stored
inline constexpr int32_t ABS_MASK = 0x7fffffff;  // the high word without its sign
inline constexpr int EXPONENT_SHIFT = 20;
inline constexpr int32_t EXPONENT_MASK = 0x7ff;  // all ones: infinity or not a number
inline constexpr int EXPONENT_BIAS = 1023;       // the exponent of 1.0
inline constexpr int MANTISSA_BITS = 52;
inline constexpr uint32_t HIGH_MANTISSA_MASK = 0xfffff;  // the mantissa's bits in the high word
inline constexpr uint32_t IMPLICIT_ONE = 0x100000;       // the mantissa's leading 1, above them

// The bits of a double, and a double from its bits. __builtin_memcpy, because ESP-IDF builds with
// -fno-builtin-memcpy, which turns std::memcpy into a call even for 8 bytes; the builtin is two register moves
MICRO_DSP_ALWAYS_INLINE uint64_t bits_of(double x) {
  uint64_t bits;
#if defined(__GNUC__)
  __builtin_memcpy(&bits, &x, sizeof bits);
#else
  std::memcpy(&bits, &x, sizeof bits);
#endif
  return bits;
}
MICRO_DSP_ALWAYS_INLINE double double_of(uint64_t bits) {
  double x;
#if defined(__GNUC__)
  __builtin_memcpy(&x, &bits, sizeof x);
#else
  std::memcpy(&x, &bits, sizeof x);
#endif
  return x;
}

// The high 32 bits of a double, and a double from its high 32 bits with the low 32 bits 0 (fdlibm's __HI)
MICRO_DSP_ALWAYS_INLINE int32_t high_word(double x) { return static_cast<int32_t>(bits_of(x) >> 32); }
MICRO_DSP_ALWAYS_INLINE double from_high_word(int32_t high) {
  return double_of(static_cast<uint64_t>(static_cast<uint32_t>(high)) << 32);
}

// True for a number that is neither infinite nor NaN: the exponent bits are not all ones. Read from the high word, so
// on the ESP32 it takes a few instructions and no software floating point call, whereas std::isfinite takes 24 and a
// call
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559, "finite() needs IEEE 754 doubles");
inline bool finite(double x) { return ((high_word(x) >> EXPONENT_SHIFT) & EXPONENT_MASK) != EXPONENT_MASK; }

// x * 2^exponent taken apart from the bits of x, in 32 bit integer arithmetic: on a chip with no double precision
// hardware this replaces the multiplication by a power of two and the conversions, subtraction and comparisons of
// rounding, each a software call (and so does a 64 bit shift on the ESP32). Values of 2^32 and more fit no 32 bit
// word, so whole stops there. Used by to_fixed_biquad() for a biquad and by pack_biquad()
struct Rounded {
  uint32_t whole;  // |x * 2^exponent| without its fraction; UINT32_MAX for 2^32 and more, infinity and not a number
  bool half;       // its fraction is 0.5 or more: rounded half away from zero (as round_to_int32()) it is whole + 1
  bool fraction;   // it has a fraction
  bool negative;
};

MICRO_DSP_ALWAYS_INLINE Rounded round_bits(double x, int exponent) {
  const uint64_t bits = bits_of(x);
  const uint32_t high = static_cast<uint32_t>(bits >> 32), low = static_cast<uint32_t>(bits);
  const bool negative = (high >> 31) != 0;
  const int biased = static_cast<int>((high >> EXPONENT_SHIFT) & EXPONENT_MASK);
  const int scaled = biased + exponent;
  // 2^32 or more, infinity, not a number
  if (biased == EXPONENT_MASK || scaled >= EXPONENT_BIAS + 32)
    return {UINT32_MAX, true, true, negative};
  // below 0.5 (0 and subnormal x stay below, the exponents added being small): rounds to 0
  if (biased == 0 || scaled < EXPONENT_BIAS - 1)
    return {0, false, ((high << 1) | low) != 0, negative};
  // the mantissa is top (21 bits) then low (32 bits), the value mantissa / 2^shift, shift 21 to 53
  const uint32_t top = (high & HIGH_MANTISSA_MASK) | IMPLICIT_ONE;
  const unsigned shift = static_cast<unsigned>(EXPONENT_BIAS + MANTISSA_BITS - scaled);
  if (shift >= 32) {
    const unsigned s = shift - 32;  // 0 to 21
    const bool half = s == 0 ? (low >> 31) != 0 : ((top >> (s - 1)) & 1) != 0;
    return {top >> s, half, (top & ((1u << s) - 1)) != 0 || low != 0, negative};
  }
  return {(top << (32 - shift)) | (low >> shift), ((low >> (shift - 1)) & 1) != 0, (low & ((1u << shift) - 1)) != 0,
          negative};
}

// The rounded value as a word, if it is within the range -largest - 1 to largest
MICRO_DSP_ALWAYS_INLINE bool fits(const Rounded &r, int64_t largest, int32_t &word) {
  const uint64_t magnitude = static_cast<uint64_t>(r.whole) + (r.half ? 1 : 0);
  if (magnitude > static_cast<uint64_t>(largest) + (r.negative ? 1 : 0))
    return false;
  const int64_t value = static_cast<int64_t>(magnitude);
  word = static_cast<int32_t>(r.negative ? -value : value);
  return true;
}

// The stability triangle |a2| < 1, |a1| < 1 + a2 on the rounded a1, a2 as integers (standard signs, x unit), exactly:
// below_unit is the largest integer below the unit
MICRO_DSP_ALWAYS_INLINE bool stable_words(int64_t a1, int64_t a2, int64_t below_unit) {
  const int64_t abs_a1 = a1 < 0 ? -a1 : a1;
  return a2 <= below_unit && a2 >= -below_unit && abs_a1 - a2 <= below_unit;
}

// Rounds half away from zero, as std::round, for -2^31 < x < 2^31: the conversion truncates toward zero, and x minus
// its integer part is exact in double, so comparing the fraction with 0.5 is exact
inline int32_t round_to_int32(double x) {
  int32_t i = static_cast<int32_t>(x);
  const double fraction = x - static_cast<double>(i);
  if (fraction >= 0.5) {
    i++;
  } else if (fraction <= -0.5) {
    i--;
  }
  return i;
}

// The same triangle in double precision, for a format whose factor for a1 or a2 is not 1, -1, 0.5 or -0.5 (the plain
// value is then not a whole number), compared without dividing; see docs/FILTERS.md#fixed-point
inline bool rounded_stable(double a1_scaled, double a2_scaled, double unit) {
  const double abs_a1 = a1_scaled < 0.0 ? -a1_scaled : a1_scaled;
  return a2_scaled < unit && a2_scaled > -unit && abs_a1 < unit + a2_scaled;
}

}  // namespace micro_dsp::internal
