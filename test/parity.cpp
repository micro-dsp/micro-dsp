// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Checks design_formula_biquad().biquad (src) against the plain double precision reference written from the published
// formulas (test/reference_design.cpp, the exact filter) over a grid of every filter type: each coefficient within
// COEFFICIENT_RELATIVE of the reference's (relative to the larger of 1 and the coefficient), each side's sum (b0 + b1 +
// b2, 1 + a1 + a2: what sets a low filter's response) within SUM_RELATIVE of its own size, and the design's response
// within DESIGN_DB of the exact filter's (measured 2026-11-23: 3.7e-15, 4.2e-9, 9.1e-7 dB at worst);
// fixed_words::pack()'s words (b0, b2, a2 and the sums b0 + b1 + b2 and 1 + a1 + a2 within half a step of the design's
// own values: docs/FILTERS.md#fixed-point); and, for 5.27 (TI_TAS58XX_EQ_FORMAT) and 1.23 (TI_TAS57XX_EQ_FORMAT), the
// response of the words pack_biquad() writes against the exact filter, against rounding each word of the exact filter
// on its own (the plain rounding of each word, the numerator scaled as the library's), on the settings the format
// holds: above the frequency where range_tests finds every setting of the type within 0.1 dB at that rate
// (test/format_limits.h), and with the plain rounding within PLAIN_LIMIT_DB of the exact filter. Each setting no
// further than the plain rounding plus SETTING_MARGIN_DB, and each type's worst no further than the plain rounding's
// worst plus RESPONSE_MARGIN_DB. Then the overflow options of pack_biquad(), through fixed_words::pack() (32 bit words).
// The grid: 48 log spaced whole Hz frequencies 20 Hz to 16 kHz, gains -24 to +24 dB in 1 dB steps, 11 Q values,
// Chebyshev ripples 0.1 to 3 dB (a negative ripple is an impossible input), sample rates 32, 44.1, 48, 88.2, 96 and
// 192 kHz, both scales.
// PARITY_VERBOSE=1 lists differences.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <vector>

#include "fixed_words.h"
#include "format_limits.h"
#include "formula_design.h"
#include "micro_dsp.h"
#include "micro_dsp_formats.h"
#include "reference_design.h"

using micro_dsp::Biquad;
using micro_dsp::FilterFormula;
using micro_dsp::Overflow;
using micro_dsp::Scale;

enum class Parameter : uint8_t { Q, RIPPLE, NONE };  // what the grid varies besides frequency and gain

struct Type {
  FilterFormula type;
  const char *name;
  Parameter parameter;
};

static const Type TYPES[] = {
    {FilterFormula::FILTER_FORMULA_EQUALIZER, "equalizer", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_PEAKING, "peaking", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK, "peaking_3db_from_peak", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED, "peaking_analog_matched", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_BASS_SHELF, "bass_shelf", Parameter::NONE},
    {FilterFormula::FILTER_FORMULA_TREBLE_SHELF, "treble_shelf", Parameter::NONE},
    {FilterFormula::FILTER_FORMULA_LOW_SHELF, "low_shelf", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_HIGH_SHELF, "high_shelf", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER, "low_pass_first_order", Parameter::NONE},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER, "high_pass_first_order", Parameter::NONE},
    {FilterFormula::FILTER_FORMULA_LOW_PASS, "low_pass", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS, "high_pass", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV, "low_pass_chebyshev", Parameter::RIPPLE},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV, "high_pass_chebyshev", Parameter::RIPPLE},
    {FilterFormula::FILTER_FORMULA_NOTCH, "notch", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_NOTCH_RBJ, "notch_rbj", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_BAND_PASS, "band_pass", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ, "band_pass_rbj", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER, "all_pass_first_order", Parameter::NONE},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, "all_pass_second_order", Parameter::Q},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ, "all_pass_second_order_rbj", Parameter::Q},
};

static Biquad design_ours(const Type &type, double fs, double f, double g, double q, double ripple) {
  return micro_dsp::design_formula_biquad(fs, type.type, f, g, q, ripple).biquad;
}

static Biquad design_reference(const Type &type, double fs, double f, double g, double q, double ripple) {
  return micro_dsp::reference::design_formula_biquad(fs, type.type, f, g, q, ripple);
}

static const double QS[] = {0.5, 0.6, 0.707106781186548, 0.8, 1.0, 1.5, 2.144908, 3.0, 5.0, 10.0, 20.0};
static const double RIPPLES[] = {0.1, 0.25, 0.5, 1.0, 2.0, 3.0};
static const double SAMPLE_RATES[] = {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0};

