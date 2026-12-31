// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// pack_biquad() against a plain reference written for the test, in double precision throughout, with the same rounding
// that keeps the sums (pack_reference::reference_keep_sums): the same result, numerator scale and bytes, for the
// built-in formats and formats of other layouts (scale, factors of +-2^k, byte order, padding, write order), both
// forms of a1 and a2, and inputs at rounding ties, at the edges of the range, at the stability boundary, tiny, and not
// finite. The library packs in double precision as the reference does, so they agree everywhere; the tolerances
// below (a value within TIE_LSB of half way, worked out in long double; a scaled numerator judged by the library's own
// scale) are kept as a check.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include "micro_dsp_formats.h"
#include "pack_reference.h"
using namespace micro_dsp;
using pack_reference::largest_of;
using pack_reference::reference;
using pack_reference::unit_of;

static constexpr long double TIE_LSB = 1e-6L;

// |x| is within TIE_LSB of a whole number plus one half
static bool near_tie(long double x) {
  const long double m = x < 0 ? -x : x;
  const long double fraction = m - std::floor(m);
  return std::fabs(fraction - 0.5L) < TIE_LSB;
}

static long double factor_of(const BiquadFormat &f, Coefficient c) {
  return c == Coefficient::COEFFICIENT_B0   ? f.multiply_by.b0
         : c == Coefficient::COEFFICIENT_B1 ? f.multiply_by.b1
         : c == Coefficient::COEFFICIENT_B2 ? f.multiply_by.b2
         : c == Coefficient::COEFFICIENT_A1 ? f.multiply_by.a1
                                            : f.multiply_by.a2;
}
static long double value_of(const Biquad &b, Coefficient c) {
  return c == Coefficient::COEFFICIENT_B0   ? b.b0
         : c == Coefficient::COEFFICIENT_B1 ? b.b1
         : c == Coefficient::COEFFICIENT_B2 ? b.b2
         : c == Coefficient::COEFFICIENT_A1 ? b.a1
                                            : b.a2;
}

// The words stored at each write position, from the bytes
static void words_of(const BiquadFormat &f, const uint8_t *bytes, long long (&words)[5]) {
  const unsigned value_bytes = (f.integer_bits + f.fraction_bits + 7) / 8, length = f.coefficient_length_bytes;
  const unsigned first = f.padding == Padding::PADDING_BEFORE ? length - value_bytes : 0;
  for (int i = 0; i < 5; i++) {
    unsigned long long w = 0;
    for (unsigned j = 0; j < value_bytes; j++)
      w = (w << 8) | bytes[i * length + (f.endian == Endian::ENDIAN_BIG ? first + j : first + value_bytes - 1 - j)];
    long long v = static_cast<long long>(w);
    if ((w >> (8 * value_bytes - 1)) & 1)
      v -= 1LL << (8 * value_bytes);
    words[i] = v;
  }
}

