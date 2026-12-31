// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// BiquadFormat's constructor works out the constants pack_biquad() uses. For a constexpr format that is at compile
// time, for a format built at run time on the chip: both must give exactly the same result, for the built-in formats
// and for formats of other layouts (byte order, padding, length, scale, factors, write order), both forms of a1 and
// a2, and inputs that do not fit or are not numbers. A format that is not valid is refused at run time (pack_biquad()
// fails and writes nothing); declared constexpr it does not compile (test/run.sh checks that).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>
#include "micro_dsp_formats.h"
using namespace micro_dsp;

static_assert(TI_TAS58XX_EQ_FORMAT.constants.valid && TI_TAS57XX_EQ_FORMAT.constants.valid &&
                  TI_TAS57XX_BASS_ENHANCER_FORMAT.constants.valid && TI_AIC32X4_EQ_FORMAT.constants.valid,
              "the built-in formats are valid");

static constexpr Coefficient ORDER_A[5] = {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
                                           Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1,
                                           Coefficient::COEFFICIENT_A2};
static constexpr Coefficient ORDER_B[5] = {Coefficient::COEFFICIENT_A1, Coefficient::COEFFICIENT_A2,
                                           Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
                                           Coefficient::COEFFICIENT_B2};

// the formats, their constants worked out at compile time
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
};

static volatile int zero = 0;  // keeps the copies below from being worked out at compile time

// the same fields, the constants worked out at run time
static BiquadFormat at_run_time(const BiquadFormat &f) {
  return BiquadFormat{f.chip_family,
                      f.processing_block,
                      static_cast<uint8_t>(f.integer_bits + zero),
                      f.fraction_bits,
                      f.scale,
                      f.coefficient_length_bytes,
                      f.padding,
                      f.endian,
                      f.overflow,
                      f.multiply_by,
                      f.write_order};
}

int main() {
  std::mt19937_64 rng(12345);
  std::uniform_real_distribution<double> unit(-1.0, 1.0);
  const double special[] = {
      0.0, -0.0, 1.0, -1.0, 15.9, -16.0, 1e-9, 1e300, std::numeric_limits<double>::infinity(), std::nan("")};
  long n = 0, bad = 0, ok = 0;
  for (const BiquadFormat &compiled : FORMATS) {
    const BiquadFormat built = at_run_time(compiled);
    for (int trial = 0; trial < 100000; trial++) {
      const double span = trial % 7 == 0 ? 40.0 : trial % 3 == 0 ? 4.0 : 1.5;
      double c[5] = {unit(rng) * span, unit(rng) * span, unit(rng) * span, unit(rng) * 2.0, unit(rng) * 1.2};
      if (trial % 11 == 0)
        c[rng() % 5] = special[rng() % 10];
      const Biquad b{c[0], c[1], c[2], c[3], c[4]};
      for (const ASign form : {ASign::A_SIGN_STANDARD, ASign::A_SIGN_NEGATED}) {
        uint8_t x[MAX_PACKED_BIQUAD_BYTES], y[MAX_PACKED_BIQUAD_BYTES];
        memset(x, 0xA5, sizeof x);
        memset(y, 0xA5, sizeof y);
        const PackResult rx = pack_biquad(compiled, b, form, x), ry = pack_biquad(built, b, form, y);
        n++;
        ok += rx.ok;
        if (rx.ok != ry.ok || rx.bytes_written != ry.bytes_written ||
            memcmp(&rx.numerator_scale, &ry.numerator_scale, 8) != 0 || memcmp(x, y, sizeof x) != 0)
          bad++;
      }
    }
  }
  printf("format constants: %ld packs (%ld stored), compile time against run time: %ld differ\n", n, ok, bad);

  // formats that are not valid, built at run time: a number of 33 bits or with no integer bit, write_order naming a
  // coefficient twice (or one not in the enum), a factor of 0, not a number or infinite, one that is not a power of
  // two (3, 0.75) and one beyond 2^-8 to 2^8
  const Coefficient twice[5] = {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2,
                                Coefficient::COEFFICIENT_A1, Coefficient::COEFFICIENT_B0};
  const Coefficient outside[5] = {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2,
                                  Coefficient::COEFFICIENT_A1, static_cast<Coefficient>(7)};
  const double inf = std::numeric_limits<double>::infinity();
  const std::vector<BiquadFormat> invalid = {
      {"x", "y", static_cast<uint8_t>(9 + zero), 24, Scale::SCALE_POWER_OF_TWO, 3, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, 1, 1}, ORDER_A},
      {"x", "y", static_cast<uint8_t>(zero), 24, Scale::SCALE_POWER_OF_TWO, 3, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, 1, 1}, ORDER_A},
      {"x", "y", static_cast<uint8_t>(5 + zero), 27, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, -1, -1}, twice},
      {"x", "y", static_cast<uint8_t>(5 + zero), 27, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, -1, -1}, outside},
      {"x", "y", static_cast<uint8_t>(5 + zero), 27, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 0, 1, -1, -1}, ORDER_A},
      {"x", "y", static_cast<uint8_t>(1 + zero), 23, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_AFTER,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_STRICT, Biquad{1, 1, 1, -1, std::nan("")}, ORDER_A},
      {"x", "y", static_cast<uint8_t>(2 + zero), 14, Scale::SCALE_POWER_OF_TWO, 2, Padding::PADDING_NONE,
       Endian::ENDIAN_LITTLE, Overflow::OVERFLOW_STRICT, Biquad{inf, 1, 1, 1, 1}, ORDER_B},
      {"x", "y", static_cast<uint8_t>(5 + zero), 27, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 3, 1, -1, -1}, ORDER_A},
      {"x", "y", static_cast<uint8_t>(4 + zero), 20, Scale::SCALE_FULL_SCALE, 8, Padding::PADDING_AFTER,
       Endian::ENDIAN_LITTLE, Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{.25, 4, .5, -.5, 0.75}, ORDER_B},
      {"x", "y", static_cast<uint8_t>(5 + zero), 27, Scale::SCALE_POWER_OF_TWO, 4, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_STRICT, Biquad{1, 1, 1, 512, 1}, ORDER_A},
      {"x", "y", static_cast<uint8_t>(5 + zero), 27, Scale::SCALE_POWER_OF_TWO, 4, Padding::PADDING_NONE,
       Endian::ENDIAN_BIG, Overflow::OVERFLOW_STRICT, Biquad{1, 1, 0x1p-9, 1, 1}, ORDER_A},
  };
  long refused = 0;
  for (const BiquadFormat &f : invalid) {
    uint8_t x[MAX_PACKED_BIQUAD_BYTES];
    memset(x, 0xA5, sizeof x);
    const PackResult r = pack_biquad(f, Biquad{0.5, 0.1, 0.2, -0.3, 0.1}, x);
    bool untouched = true;
    for (uint8_t byte : x)
      untouched = untouched && byte == 0xA5;
    refused += !f.constants.valid && !r.ok && r.bytes_written == 0 && untouched;
  }
  const long expected = static_cast<long>(invalid.size());
  printf("formats that are not valid: %ld of %ld refused\n", refused, expected);
  return bad == 0 && ok > 0 && refused == expected ? 0 : 1;
}
