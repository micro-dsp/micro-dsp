// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Internal: shared by the sources (finite(), the double sine and cosine), and the inlining macros
#pragma once

#include <cstdint>
#include <limits>
#if __has_include(<bit>)
#include <bit>
#endif
#ifndef __cpp_lib_bit_cast
#include <cstring>
#endif

// MICRO_DSP_ALWAYS_INLINE: small functions on hot paths; MICRO_DSP_NOINLINE: kept as a call where the
// compiler would copy software floating point into each caller
#if defined(__GNUC__)
#define MICRO_DSP_ALWAYS_INLINE inline __attribute__((always_inline))
#define MICRO_DSP_NOINLINE __attribute__((noinline))
#else
#define MICRO_DSP_ALWAYS_INLINE inline
#define MICRO_DSP_NOINLINE
#endif

namespace micro_dsp::internal {

// For manipulating high 32 bits of an IEEE 754 double: the sign (bit 31),
// exponent (11 bits from bit 20, biased by 1023) and top 20 of mantissa's 52 bits, leading 1 not stored
inline constexpr int32_t ABS_MASK = 0x7fffffff;  // the high word without its sign
inline constexpr int EXPONENT_SHIFT = 20;
inline constexpr int32_t EXPONENT_MASK = 0x7ff;  // all ones: infinity or not a number

// Bits of a double, and a double from its bits (std::bit_cast: two register moves, no memcpy call)
// A standard library without it copies with memcpy, which the compiler turns into moves
#ifdef __cpp_lib_bit_cast
MICRO_DSP_ALWAYS_INLINE uint64_t bits_of(double x) { return std::bit_cast<uint64_t>(x); }
MICRO_DSP_ALWAYS_INLINE double double_of(uint64_t bits) { return std::bit_cast<double>(bits); }
#else
MICRO_DSP_ALWAYS_INLINE uint64_t bits_of(double x) {
  uint64_t bits;
  std::memcpy(&bits, &x, sizeof bits);
  return bits;
}
MICRO_DSP_ALWAYS_INLINE double double_of(uint64_t bits) {
  double x;
  std::memcpy(&x, &bits, sizeof x);
  return x;
}
#endif

// Get high 32 bits of a double, and a double from its high 32 bits with the low 32 bits 0 (fdlibm's __HI)
MICRO_DSP_ALWAYS_INLINE int32_t high_word(double x) { return static_cast<int32_t>(bits_of(x) >> 32); }
MICRO_DSP_ALWAYS_INLINE double from_high_word(int32_t high) {
  return double_of(static_cast<uint64_t>(static_cast<uint32_t>(high)) << 32);
}
// x with its high 32 bits replaced by high, its low 32 bits kept (fdlibm's SET_HIGH_WORD)
MICRO_DSP_ALWAYS_INLINE double with_high_word(double x, int32_t high) {
  return double_of((static_cast<uint64_t>(static_cast<uint32_t>(high)) << 32) | (bits_of(x) & 0xffffffffu));
}

// x rounded half away from zero, as std::round, the conversion truncates toward zero
// x minus its integer part is exact in a double, so comparing it with 0.5 is exact
MICRO_DSP_ALWAYS_INLINE int32_t round_half_away(double x) {
  int32_t i = static_cast<int32_t>(x);
  const double fraction = x - static_cast<double>(i);
  if (fraction >= 0.5) {
    i++;
  } else if (fraction <= -0.5) {
    i--;
  }
  return i;
}

// True for a number that is neither infinite nor NaN, from the high word's exponent bits
// just a few instructions on ESP32 versus std::isfinite's 24 and a call
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559, "finite() needs IEEE 754 doubles");
inline bool finite(double x) { return ((high_word(x) >> EXPONENT_SHIFT) & EXPONENT_MASK) != EXPONENT_MASK; }

// True for a NaN: exponent all ones and a mantissa that is not 0 (bits, so -ffast-math cannot fold it away)
inline bool is_nan(double x) { return (bits_of(x) & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL; }

// Range tests that decide NaN and infinity from the bits, then compare real numbers; see docs/FILTERS.md#nan
inline bool positive(double x) { return finite(x) && x > 0.0; }
inline bool between(double x, double low, double high) { return finite(x) && x > low && x < high; }
inline bool within(double x, double low, double high) { return finite(x) && x >= low && x <= high; }

}  // namespace micro_dsp::internal