// Whether a value that decides a word is at a rounding tie: a word on its own, the a side's sum, or the numerator's
// target (with the a words of either result)
// (or else, with exact_right set, whether the library's numerator sum is within its own precision of the long double
// target: where 1 + a1 + a2 is tiny, the reference's double sum and the library's values, held to 2^-30 of a word,
// move the target by a word or more; the library's allowance is half a word plus the target times 2^-28 over the
// denominator in words)
static bool at_a_tie(const BiquadFormat &f, const Biquad &b, ASign form, const uint8_t *x, const uint8_t *y,
                     bool &exact_right) {
  exact_right = false;
  const long double unit =
      f.scale == Scale::SCALE_POWER_OF_TWO
          ? std::ldexp(1.0L, f.fraction_bits)
          : (std::ldexp(1.0L, f.integer_bits + f.fraction_bits - 1) - 1.0L) / std::ldexp(1.0L, f.integer_bits - 1);
  long double v[5];
  int at[5] = {};
  for (int i = 0; i < 5; i++) {
    const Coefficient c = f.write_order[i];
    const bool a = c == Coefficient::COEFFICIENT_A1 || c == Coefficient::COEFFICIENT_A2;
    v[i] = value_of(b, c) * factor_of(f, c) * unit * (a && form == ASign::A_SIGN_NEGATED ? -1.0L : 1.0L);
    at[static_cast<int>(c)] = i;
    if (near_tie(v[i]))
      return true;
  }
  const int b0 = at[0], b1 = at[1], b2 = at[2], a1 = at[3], a2 = at[4];
  if (near_tie(v[a1] + v[a2]))
    return true;
  // the plain denominator 1 + a1 + a2 and the written one, in words: the unit times |factor|, plus the a side's sum in
  // the standard sign
  const long double fa = factor_of(f, Coefficient::COEFFICIENT_A1), sign_a = fa < 0 ? -1.0L : 1.0L;
  const long double denominator = std::fabs(fa) * unit + sign_a * (v[a1] + v[a2]);
  long long sums[2] = {};
  long double library_target = 0.0L;
  for (int k = 0; k < 2; k++) {
    long long w[5];
    words_of(f, k == 0 ? x : y, w);
    const long double written = std::fabs(fa) * unit + sign_a * static_cast<long double>(w[a1] + w[a2]);
    const long double t = denominator != 0.0L ? (v[b0] + v[b1] + v[b2]) * written / denominator : 0.0L;
    if (denominator != 0.0L && near_tie(t))
      return true;
    if (k == 0)
      library_target = t;
    sums[k] = w[b0] + w[b1] + w[b2];
  }
  exact_right = denominator > 0.0L && std::fabs(static_cast<long double>(sums[0]) - library_target) <=
                                          0.5L + std::fabs(library_target) * std::ldexp(1.0L, -28) / denominator;
  return false;
}

// A scaled numerator judged by the library's own scale: the a words the reference's, b0 and b2 each the rounding of
// its value times the scale, b1 that or the numerator's sum the rounding of its target (rounding that keeps the sums),
// all within TIE_LSB, and the scale within 2^-40 of the reference's
static bool scaled_right(const BiquadFormat &f, const Biquad &b, ASign form, const uint8_t *x, const uint8_t *y,
                         double scale, double reference_scale) {
  if (!(std::fabs(scale / reference_scale - 1.0) <= std::ldexp(1.0, -40)))
    return false;
  const long double unit =
      f.scale == Scale::SCALE_POWER_OF_TWO
          ? std::ldexp(1.0L, f.fraction_bits)
          : (std::ldexp(1.0L, f.integer_bits + f.fraction_bits - 1) - 1.0L) / std::ldexp(1.0L, f.integer_bits - 1);
  long double v[5];
  int at[5] = {};
  for (int i = 0; i < 5; i++) {
    const Coefficient c = f.write_order[i];
    const bool a = c == Coefficient::COEFFICIENT_A1 || c == Coefficient::COEFFICIENT_A2;
    v[i] = value_of(b, c) * factor_of(f, c) * unit * (a ? (form == ASign::A_SIGN_NEGATED ? -1.0L : 1.0L) : scale);
    at[static_cast<int>(c)] = i;
  }
  const int b0 = at[0], b1 = at[1], b2 = at[2], a1 = at[3], a2 = at[4];
  long long wx[5], wy[5];
  words_of(f, x, wx);
  words_of(f, y, wy);
  const auto rounds = [](long long word, long double value) { return std::fabs(word - value) <= 0.5L + TIE_LSB; };
  if (wx[a1] != wy[a1] || wx[a2] != wy[a2] || !rounds(wx[b0], v[b0]) || !rounds(wx[b2], v[b2]))
    return false;
  if (rounds(wx[b1], v[b1]))
    return true;
  const long double fa = factor_of(f, Coefficient::COEFFICIENT_A1), sign_a = fa < 0 ? -1.0L : 1.0L;
  const long double denominator = std::fabs(fa) * unit + sign_a * (v[a1] + v[a2]);
  const long double written = std::fabs(fa) * unit + sign_a * static_cast<long double>(wx[a1] + wx[a2]);
  // within the library's precision of the target (see at_a_tie(): a tiny 1 + a1 + a2 moves it)
  const long double target = (v[b0] + v[b1] + v[b2]) * written / denominator;
  return denominator > 0.0L && std::fabs(static_cast<long double>(wx[b0] + wx[b1] + wx[b2]) - target) <=
                                   0.5L + TIE_LSB + std::fabs(target) * std::ldexp(1.0L, -28) / denominator;
}