static std::vector<double> frequencies() {
  std::vector<double> result;
  for (int i = 0; i < 48; i++)
    result.push_back(std::round(20.0 * std::pow(16000.0 / 20.0, i / 47.0)));
  return result;
}

// the design against the reference: a coefficient relative to the larger of 1 and its value, a side's sum relative to
// its own size (plus 1e-15 for a sum that is 0, as a high pass's numerator), the response in dB
static constexpr double COEFFICIENT_RELATIVE = 1e-13, SUM_RELATIVE = 1e-7, SUM_FLOOR = 1e-15, DESIGN_DB = 1e-5;
static constexpr double RESPONSE_MARGIN_DB = 0.01;  // the library's worst against the per-word rounding's worst
// a setting against the per-word rounding: the library keeps the response at 0 Hz rather than rounding b1 on its own,
// measured up to 0.233 dB over every gain step and both scales (a 20 Hz low shelf, Q 20, at 88.2 kHz)
static constexpr double SETTING_MARGIN_DB = 0.25;
static constexpr double PLAIN_LIMIT_DB = 1.0;  // settings compared: the per-word rounding within this of the exact

// The formats whose response is compared, with the frequencies below which range_tests finds a setting of the type
// more than 0.1 dB from its design once rounded (docs/FILTERS.md#lowest-frequency-limits)
struct ParityFormat {
  const micro_dsp::BiquadFormat *format;
  const char *name;
  const format_limits::Row *limits;
  size_t limit_count;
};
static const ParityFormat PARITY_FORMATS[] = {
    {&micro_dsp::TI_TAS58XX_EQ_FORMAT, "5.27", format_limits::TAS58XX_EQ, std::size(format_limits::TAS58XX_EQ)},
    {&micro_dsp::TI_TAS57XX_EQ_FORMAT, "1.23", format_limits::TAS57XX_EQ, std::size(format_limits::TAS57XX_EQ)},
};
static constexpr int FORMAT_COUNT = sizeof(PARITY_FORMATS) / sizeof(PARITY_FORMATS[0]);

static double format_limit(const ParityFormat &pf, const char *type, double fs) {
  for (size_t t = 0; t < pf.limit_count; t++)
    if (std::strcmp(pf.limits[t].type, type) == 0)
      for (int i = 0; i < 6; i++)
        if (format_limits::RATES[i] == fs)
          return pf.limits[t].hz[i];
  return 1e9;  // a type or rate without a limit is not compared
}

// The format's value of 1.0 in a word, as the library scales it
static double format_unit(const micro_dsp::BiquadFormat &f) {
  const unsigned bits = f.integer_bits + f.fraction_bits;
  return f.scale == Scale::SCALE_POWER_OF_TWO ? std::ldexp(1.0, f.fraction_bits)
                                              : (std::ldexp(1.0, bits - 1) - 1.0) / std::ldexp(1.0, f.integer_bits - 1);
}

// The filter pack_biquad() writes, read back from its bytes (b0, b1, b2 divided by the numerator scale)
static bool library_words(const micro_dsp::BiquadFormat &f, const Biquad &b, Biquad &out, double &fit) {
  uint8_t bytes[micro_dsp::MAX_PACKED_BIQUAD_BYTES];
  const micro_dsp::PackResult r = micro_dsp::pack_biquad(f, b, bytes);
  if (!r.ok)
    return false;
  const unsigned bits = f.integer_bits + f.fraction_bits, value_bytes = (bits + 7) / 8;
  const double m[5] = {f.multiply_by.b0, f.multiply_by.b1, f.multiply_by.b2, f.multiply_by.a1, f.multiply_by.a2};
  double c[5] = {0, 0, 0, 0, 0};
  for (int i = 0; i < 5; i++) {
    const uint8_t *p = bytes + i * f.coefficient_length_bytes;
    const unsigned first =
        f.padding == micro_dsp::Padding::PADDING_BEFORE ? f.coefficient_length_bytes - value_bytes : 0;
    uint32_t word = 0;
    for (unsigned k = 0; k < value_bytes; k++)
      word = word << 8 | (f.endian == micro_dsp::Endian::ENDIAN_BIG ? p[first + k] : p[first + value_bytes - 1 - k]);
    const int32_t value = static_cast<int32_t>(word << (32 - bits)) >> (32 - bits);  // sign extend
    const int which = static_cast<int>(f.write_order[i]);
    c[which] = value / format_unit(f) / m[which];
  }
  fit = r.numerator_scale;
  out = {c[0] / fit, c[1] / fit, c[2] / fit, c[3], c[4]};
  return true;
}

