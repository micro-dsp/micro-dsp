// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me
//
// The kernels and the argument reduction below are from fdlibm (k_sin.c 1.3, k_cos.c 1.3, e_rem_pio2.c 1.4,
// s_sin.c / s_cos.c 1.3, http://www.netlib.org/fdlibm/), under this notice:
// ====================================================
// Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
//
// Developed at SunSoft, a Sun Microsystems, Inc. business.
// Permission to use, copy, modify, and distribute this
// software is freely granted, provided that this notice
// is preserved.
// ====================================================

// Internal, not part of the API: fdlibm's sin and cos for 0 < x <= pi only, without the large argument reduction;
// bit for bit std::sin and std::cos on the ESP32; see docs/FILTERS.md#sine-and-cosine
#pragma once

#include <cstdint>

#include "fixed_point.h"

namespace micro_dsp::internal {

// fdlibm's thresholds, as the high word of |x|
inline constexpr int32_t HI_TINY = 0x3e400000;     // 2^-27: below it sin x = x and cos x = 1 in double precision
inline constexpr int32_t HI_0_3 = 0x3FD33333;      // 0.3
inline constexpr int32_t HI_0_78125 = 0x3fe90000;  // 0.78125
inline constexpr int32_t HI_PI_4 = 0x3fe921fb;     // pi / 4
inline constexpr int32_t HI_PI_2 = 0x3FF921FB;     // pi / 2
inline constexpr int32_t HI_3_PI_4 = 0x4002d97c;   // 3 pi / 4
inline constexpr int32_t HI_PI = 0x400921FB;       // pi

// sin(x + y) for |x| <= pi / 4, y the tail of x (k_sin.c); with_tail false: y is 0
inline double kernel_sin(double x, double y, bool with_tail) {
  static constexpr double S1 = -1.66666666666666324348e-01;  // 0xBFC55555, 0x55555549
  static constexpr double S2 = 8.33333333332248946124e-03;   // 0x3F811111, 0x1110F8A6
  static constexpr double S3 = -1.98412698298579493134e-04;  // 0xBF2A01A0, 0x19C161D5
  static constexpr double S4 = 2.75573137070700676789e-06;   // 0x3EC71DE3, 0x57B1FE7D
  static constexpr double S5 = -2.50507602534068634195e-08;  // 0xBE5AE5E6, 0x8A2B9CEB
  static constexpr double S6 = 1.58969099521155010221e-10;   // 0x3DE5D93A, 0x5ACFD57C
  if ((high_word(x) & ABS_MASK) < HI_TINY)
    return x;  // |x| < 2^-27
  const double z = x * x;
  const double v = z * x;
  const double r = S2 + z * (S3 + z * (S4 + z * (S5 + z * S6)));
  if (!with_tail)
    return x + v * (S1 + z * r);
  return x - ((z * (0.5 * y - v * r) - y) - v * S1);
}

// cos(x + y) for |x| <= pi / 4, y the tail of x (k_cos.c)
inline double kernel_cos(double x, double y) {
  static constexpr double C1 = 4.16666666666666019037e-02;   // 0x3FA55555, 0x5555554C
  static constexpr double C2 = -1.38888888888741095749e-03;  // 0xBF56C16C, 0x16C15177
  static constexpr double C3 = 2.48015872894767294178e-05;   // 0x3EFA01A0, 0x19CB1590
  static constexpr double C4 = -2.75573143513906633035e-07;  // 0xBE927E4F, 0x809C52AD
  static constexpr double C5 = 2.08757232129817482790e-09;   // 0x3E21EE9E, 0xBDB4B1C4
  static constexpr double C6 = -1.13596475577881948265e-11;  // 0xBDA8FAE9, 0xBE8838D4
  const int32_t ix = high_word(x) & ABS_MASK;
  if (ix < HI_TINY)
    return 1.0;  // |x| < 2^-27
  const double z = x * x;
  const double r = z * (C1 + z * (C2 + z * (C3 + z * (C4 + z * (C5 + z * C6)))));
  if (ix < HI_0_3)
    return 1.0 - (0.5 * z - (z * r - x * y));  // |x| < 0.3
  // 0.28125 above 0.78125, else x / 4 (the exponent 2 lower)
  const double qx = ix > HI_0_78125 ? 0.28125 : from_high_word(ix - (2 << EXPONENT_SHIFT));
  const double hz = 0.5 * z - qx;
  const double a = 1.0 - qx;
  return a - (hz - (z * r - x * y));
}

// x - n pi / 2 = y0 + y1 for pi / 4 < x <= pi (e_rem_pio2.c, the paths for positive x below 2^19 pi / 2); returns n
inline int reduce_pi_2(double x, double &y0, double &y1) {
  static constexpr double INVPIO2 = 6.36619772367581382433e-01;  // 0x3FE45F30, 0x6DC9C883: 2 / pi
  static constexpr double PIO2_1 = 1.57079632673412561417e+00;   // 0x3FF921FB, 0x54400000: first 33 bits of pi / 2
  static constexpr double PIO2_1T = 6.07710050650619224932e-11;  // 0x3DD0B461, 0x1A626331: pi / 2 - PIO2_1
  static constexpr double PIO2_2 = 6.07710050630396597660e-11;   // 0x3DD0B461, 0x1A600000: second 33 bits
  static constexpr double PIO2_2T = 2.02226624879595063154e-21;  // 0x3BA3198A, 0x2E037073: pi / 2 - (PIO2_1 + PIO2_2)
  static constexpr double PIO2_3 = 2.02226624871116645580e-21;   // 0x3BA3198A, 0x2E000000: third 33 bits
  static constexpr double PIO2_3T = 8.47842766036889956997e-32;  // 0x397B839A, 0x252049C1: the rest
  const int32_t ix = high_word(x);
  if (ix < HI_3_PI_4) {  // x < 3 pi / 4: n = 1
    double z = x - PIO2_1;
    if (ix != HI_PI_2) {  // 33 + 53 bits of pi are enough
      y0 = z - PIO2_1T;
      y1 = (z - y0) - PIO2_1T;
    } else {  // near pi / 2: 33 + 33 + 53 bits
      z -= PIO2_2;
      y0 = z - PIO2_2T;
      y1 = (z - y0) - PIO2_2T;
    }
    return 1;
  }
  // x is positive here, so adding 0.5 and truncating rounds to nearest (fdlibm's own step)
  const int n = static_cast<int>(x * INVPIO2 + 0.5);  // NOLINT(bugprone-incorrect-roundings)
  const double fn = static_cast<double>(n);
  double r = x - fn * PIO2_1;
  double w = fn * PIO2_1T;
  y0 = r - w;
  // fdlibm's quick check: no cancellation unless x's high word is that of n pi / 2 (its table npio2_hw, entries 1 and
  // 2; a larger n, above the documented range, takes the full check)
  if (!((n == 1 && ix != HI_PI_2) || (n == 2 && ix != HI_PI))) {  // NOLINT(readability-simplify-boolean-expr)
    const int32_t j = ix >> EXPONENT_SHIFT;
    int32_t i = j - ((high_word(y0) >> EXPONENT_SHIFT) & EXPONENT_MASK);
    if (i > 16) {  // 2nd iteration, good to 118 bits
      double t = r;
      w = fn * PIO2_2;
      r = t - w;
      w = fn * PIO2_2T - ((t - r) - w);
      y0 = r - w;
      i = j - ((high_word(y0) >> EXPONENT_SHIFT) & EXPONENT_MASK);
      if (i > 49) {  // 3rd iteration, 151 bits
        t = r;
        w = fn * PIO2_3;
        r = t - w;
        w = fn * PIO2_3T - ((t - r) - w);
        y0 = r - w;
      }
    }
  }
  y1 = (r - y0) - w;
  return n;
}

// sin(x) and cos(x) for 0 < x <= pi (s_sin.c, s_cos.c). With want_sin false only cos(x) is given (sin_x is set to 0),
// and the kernel the value does not need is left out
#if defined(__GNUC__)
__attribute__((noinline))
#endif
inline void sin_cos(double x, double &sin_x, double &cos_x, bool want_sin = true) {
  if ((high_word(x) & ABS_MASK) <= HI_PI_4) {  // |x| <= pi / 4: no reduction
    sin_x = want_sin ? kernel_sin(x, 0.0, false) : 0.0;
    cos_x = kernel_cos(x, 0.0);
    return;
  }
  double y0, y1;
  const int n = reduce_pi_2(x, y0, y1);
  // cos(x) is the cosine kernel for an even n and the sine kernel for an odd n
  const double s = want_sin || (n & 1) ? kernel_sin(y0, y1, true) : 0.0;
  const double c = want_sin || !(n & 1) ? kernel_cos(y0, y1) : 0.0;
  switch (n & 3) {
    case 0:
      sin_x = s;
      cos_x = c;
      break;
    case 1:
      sin_x = c;
      cos_x = -s;
      break;
    case 2:
      sin_x = -s;
      cos_x = -c;
      break;
    default:
      sin_x = -c;
      cos_x = s;
      break;
  }
}

}  // namespace micro_dsp::internal