static constexpr Coefficient ORDER_A[5] = {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
                                           Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1,
                                           Coefficient::COEFFICIENT_A2};
static constexpr Coefficient ORDER_B[5] = {Coefficient::COEFFICIENT_A1, Coefficient::COEFFICIENT_A2,
                                           Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
                                           Coefficient::COEFFICIENT_B2};

static constexpr BiquadFormat FORMATS[] = {
    TI_TAS58XX_EQ_FORMAT,
    TI_TAS57XX_EQ_FORMAT,
    TI_TAS57XX_BASS_ENHANCER_FORMAT,
    TI_AIC32X4_EQ_FORMAT,
    BiquadFormat{"test", "test", 2, 14, Scale::SCALE_POWER_OF_TWO, 2, Padding::PADDING_NONE, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, 1, 1}, ORDER_A},
    BiquadFormat{"test", "test", 3, 21, Scale::SCALE_POWER_OF_TWO, 4, Padding::PADDING_BEFORE, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_STRICT, Biquad{1, 1, 1, -1, -1}, ORDER_B},
    BiquadFormat{"test", "test", 4, 20, Scale::SCALE_FULL_SCALE, 8, Padding::PADDING_AFTER, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{.25, 4, .5, -.5, 2}, ORDER_B},
    BiquadFormat{"test", "test", 1, 31, Scale::SCALE_POWER_OF_TWO, 4, Padding::PADDING_NONE, Endian::ENDIAN_BIG,
                 Overflow::OVERFLOW_STRICT, Biquad{-1, -.5, -1, .5, 2}, ORDER_A},
    BiquadFormat{"test", "test", 16, 16, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_NONE, Endian::ENDIAN_BIG,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, -.5, -1}, ORDER_A},
    BiquadFormat{"test", "test", 1, 15, Scale::SCALE_FULL_SCALE, 3, Padding::PADDING_BEFORE, Endian::ENDIAN_BIG,
                 Overflow::OVERFLOW_STRICT, Biquad{1, 1, 1, -1, -1}, ORDER_A},
    BiquadFormat{"test", "test", 8, 24, Scale::SCALE_POWER_OF_TWO, 5, Padding::PADDING_AFTER, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, -1, 1, 1, -1}, ORDER_B},
};