// Each coefficient of b rounded to the format on its own, the numerator scaled by fit as the library's
static Biquad plain_words(const micro_dsp::BiquadFormat &f, const Biquad &b, double fit) {
  const double unit = format_unit(f);
  const double m[5] = {f.multiply_by.b0, f.multiply_by.b1, f.multiply_by.b2, f.multiply_by.a1, f.multiply_by.a2};
  const double c[5] = {b.b0 * fit, b.b1 * fit, b.b2 * fit, b.a1, b.a2};
  double r[5];
  for (int k = 0; k < 5; k++)
    r[k] = std::round(c[k] * m[k] * unit) / (m[k] * unit);
  return {r[0] / fit, r[1] / fit, r[2] / fit, r[3], r[4]};
}
static constexpr double FLOOR_DB = -40.0;           // responses compared where either is above this
static const char *const WORD_NAMES[5] = {"b0", "b0+b1+b2", "b2", "a1+a2", "a2"};

// the filter the words give, standard signs (a1, a2 stored negated), the numerator scaled back by fit
template<typename Words> static Biquad words_as_biquad(const Words &w, double unit, double fit) {
  return {w.b0 / unit / fit, w.b1 / unit / fit, w.b2 / unit / fit, -w.a1 / unit, -w.a2 / unit};
}

// the largest difference in dB between the two filters' responses, from f / 16 to 16 f (within 10 Hz and Nyquist) at
// 24 points an octave, where either response is above FLOOR_DB (for the words and for the unrounded design)
static double response_difference(const Biquad &a, const Biquad &b, double fs, double f) {
  double worst = 0.0;
  const double lo = std::fmax(10.0, f / 16.0), hi = std::fmin(0.499 * fs, f * 16.0);
  for (double x = lo; x <= hi; x *= 1.0293022366434920)  // 2^(1/24)
  {
    const double ma = micro_dsp::calculate_gain_db(fs, a, x), mb = micro_dsp::calculate_gain_db(fs, b, x);
    if (std::fmax(ma, mb) > FLOOR_DB)
      worst = std::fmax(worst, std::fabs(ma - mb));
  }
  return worst;
}

// Whether the design is within the limits of the reference; the worst values are kept
struct DesignCheck {
  double coefficient = 0.0, sum = 0.0;
  bool within(const Biquad &ours, const Biquad &ref) {
    const double o[5] = {ours.b0, ours.b1, ours.b2, ours.a1, ours.a2};
    const double r[5] = {ref.b0, ref.b1, ref.b2, ref.a1, ref.a2};
    bool ok = true;
    for (int k = 0; k < 5; k++) {
      const double e = std::fabs(o[k] - r[k]) / std::fmax(1.0, std::fabs(r[k]));
      coefficient = std::fmax(coefficient, e);
      ok = ok && e <= COEFFICIENT_RELATIVE;
    }
    const double sums[2][2] = {{ours.b0 + ours.b1 + ours.b2, ref.b0 + ref.b1 + ref.b2},
                               {1.0 + ours.a1 + ours.a2, 1.0 + ref.a1 + ref.a2}};
    for (const auto &x : sums) {
      const double e = std::fabs(x[0] - x[1]);
      const double allowed = SUM_RELATIVE * std::fabs(x[1]) + SUM_FLOOR;
      sum = std::fmax(sum, std::fabs(x[1]) > SUM_FLOOR ? e / std::fabs(x[1]) : 0.0);
      ok = ok && e <= allowed;
    }
    return ok;
  }
};

