// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The library's mathematical constants against std::numbers, bit for bit: each literal
// value the library once wrote out, and each value derived from one, must be the same double (or float) as the
// std::numbers form that replaces it. A constant that differs keeps its literal
#include <bit>
#include <cstdint>
#include <cstdio>
#include <numbers>

#include "micro_dsp.h"

static int failures = 0;

static void same(const char *name, double literal, double from_numbers) {
  const bool ok = std::bit_cast<uint64_t>(literal) == std::bit_cast<uint64_t>(from_numbers);
  std::printf("%-26s %-5s %.20g %.20g\n", name, ok ? "same" : "DIFF", literal, from_numbers);
  failures += ok ? 0 : 1;
}

static void same_f(const char *name, float literal, float from_numbers) {
  const bool ok = std::bit_cast<uint32_t>(literal) == std::bit_cast<uint32_t>(from_numbers);
  std::printf("%-26s %-5s %.12g %.12g\n", name, ok ? "same" : "DIFF", literal, from_numbers);
  failures += ok ? 0 : 1;
}

int main() {
  using std::numbers::inv_sqrt3, std::numbers::ln10, std::numbers::ln2, std::numbers::pi, std::numbers::sqrt2;
  // the literal values the library once wrote out
  same("PI", 3.14159265358979323846, pi);
  same("LN2", 0.69314718055994530942, ln2);
  same("SQRT1_2 (1 / sqrt 2)", 0.70710678118654752440, sqrt2 / 2.0);
  same("INV_SQRT3", 0.57735026918962576451, inv_sqrt3);
  same("TWO_PI", 2.0 * 3.14159265358979323846, 2.0 * pi);
  same("HALF_LN2", 0.5 * 0.69314718055994530942, 0.5 * ln2);
  same_f("PI_F", static_cast<float>(3.14159265358979323846), std::numbers::pi_v<float>);
  same_f("LN10_DIV_10_F", 0.23025850929940456840f, static_cast<float>(ln10 / 10.0));
  same_f("LN10_DIV_20_F", 0.11512925464970228420f, static_cast<float>(ln10 / 20.0));
  same_f("LN10_DIV_40_F", 0.05756462732485114210f, static_cast<float>(ln10 / 40.0));
  same_f("LN10_DIV_80_F", 0.02878231366242557105f, static_cast<float>(ln10 / 80.0));
  same_f("Q_SHELF (1 / sqrt 2)", static_cast<float>(0.70710678118654752440), static_cast<float>(sqrt2 / 2.0));
  // the library's constants as built now must still be those values
  same("internal::PI_RAD", micro_dsp::internal::PI_RAD, pi);
  same("internal::LN2", micro_dsp::internal::LN2, ln2);
  same("internal::SQRT1_2", micro_dsp::internal::SQRT1_2, sqrt2 / 2.0);
  same("internal::INV_SQRT3", micro_dsp::internal::INV_SQRT3, inv_sqrt3);
  // not the same (one bit): these keep their literals in the library
  std::printf(
      "kept as literals: LN10_DIV_20 %s, TEN_DIV_LN10 %s\n",
      std::bit_cast<uint64_t>(0.11512925464970228420) == std::bit_cast<uint64_t>(ln10 / 20.0) ? "same" : "differs",
      std::bit_cast<uint64_t>(4.34294481903251827651) == std::bit_cast<uint64_t>(10.0 / ln10) ? "same" : "differs");
  std::printf("constants: %s (%d different)\n", failures == 0 ? "all the same" : "SOME DIFFER", failures);
  return failures == 0 ? 0 : 1;
}