int main() {
  std::mt19937_64 rng(4242);
  std::uniform_real_distribution<double> uni(-1.0, 1.0);
  const double inf = std::numeric_limits<double>::infinity();
  const double special[] = {0.0,
                            -0.0,
                            1.0,
                            -1.0,
                            15.9,
                            -16.0,
                            1e-9,
                            1e300,
                            -1e300,
                            inf,
                            -inf,
                            std::nan(""),
                            5e-324,
                            0.49999999999999994,
                            1e15,
                            4503599627370496.0,
                            -4503599627370497.0};
  long n = 0, stored = 0, bad = 0, ties = 0, reference_off = 0, scaled = 0;
  for (const BiquadFormat &f : FORMATS) {
    const double unit = unit_of(f), largest = largest_of(f);
    for (int trial = 0; trial < 150000; trial++) {
      const double span = trial % 7 == 0 ? 40.0 : trial % 3 == 0 ? 4.0 : 1.5;
      double c[5] = {uni(rng) * span, uni(rng) * span, uni(rng) * span, uni(rng) * 2.0, uni(rng) * 1.2};
      const int kind = trial % 13;
      const int which = static_cast<int>(rng() % 5);
      if (kind == 1) {
        c[which] = special[rng() % (sizeof special / sizeof special[0])];
      } else if (kind == 2 || kind == 3) {  // a rounding tie, or a value next to it
        const double tie = (std::floor(uni(rng) * 1000.0) + 0.5) / unit;
        c[which] = kind == 2 ? tie : std::nextafter(tie, (rng() & 1) ? 1e9 : -1e9);
      } else if (kind == 4 || kind == 5) {  // the edge of the range
        const double edge = (largest + (static_cast<int>(rng() % 5) - 2) * 0.25) / unit;
        const double v = (rng() & 1) ? edge : -edge - 1.0 / unit;
        c[which] = kind == 4 ? v : std::nextafter(v, (rng() & 1) ? 1e9 : -1e9);
      } else if (kind == 6) {  // the stability boundary: |a2| near 1, |a1| near 1 + a2
        const double a2 = ((rng() & 1) ? 1.0 : -1.0) * (1.0 - std::ldexp(1.0, -static_cast<int>(rng() % 40)));
        c[4] = a2;
        c[3] =
            ((rng() & 1) ? 1.0 : -1.0) * (1.0 + a2) * (1.0 + uni(rng) * std::ldexp(1.0, -static_cast<int>(rng() % 40)));
      } else if (kind == 7) {  // tiny values
        c[which] = uni(rng) * std::ldexp(1.0, -static_cast<int>(rng() % 60));
      }
      const Biquad b{c[0], c[1], c[2], c[3], c[4]};
      for (const ASign form : {ASign::A_SIGN_STANDARD, ASign::A_SIGN_NEGATED}) {
        uint8_t x[MAX_PACKED_BIQUAD_BYTES], y[MAX_PACKED_BIQUAD_BYTES];
        std::memset(x, 0xA5, sizeof x);
        std::memset(y, 0xA5, sizeof y);
        const PackResult rx = pack_biquad(f, b, form, x), ry = pack_reference::reference_keep_sums(f, b, y, form);
        n++;
        stored += rx.ok;
        if (rx.ok != ry.ok || rx.bytes_written != ry.bytes_written ||
            std::memcmp(&rx.numerator_scale, &ry.numerator_scale, 8) != 0 || std::memcmp(x, y, sizeof x) != 0) {
          // at a tie the double reference can also scale a numerator, or fail, that the exact value lets fit
          bool exact_right;
          if (at_a_tie(f, b, form, x, y, exact_right)) {
            ties++;
            continue;
          }
          if (exact_right && rx.ok && ry.ok) {
            reference_off++;
            continue;
          }
          // (a scale of 1 is the library's when the float nearest below 1, 1 - 2^-24, is more than the numerator
          // needs: its words are then the rounding of the values, the largest within half a word of the range)
          if (rx.ok && ry.ok && (rx.numerator_scale != 1.0 || ry.numerator_scale != 1.0) &&
              scaled_right(f, b, form, x, y, rx.numerator_scale, ry.numerator_scale)) {
            scaled++;
            continue;
          }
          bad++;
          if (bad <= 6) {
            std::printf("  format %d form %d kind %d: {%.17g, %.17g, %.17g, %.17g, %.17g} library ok %d scale %.17g, "
                        "reference ok %d scale %.17g\n",
                        static_cast<int>(&f - FORMATS), static_cast<int>(form), kind, c[0], c[1], c[2], c[3], c[4],
                        rx.ok, rx.numerator_scale, ry.ok, ry.numerator_scale);
            for (unsigned i = 0; i < 5 * f.coefficient_length_bytes; i++)
              if (x[i] != y[i])
                std::printf("    byte %u: library %02X reference %02X\n", i, x[i], y[i]);
          }
        }
      }
    }
  }
  std::printf("pack_biquad against the double precision reference: %ld packs (%ld stored), %ld differ (and %ld at a "
              "rounding tie, within %Lg LSB, rounded from the exact value; %ld where 1 + a1 + a2 is tiny and the "
              "library's numerator sum is within its precision of the long double target; %ld scaled, judged by the "
              "library's own scale)\n",
              n, stored, bad, ties, TIE_LSB, reference_off, scaled);
  return bad == 0 && stored > 0 ? 0 : 1;
}