int main(int argc, char **argv) {
  (void) argc;
  (void) argv;
  const auto freqs = frequencies();
  long compared = 0, different = 0;
  long failures = 0;
  long words_compared = 0, words_off = 0;
  double worst_off = 0.0, worst_design_db = 0.0;
  DesignCheck design;
  for (const auto &type : TYPES) {
    long type_compared = 0, type_different = 0;
    long type_left_out[FORMAT_COUNT] = {}, type_response_compared[FORMAT_COUNT] = {};
    double type_worst_db[FORMAT_COUNT] = {}, type_worst_plain_db[FORMAT_COUNT] = {};
    for (const double fs : SAMPLE_RATES)
      for (const double f : freqs)
        for (int g = -24; g <= 24; g++) {
          const int count = type.parameter == Parameter::Q        ? sizeof(QS) / sizeof(double)
                            : type.parameter == Parameter::RIPPLE ? sizeof(RIPPLES) / sizeof(double)
                                                                  : 1;
          for (int i = 0; i < count; i++) {
            const double q = type.parameter == Parameter::Q ? QS[i] : 0.707;
            const double ripple = type.parameter == Parameter::RIPPLE ? RIPPLES[i] : 0.5;
            const Biquad ours = design_ours(type, fs, f, g, q, ripple);
            const Biquad ref = design_reference(type, fs, f, g, q, ripple);
            // the design: the coefficients and the sums within the limits of the reference's (the same formulas,
            // written plainly)
            compared++;
            type_compared++;
            if (!design.within(ours, ref)) {
              different++;
              type_different++;
              if (std::getenv("PARITY_VERBOSE") && type_different <= 5)
                std::printf("  %s fs %.0f f %.0f g %d q %g ripple %g: b %.17g %.17g %.17g a %.17g %.17g (reference b "
                            "%.17g %.17g %.17g a %.17g %.17g)\n",
                            type.name, fs, f, g, q, ripple, ours.b0, ours.b1, ours.b2, ours.a1, ours.a2, ref.b0, ref.b1,
                            ref.b2, ref.a1, ref.a2);
            }
            // the words: fixed_words::pack() rounds b0, b2 and a2 to nearest, then a1 so that 1 + a1 + a2 is within
            // half a step of the exact sum, then b1 so that the numerator's sum is within half a step of the exact
            // ratio of the sums times the written denominator's sum (docs/FILTERS.md#fixed-point)
            for (const Scale scale : {Scale::SCALE_POWER_OF_TWO, Scale::SCALE_FULL_SCALE}) {
              const auto result = fixed_words::pack(ours, 27, true, scale);
              if (!result.ok) {
                std::printf("  %s fs %.0f f %.0f g %d q %g ripple %g: pack failed\n", type.name, fs, f, g, q, ripple);
                failures++;
                continue;
              }
              const auto &a = result.coefficients;
              const double unit = scale == Scale::SCALE_POWER_OF_TWO ? 134217728.0 : 2147483647.0 / 16.0;
              const double fit = result.numerator_scale;
              // the numerator's words must sum to the design's ratio of the sides' sums (the response at 0 Hz) times
              // the written denominator's sum, unit + (a1 + a2) (the words hold a1, a2 negated)
              const double written = unit - (static_cast<double>(a.a1) + static_cast<double>(a.a2));
              const double want[5] = {ours.b0 * fit * unit,
                                      (ours.b0 + ours.b1 + ours.b2) * fit / (1.0 + ours.a1 + ours.a2) * written,
                                      ours.b2 * fit * unit, -(ours.a1 + ours.a2) * unit, -ours.a2 * unit};
              const double got[5] = {static_cast<double>(a.b0),
                                     static_cast<double>(a.b0) + static_cast<double>(a.b1) + static_cast<double>(a.b2),
                                     static_cast<double>(a.b2), static_cast<double>(a.a1) + static_cast<double>(a.a2),
                                     static_cast<double>(a.a2)};
              for (int k = 0; k < 5; k++) {
                words_compared++;
                const double off = std::fabs(got[k] - want[k]);
                // a sum, or a derived b1 or a1, that would not fit the 32 bit word keeps the word rounded on its own
                const double derived = k == 1   ? std::round(want[1]) - got[0] - got[2]
                                       : k == 3 ? std::round(want[3]) - got[4]
                                                : 0.0;
                if ((k == 1 || k == 3) && (std::fabs(std::round(want[k])) > 2147483647.0 || derived > 2147483647.0 ||
                                           derived < -2147483648.0))
                  continue;
                if (off > worst_off)
                  worst_off = off;
                if (off > 0.5 + 1e-6) {
                  words_off++;
                  if (std::getenv("PARITY_VERBOSE") && words_off <= 5)
                    std::printf("  %s fs %.0f f %.0f g %d q %g ripple %g %s: %.3f steps from the exact value (%s)\n",
                                type.name, fs, f, g, q, ripple, WORD_NAMES[k], off,
                                scale == Scale::SCALE_FULL_SCALE ? "full scale" : "power of two");
                }
              }
            }
            // the response: the design, and each format's words against the exact filter beside each word rounded
            // on its own, where the response is above -40 dB; 6 dB gain steps, to keep the run short
            if (g % 6 == 0) {
              const double design_db = response_difference(ref, ours, fs, f);
              worst_design_db = std::fmax(worst_design_db, design_db);
              if (!(design_db <= DESIGN_DB)) {
                failures++;
                std::printf("  %s fs %.0f f %.0f g %d q %g ripple %g: the design %.3g dB from the exact filter\n",
                            type.name, fs, f, g, q, ripple, design_db);
              }
              for (int k = 0; k < FORMAT_COUNT; k++) {
                const ParityFormat &pf = PARITY_FORMATS[k];
                Biquad lib;
                double fit = 1.0;
                // below the format's limit, or where it rejects the filter (unstable once rounded), the format does
                // not hold the filter and neither rounding is a measure
                if (f <= format_limit(pf, type.name, fs) || !library_words(*pf.format, ours, lib, fit)) {
                  type_left_out[k]++;
                  continue;
                }
                const double lib_db = response_difference(ref, lib, fs, f);
                const double plain_db = response_difference(ref, plain_words(*pf.format, ref, fit), fs, f);
                if (!(plain_db <= PLAIN_LIMIT_DB)) {
                  type_left_out[k]++;
                  continue;
                }
                type_response_compared[k]++;
                type_worst_db[k] = std::fmax(type_worst_db[k], lib_db);
                type_worst_plain_db[k] = std::fmax(type_worst_plain_db[k], plain_db);
                if (!(lib_db <= plain_db + SETTING_MARGIN_DB)) {
                  failures++;
                  std::printf("  %s %s fs %.0f f %.0f g %d q %g ripple %g: the library's words %.3f dB from the "
                              "exact filter, each word rounded on its own %.3f dB\n",
                              pf.name, type.name, fs, f, g, q, ripple, lib_db, plain_db);
                }
              }
            }
          }
        }
    std::printf("%-22s %8ld designs, %6ld beyond the limits\n", type.name, type_compared, type_different);
    for (int k = 0; k < FORMAT_COUNT; k++) {
      std::printf("  %s response from the exact filter, worst dB: library %.3f, each word rounded on its own %.3f (%ld "
                  "settings compared, %ld the format does not hold left out)\n",
                  PARITY_FORMATS[k].name, type_worst_db[k], type_worst_plain_db[k], type_response_compared[k],
                  type_left_out[k]);
      if (type_worst_db[k] > type_worst_plain_db[k] + RESPONSE_MARGIN_DB) {
        std::printf("  %s %s: the library's words are further from the exact filter than rounding each word on its "
                    "own\n",
                    PARITY_FORMATS[k].name, type.name);
        failures++;
      }
    }
  }
  std::printf("parity: %ld designs, %ld beyond the limits (largest differences from the reference: coefficient %.3g, "
              "allowed %g; sum %.3g, allowed %g; response %.3g dB, allowed %g)\n",
              compared, different, design.coefficient, COEFFICIENT_RELATIVE, design.sum, SUM_RELATIVE, worst_design_db,
              DESIGN_DB);
  std::printf("words: %ld values and sums compared, %ld more than half a step from the exact value (worst %.4f)\n",
              words_compared, words_off, worst_off);
  failures += different + words_off;

  // dense sweep: every whole Hz from 20 Hz to 16 kHz at 96 kHz, 9 gains, 3 Q values (or 3 ripples), every type
  long dense_compared = 0, dense_different = 0;
  for (const auto &type : TYPES)
    for (int f = 20; f <= 16000; f++)
      for (int g = -24; g <= 24; g += 6)
        for (int i = 0; i < 3; i++) {
          if (type.parameter == Parameter::NONE && i > 0)
            break;
          const double q = type.parameter == Parameter::Q ? (i == 0   ? 0.707106781186548
                                                             : i == 1 ? 2.144908
                                                                      : 10.0)
                                                          : 0.707;
          const double ripple = type.parameter == Parameter::RIPPLE ? (i == 0 ? 0.5 : i == 1 ? 1.0 : 3.0) : 0.5;
          const Biquad ours = design_ours(type, 96000.0, f, g, q, ripple);
          const Biquad ref = design_reference(type, 96000.0, f, g, q, ripple);
          dense_compared++;
          dense_different += design.within(ours, ref) ? 0 : 1;
        }
  std::printf("dense sweep (every Hz 20 to 16000, 96 kHz): %ld designs, %ld beyond the limits (coefficient %.3g, sum "
              "%.3g)\n",
              dense_compared, dense_different, design.coefficient, design.sum);
  failures += dense_different;

  // to_fixed_word() of a single value against the plain version (ldexp, round), for every format and both scales:
  // random values, values exactly half way between two fixed point steps, the range limits, and NaN
  long fixed_compared = 0, fixed_different = 0;
  uint64_t state = 88172645463325252ull;
  auto random_double = [&state]() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return static_cast<double>(state >> 11) / 9007199254740992.0;  // 0 to 1
  };
  for (uint8_t bits = 0; bits <= 31; bits++)
    for (const Scale scale : {Scale::SCALE_POWER_OF_TWO, Scale::SCALE_FULL_SCALE}) {
      const double range = std::ldexp(1.0, 31 - bits);  // the format's range is +-range
      std::vector<double> values = {0.0, -0.0, range, -range, range * 1.5, -range * 1.5, std::nan("")};
      for (int k = -40; k <= 40; k++) {
        const double half = (k + 0.5) / std::ldexp(1.0, bits);  // half way between two steps
        values.push_back(half);
        values.push_back(-half);
        values.push_back(std::nextafter(half, 0.0));
        values.push_back(std::nextafter(half, 1e9));
      }
      for (int k = 0; k < 20000; k++)
        values.push_back((random_double() * 2.2 - 1.1) * range);
      for (const double value : values) {
        fixed_compared++;
        if (micro_dsp::to_fixed_word(value, bits, scale) != micro_dsp::reference::to_fixed_biquad(value, bits, scale))
          fixed_different++;
      }
    }
  std::printf("to_fixed_word against the plain version (ldexp, round): compared %ld, different %ld\n", fixed_compared,
              fixed_different);
  failures += fixed_different;

  // impossible inputs give the flat biquad, from the optimized and the reference version, for every type
  const double inf = std::numeric_limits<double>::infinity();
  const double not_a_number = std::nan("");
  struct Impossible {
    const char *name;
    double fs, f, g, q, ripple;
    Parameter only;  // Q or RIPPLE: only the filters that use it see it; NONE: every filter
  };
  const Impossible impossible[] = {
      {"sample rate 0", 0.0, 1000.0, 3.0, 1.0, 0.5, Parameter::NONE},
      {"sample rate infinite", inf, 1000.0, 3.0, 1.0, 0.5, Parameter::NONE},
      {"sample rate NaN", not_a_number, 1000.0, 3.0, 1.0, 0.5, Parameter::NONE},
      {"frequency 0", 48000.0, 0.0, 3.0, 1.0, 0.5, Parameter::NONE},
      {"frequency at Nyquist", 48000.0, 24000.0, 3.0, 1.0, 0.5, Parameter::NONE},
      {"frequency NaN", 48000.0, not_a_number, 3.0, 1.0, 0.5, Parameter::NONE},
      {"gain infinite", 48000.0, 1000.0, inf, 1.0, 0.5, Parameter::NONE},
      {"gain NaN", 48000.0, 1000.0, not_a_number, 1.0, 0.5, Parameter::NONE},
      {"ripple NaN", 48000.0, 1000.0, 3.0, 1.0, not_a_number, Parameter::NONE},
      {"ripple 0", 48000.0, 1000.0, 3.0, 1.0, 0.0, Parameter::RIPPLE},
      {"ripple negative", 48000.0, 1000.0, 3.0, 1.0, -0.5, Parameter::RIPPLE},
      {"Q 0", 48000.0, 1000.0, 3.0, 0.0, 0.5, Parameter::Q},
      {"Q negative", 48000.0, 1000.0, 3.0, -1.0, 0.5, Parameter::Q},
      {"Q infinite", 48000.0, 1000.0, 3.0, inf, 0.5, Parameter::Q},
      {"Q NaN", 48000.0, 1000.0, 3.0, not_a_number, 0.5, Parameter::Q},
  };
  const auto flat = [](const Biquad &b) {
    return b.b0 == 1.0 && b.b1 == 0.0 && b.b2 == 0.0 && b.a1 == 0.0 && b.a2 == 0.0;
  };
  long impossible_compared = 0, impossible_wrong = 0;
  for (const auto &type : TYPES)
    for (const auto &c : impossible) {
      if (c.only != Parameter::NONE && type.parameter != c.only)
        continue;
      impossible_compared++;
      if (!flat(design_ours(type, c.fs, c.f, c.g, c.q, c.ripple)) ||
          !flat(design_reference(type, c.fs, c.f, c.g, c.q, c.ripple))) {
        impossible_wrong++;
        std::printf("  %s, %s: not the flat biquad\n", type.name, c.name);
      }
    }
  // pack_biquad() fails (ok false) for a coefficient that is not a finite number
  for (const double bad : {inf, not_a_number})
    for (int k = 0; k < 5; k++) {
      double c[5] = {1.0, 0.0, 0.0, 0.0, 0.0};
      c[k] = bad;
      uint8_t bytes[micro_dsp::MAX_PACKED_BIQUAD_BYTES];
      impossible_compared++;
      if (micro_dsp::pack_biquad(micro_dsp::TI_TAS58XX_EQ_FORMAT, Biquad{c[0], c[1], c[2], c[3], c[4]}, bytes).ok) {
        impossible_wrong++;
        std::printf("  DSP layer, coefficient %d not finite: not failed\n", k);
      }
    }
  // q_from_octaves(): 0 for impossible inputs; otherwise the RBJ relation with std::sinh, within rounding
  for (const double octaves : {0.0, -1.0, inf, not_a_number}) {
    impossible_compared++;
    if (micro_dsp::q_from_octaves(48000.0, octaves, 1000.0) != 0.0) {
      impossible_wrong++;
      std::printf("  q_from_octaves(%g octaves): not 0\n", octaves);
    }
  }
  for (const double f : {0.0, 24000.0, -5.0, not_a_number}) {
    impossible_compared++;
    if (micro_dsp::q_from_octaves(48000.0, 1.0, f) != 0.0) {
      impossible_wrong++;
      std::printf("  q_from_octaves(%g Hz): not 0\n", f);
    }
  }
  for (const double octaves : {0.05, 0.5, 1.0, 2.0, 4.0})
    for (const double f : {20.0, 1000.0, 10000.0, 20000.0}) {
      const double w0 = 2.0 * 3.14159265358979323846 * f / 48000.0;
      const double expected = 1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * octaves * w0 / std::sin(w0)));
      const double ours = micro_dsp::q_from_octaves(48000.0, octaves, f);
      impossible_compared++;
      if (!(std::fabs(ours - expected) <= 1e-12 * expected)) {
        impossible_wrong++;
        std::printf("  q_from_octaves(%g octaves, %g Hz): %.17g, expected %.17g\n", octaves, f, ours, expected);
      }
    }
  // pack_biquad() fails when the rounded filter is unstable: a2 = 0.99999999 rounds to 1 in 1.23 (stable in double)
  {
    uint8_t bytes[micro_dsp::MAX_PACKED_BIQUAD_BYTES];
    const Biquad near_unit_circle{1.0, 0.0, 0.0, -1.9999, 0.99999999};
    impossible_compared += 2;
    if (micro_dsp::pack_biquad(micro_dsp::TI_TAS57XX_EQ_FORMAT, near_unit_circle, bytes).ok) {
      impossible_wrong++;
      std::printf("  DSP layer, 1.23: a filter unstable after rounding was not failed\n");
    }
    if (!micro_dsp::pack_biquad(micro_dsp::TI_TAS58XX_EQ_FORMAT, near_unit_circle, bytes).ok) {
      impossible_wrong++;
      std::printf("  DSP layer, 5.27: a filter stable after rounding was failed\n");
    }
  }
  std::printf("impossible inputs: %ld cases, %ld wrong\n", impossible_compared, impossible_wrong);
  failures += impossible_wrong;

  // timing: each type, frequency changing every call, as a slider would
  std::printf("\ntiming (host, ns per call)    reference  optimized\n");
  volatile double sink = 0.0;
  for (const auto &type : TYPES) {
    double ns[2];
    for (int version = 0; version < 2; version++) {
      const auto start = std::chrono::steady_clock::now();
      constexpr int CALLS = 400000;
      for (int i = 0; i < CALLS; i++) {
        const double f = 20.0 + (i % 15980);
        const double g = (i % 49) - 24;
        const Biquad b =
            version == 0 ? design_reference(type, 96000.0, f, g, 1.0, 0.5) : design_ours(type, 96000.0, f, g, 1.0, 0.5);
        sink = sink + b.b0;
      }
      ns[version] = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / CALLS;
    }
    std::printf("%-20s          %8.1f   %8.1f\n", type.name, ns[0], ns[1]);
  }

  // overflow options: each case gives the expected result with SCALE_NUMERATOR and with STRICT
  struct OverflowCase {
    const char *name;
    Biquad biquad;
    uint8_t fraction_bits;
    bool scale_ok;      // SCALE_NUMERATOR succeeds
    bool scale_scaled;  // ... and scales b0, b1, b2 (numerator_scale < 1)
    bool strict_ok;     // STRICT succeeds
  };
  const double nan = std::nan("");
  const OverflowCase cases[] = {
      {"fits (peaking 1 kHz +6 dB)",
       micro_dsp::design_formula_biquad(96000.0, FilterFormula::FILTER_FORMULA_PEAKING, 1000.0, 6.0, 1.0).biquad, 27,
       true, false, true},
      {"b0..b2 too large (high pass 20 Hz +20 dB)",
       micro_dsp::design_formula_biquad(96000.0, FilterFormula::FILTER_FORMULA_HIGH_PASS, 20.0, 20.0, 0.707106781186548)
           .biquad,
       27, true, true, false},
      {"largest b exactly full scale", {2147483647.0 / 134217728.0, 0.0, 0.0, 0.0, 0.0}, 27, true, false, true},
      {"a1 too large for 1.31",
       micro_dsp::design_formula_biquad(96000.0, FilterFormula::FILTER_FORMULA_PEAKING, 1000.0, 0.0, 1.0).biquad, 31,
       false, false, false},
      {"b0 not a number", {nan, 0.0, 0.0, 0.0, 0.0}, 27, false, false, false},
      {"a2 not a number", {1.0, 0.0, 0.0, 0.0, nan}, 27, false, false, false},
      {"a2 rounds to 1 (unstable after rounding)",
       {1.0, 0.0, 0.0, -1.0, 1.0 - std::ldexp(1.0, -30)},
       27,
       false,
       false,
       false},
  };
  long overflow_failed = 0;
  std::printf("\noverflow options                               SCALE_NUMERATOR       STRICT\n");
  for (const auto &c : cases) {
    const auto scaled =
        fixed_words::pack(c.biquad, c.fraction_bits, true, Scale::SCALE_FULL_SCALE, Overflow::OVERFLOW_SCALE_NUMERATOR);
    const auto strict =
        fixed_words::pack(c.biquad, c.fraction_bits, true, Scale::SCALE_FULL_SCALE, Overflow::OVERFLOW_STRICT);
    bool good = scaled.ok == c.scale_ok && strict.ok == c.strict_ok && (scaled.numerator_scale < 1.0) == c.scale_scaled;
    // where it succeeds, SCALE_NUMERATOR gives the plain to_fixed_biquad()'s words for b0, b2 and a2, and b1 and a1
    // within 1 LSB of them (the plain version rounds each word on its own; the library keeps the sums); STRICT the same
    // when nothing was scaled. A scaled numerator is judged by the library's own scale (a 64 bit fraction rounded
    // down; the plain version's a double rounded to nearest): b0 and b2 the rounding of each value times it, b1 within
    // 1 LSB of that, a1 and a2 as above
    const auto plain_words =
        micro_dsp::reference::to_fixed_biquad(c.biquad, c.fraction_bits, true, Scale::SCALE_FULL_SCALE);
    const auto same = [&plain_words](const fixed_words::Words &w) {
      return w.b0 == plain_words.b0 && w.b2 == plain_words.b2 && w.a2 == plain_words.a2 &&
             std::labs(static_cast<long>(w.b1) - static_cast<long>(plain_words.b1)) <= 1 &&
             std::labs(static_cast<long>(w.a1) - static_cast<long>(plain_words.a1)) <= 1;
    };
    const long double unit = 2147483647.0L / std::ldexp(1.0L, 31 - (c.fraction_bits > 31 ? 31 : c.fraction_bits));
    const auto same_scaled = [&](const fixed_words::Words &w, double scale) {
      const auto word = [&](double x) { return std::llround(static_cast<long double>(x) * scale * unit); };
      return w.b0 == word(c.biquad.b0) && w.b2 == word(c.biquad.b2) && std::llabs(w.b1 - word(c.biquad.b1)) <= 1 &&
             w.a2 == plain_words.a2 && std::labs(static_cast<long>(w.a1) - static_cast<long>(plain_words.a1)) <= 1;
    };
    if (scaled.ok && !(scaled.numerator_scale < 1.0 ? same_scaled(scaled.coefficients, scaled.numerator_scale)
                                                    : same(scaled.coefficients)))
      good = false;
    if (strict.ok && !same(strict.coefficients))
      good = false;
    if (!good)
      overflow_failed++;
    std::printf("%-46s %-4s scale %-10.6g %-5s %s\n", c.name, scaled.ok ? "ok" : "fail", scaled.numerator_scale,
                strict.ok ? "ok" : "fail", good ? "" : "UNEXPECTED");
  }
  std::printf("overflow options: %zu cases, %ld unexpected\n", sizeof(cases) / sizeof(cases[0]), overflow_failed);
  std::printf("checks failed: %ld\n", failures);
  return failures != 0 || overflow_failed != 0 ? 1 : 0;
}
