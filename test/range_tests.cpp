// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Range tests (plan step B3): every filter type over the range it is meant for, in two layers.
//  1. maths: finite coefficients, a stable filter (poles inside the unit circle), and the filter's defining property
//     (for example a peaking filter's level at f0 equals its gain, a notch is 0 at f0, an all pass has |H| = 1)
//  2. numbers: the same filter rounded to 5.27 (TI_TAS58XX_EQ_FORMAT) and 1.23 (TI_TAS57XX_EQ_FORMAT): rejected when the rounded
//     filter would be unstable (pack_biquad() fails; a rounded filter that is unstable and not rejected fails the
//     run), and how far its response moves (reported, to show where each format stops being accurate)
// The limits a DSP's tuning tool accepts are the caller's (docs/ADDING_A_DAC.md), so they are not tested here.
// Fails on layer 1; layer 2 (rounding: unstable filters, response errors) is reported, not failed.
// --table prints FILTERS.md's tables and test/format_limits.h; --format I.F [--halve] measures a format of I integer
// and F fraction bits instead (--halve: b1 and a1 stored halved, as 1.23); docs/ADDING_A_DAC.md#rounding-limits.
// The design is in double precision: the property holds to PROPERTY_TOLERANCE_DB everywhere (measured 2026-11-23:
// 4.1e-6 dB at worst), and a notch is deeper than NOTCH_DEPTH_DB at f0 (measured: below -100 dB).
// The grid: 6 sample rates, 60 frequencies from 5 Hz to the lower of 20 kHz and 0.49 Fs, gains -24 to +24 dB,
// Q 0.1 to 20, Chebyshev ripples 0.1 to 3 dB.
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <optional>
#include <random>
#include <tuple>
#include <vector>

#include "formula_design.h"
#include "micro_dsp.h"
#include "micro_dsp_formats.h"

using namespace micro_dsp;

static constexpr double PI = 3.14159265358979323846;
static constexpr double PROPERTY_TOLERANCE_DB = 1e-4, NOTCH_DEPTH_DB = -100.0;
// The response is compared at frequencies from 10 Hz up, each CHECK_STEP above the last. Besides the grid of settings,
// each frequency step gets random ones over the whole range and as many over the typical range: TABLE_RANDOM_SETTINGS
// each for the table of docs/FILTERS.md (range_tests --table, about 3 minutes), QUICK_RANDOM_SETTINGS in a normal run
static constexpr double CHECK_STEP = 1.06;
static constexpr int TABLE_RANDOM_SETTINGS = 400, QUICK_RANDOM_SETTINGS = 40;
static constexpr double RATES[] = {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0};
static constexpr int RATE_COUNT = sizeof RATES / sizeof RATES[0];
static constexpr uint64_t RANDOM_SEED = 20261123;

// |H(e^jw)| and its phase, plain form
static std::complex<double> response(const Biquad &b, double w) {
  const std::complex<double> z1 = std::polar(1.0, -w), z2 = z1 * z1;
  return (b.b0 + b.b1 * z1 + b.b2 * z2) / (1.0 + b.a1 * z1 + b.a2 * z2);
}
static double db(const Biquad &b, double w) { return 20.0 * std::log10(std::abs(response(b, w))); }

// stable when both poles are inside the unit circle: |a2| < 1 and |a1| < 1 + a2
static bool stable(const Biquad &b) { return std::fabs(b.a2) < 1.0 && std::fabs(b.a1) < 1.0 + b.a2; }
static bool finite(const Biquad &b) {
  return std::isfinite(b.b0) && std::isfinite(b.b1) && std::isfinite(b.b2) && std::isfinite(b.a1) &&
         std::isfinite(b.a2);
}

// Stores b in a format and reads it back: the coefficients the DSP really runs (b0, b1, b2 possibly scaled down)
static bool round_trip(const BiquadFormat &f, const Biquad &b, Biquad &out) {
  uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
  const PackResult r = pack_biquad(f, b, bytes);
  if (!r.ok)
    return false;
  const unsigned bits = f.integer_bits + f.fraction_bits;
  const unsigned value_bytes = (bits + 7) / 8;
  const double unit = f.scale == Scale::SCALE_POWER_OF_TWO
                          ? std::ldexp(1.0, f.fraction_bits)
                          : (std::ldexp(1.0, bits - 1) - 1.0) / std::ldexp(1.0, f.integer_bits - 1);
  double c[5] = {0, 0, 0, 0, 0};  // b0, b1, b2, a1, a2
  for (int i = 0; i < 5; i++) {
    const uint8_t *p = bytes + i * f.coefficient_length_bytes;
    const unsigned first = f.padding == Padding::PADDING_BEFORE ? f.coefficient_length_bytes - value_bytes : 0;
    uint32_t word = 0;
    for (unsigned k = 0; k < value_bytes; k++)
      word = word << 8 | (f.endian == Endian::ENDIAN_BIG ? p[first + k] : p[first + value_bytes - 1 - k]);
    const int32_t value = static_cast<int32_t>(word << (32 - bits)) >> (32 - bits);  // sign extend
    const Coefficient which = f.write_order[i];
    const double m[5] = {f.multiply_by.b0, f.multiply_by.b1, f.multiply_by.b2, f.multiply_by.a1, f.multiply_by.a2};
    c[static_cast<int>(which)] = value / unit / m[static_cast<int>(which)];
  }
  // undo the numerator scaling, so the comparison is about the response's shape and accuracy, not its level
  out = {c[0] / r.numerator_scale, c[1] / r.numerator_scale, c[2] / r.numerator_scale, c[3], c[4]};
  return true;
}

enum class Uses : uint8_t { GAIN_Q, Q, GAIN, GAIN_RIPPLE, NONE };

struct TypeInfo {
  FilterFormula type;
  const char *name;
  Uses uses;
};

static const TypeInfo TYPES[] = {
    {FilterFormula::FILTER_FORMULA_EQUALIZER, "equalizer", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_PEAKING, "peaking", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK, "peaking_3db_from_peak", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED, "peaking_analog_matched", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_BASS_SHELF, "bass_shelf", Uses::GAIN},
    {FilterFormula::FILTER_FORMULA_TREBLE_SHELF, "treble_shelf", Uses::GAIN},
    {FilterFormula::FILTER_FORMULA_LOW_SHELF, "low_shelf", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_HIGH_SHELF, "high_shelf", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER, "low_pass_first_order", Uses::GAIN},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER, "high_pass_first_order", Uses::GAIN},
    {FilterFormula::FILTER_FORMULA_LOW_PASS, "low_pass", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS, "high_pass", Uses::GAIN_Q},
    {FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV, "low_pass_chebyshev", Uses::GAIN_RIPPLE},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV, "high_pass_chebyshev", Uses::GAIN_RIPPLE},
    {FilterFormula::FILTER_FORMULA_NOTCH, "notch", Uses::Q},
    {FilterFormula::FILTER_FORMULA_NOTCH_RBJ, "notch_rbj", Uses::Q},
    {FilterFormula::FILTER_FORMULA_BAND_PASS, "band_pass", Uses::Q},
    {FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ, "band_pass_rbj", Uses::Q},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER, "all_pass_first_order", Uses::NONE},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, "all_pass_second_order", Uses::Q},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ, "all_pass_second_order_rbj", Uses::Q},
};

// The defining property of each type; returns the error in dB (or degrees for the all passes' phase)
static double property_error(FilterFormula t, const Biquad &b, double w0, double g, double q, double ripple) {
  const double dc = db(b, 1e-9), nyquist = db(b, PI - 1e-9), at = db(b, w0);
  switch (t) {
    case FilterFormula::FILTER_FORMULA_EQUALIZER:
    case FilterFormula::FILTER_FORMULA_PEAKING:
    case FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK:
      return std::fmax(std::fabs(at - g), std::fmax(std::fabs(dc), std::fabs(nyquist)));  // gain at f0, 0 dB at DC
    case FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED:  // the analog peak's gain at Nyquist, not 0 dB
      return std::fmax(std::fabs(at - g), std::fabs(dc));
    case FilterFormula::FILTER_FORMULA_LOW_SHELF:
      return std::fmax(std::fabs(dc - g), std::fabs(nyquist));
    case FilterFormula::FILTER_FORMULA_HIGH_SHELF:
      return std::fmax(std::fabs(dc), std::fabs(nyquist - g));
    case FilterFormula::FILTER_FORMULA_BASS_SHELF:
    case FilterFormula::FILTER_FORMULA_TREBLE_SHELF: {
      // the frequency is the half gain point up to +-6 dB, the point 3 dB short of the full gain beyond
      // "3 dB short" is a factor of sqrt(2): 10 log10(2) = 3.0103 dB
      const double expected = std::fabs(g) <= 6.0 ? g / 2.0 : g - std::copysign(10.0 * std::log10(2.0), g);
      const double ends = t == FilterFormula::FILTER_FORMULA_BASS_SHELF
                              ? std::fmax(std::fabs(dc - g), std::fabs(nyquist))
                              : std::fmax(std::fabs(dc), std::fabs(nyquist - g));
      return g == 0.0 ? std::fabs(at) : std::fmax(std::fabs(at - expected), ends);
    }
    case FilterFormula::FILTER_FORMULA_LOW_PASS:  // pass band level g, |H(f0)| = g + 20 log10(Q)
      return std::fmax(std::fabs(dc - g), std::fabs(at - g - 20.0 * std::log10(q)));
    case FilterFormula::FILTER_FORMULA_HIGH_PASS:
      return std::fmax(std::fabs(nyquist - g), std::fabs(at - g - 20.0 * std::log10(q)));
    case FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER:  // -3.01 dB at f
      return std::fmax(std::fabs(dc - g), std::fabs(at - g + 10.0 * std::log10(2.0)));
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER:
      return std::fmax(std::fabs(nyquist - g), std::fabs(at - g + 10.0 * std::log10(2.0)));
    case FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV:
    case FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV: {
      // ripple > 0: pass band from -ripple to 0 dB; at the ripple band edge f the level is the pass band's lowest,
      // the same as at DC (low pass) or Nyquist (high pass), which is -ripple; plus the gain
      const double end = t == FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV ? dc : nyquist;
      return std::fmax(std::fabs(end - (g - ripple)), std::fabs(at - (g - ripple)));
    }
    case FilterFormula::FILTER_FORMULA_NOTCH:
    case FilterFormula::FILTER_FORMULA_NOTCH_RBJ:  // 0 at f0 (below NOTCH_DEPTH_DB counts as 0), 0 dB at DC and Nyquist
      return std::fmax(at < NOTCH_DEPTH_DB ? 0.0 : 999.0, std::fmax(std::fabs(dc), std::fabs(nyquist)));
    case FilterFormula::FILTER_FORMULA_BAND_PASS:
    case FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ: {
      // 0 dB at its peak, which is where cos(w) = b = -a1 / (1 + a2)
      const double c = -b.a1 / (1.0 + b.a2);
      if (std::fabs(c) > 1.0)
        return 999.0;
      return std::fabs(db(b, std::acos(c)));
    }
    case FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER:
    case FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ:
    case FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER: {
      double e = 0.0;  // |H| = 1 everywhere, and the phase at f0: -180 degrees (2nd order), -90 (1st order)
      for (double x = 1e-3; x < PI; x *= 1.7)
        e = std::fmax(e, std::fabs(db(b, x)));
      const double phase = std::arg(response(b, w0)) * 180.0 / PI;
      const double expected = t == FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER ? -90.0 : 180.0;
      const double phase_error = t == FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER
                                     ? std::fabs(phase - expected)
                                     : std::fabs(std::fabs(phase) - expected);  // +-180 are the same angle
      return std::fmax(e, phase_error / 1000.0);  // degrees scaled into the same tolerance
    }
    default:
      return 0.0;
  }
}

struct Stat {
  long cases = 0, not_finite = 0, unstable = 0, property_failed = 0;
  double worst_property = 0.0;
  // rounded: per format, unstable, failed to store, worst response error (dB), cases over 0.1 dB and 1 dB
  long r_unstable[2] = {0, 0}, r_failed[2] = {0, 0}, r_over_01[2] = {0, 0}, r_over_1[2] = {0, 0};
  double r_worst[2] = {0, 0};
  double worst_fs[2] = {0, 0}, worst_f[2] = {0, 0}, worst_g[2] = {0, 0}, worst_q[2] = {0, 0};
  double pf_fs = 0, pf_f = 0, pf_g = 0, pf_q = 0;
  double highest_bad[2][RATE_COUNT] = {};  // per format and sample rate (RATES)
  double typical_bad[2][RATE_COUNT] = {};  // the same for typical settings
};

// The lowest-frequency table of docs/FILTERS.md: one row per group of types, printed by --table
struct TableRow {
  const char *label;
  std::vector<const char *> types;
};
static const TableRow TABLE_ROWS[] = {
    {"<code>EQUALIZER</code>", {"equalizer"}},
    {"<code>PEAKING</code>", {"peaking"}},
    {"<code>PEAKING_3DB_FROM_PEAK</code>", {"peaking_3db_from_peak"}},
    {"<code>PEAKING_ANALOG_MATCHED</code>", {"peaking_analog_matched"}},
    {"<code>BASS_SHELF</code>", {"bass_shelf"}},
    {"<code>TREBLE_SHELF</code>", {"treble_shelf"}},
    {"<code>LOW_SHELF</code><br><code>HIGH_SHELF</code>", {"low_shelf", "high_shelf"}},
    {"<code>LOW_PASS</code>", {"low_pass"}},
    {"<code>HIGH_PASS</code>", {"high_pass"}},
    {"<code>LOW_PASS_CHEBYSHEV</code>", {"low_pass_chebyshev"}},
    {"<code>HIGH_PASS_CHEBYSHEV</code>", {"high_pass_chebyshev"}},
    {"<code>NOTCH</code>", {"notch"}},
    {"<code>NOTCH_RBJ</code>", {"notch_rbj"}},
    {"<code>BAND_PASS</code>", {"band_pass"}},
    {"<code>BAND_PASS_RBJ</code>", {"band_pass_rbj"}},
    {"<code>LOW_PASS_FIRST_ORDER</code><br><code>HIGH_PASS_FIRST_ORDER</code><br><code>ALL_PASS_SECOND_ORDER</code><br>"
     "<code>ALL_PASS_SECOND_ORDER_RBJ</code><br><code>ALL_PASS_FIRST_ORDER</code>",
     {"low_pass_first_order", "high_pass_first_order", "all_pass_second_order", "all_pass_second_order_rbj",
      "all_pass_first_order"}},
};

// The table's cells: the highest frequency not within 0.1 dB, or 5 Hz (the lowest step) when every step passed
static void print_lowest_frequency_table(const std::vector<Stat> &stats) {
  // 5.27 at 88.2 and 96 kHz (the TAS58xx DSP rates), 1.23 at 44.1 and 48 kHz
  static const int COLUMNS[4][2] = {{0, 3}, {0, 4}, {1, 1}, {1, 2}};
  std::printf("\n== lowest frequency table (docs/FILTERS.md), typical then all settings for each column\n");
  for (const TableRow &row : TABLE_ROWS) {
    std::printf("<tr><td>%s</td>", row.label);
    for (const auto &column : COLUMNS)
      for (int typical = 1; typical >= 0; typical--) {
        double highest = 5.0;
        for (const char *name : row.types)
          for (size_t t = 0; t < sizeof TYPES / sizeof TYPES[0]; t++)
            if (std::strcmp(TYPES[t].name, name) == 0)
              highest =
                  std::fmax(highest, (typical ? stats[t].typical_bad : stats[t].highest_bad)[column[0]][column[1]]);
        std::printf("<td align=\"right\">%.0f</td>", highest);
      }
    std::printf("</tr>\n");
  }
}

// The gain each type fits without scaling: the largest boost (or cut) in dB, up to 24, at which pack_biquad() still
// needs no numerator scaling, for the worst setting. Found by bisection on the gain, which grows b0, b1 and b2 in step
// with it, at every frequency step with the Q grid, the ripple grid and RANDOM_FIT_SETTINGS random Q and ripples
static constexpr int RANDOM_FIT_SETTINGS = 100;
static constexpr double FIT_LIMIT_DB = 24.0;

static bool fits_unscaled(const TypeInfo &type, const BiquadFormat &format, double fs, double f, double g, double q,
                          double r) {
  const DesignResult d = design_formula_biquad(fs, type.type, f, g, q, r);
  uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
  const PackResult packed = pack_biquad(format, d.biquad, bytes);
  return d.ok && packed.ok && packed.numerator_scale == 1.0;
}

// The largest gain of one sign that fits at one setting, -1 when the setting does not fit even at 0 dB
static double largest_fitting_gain(const TypeInfo &type, const BiquadFormat &format, double fs, double f, double sign,
                                   double q, double r) {
  if (!fits_unscaled(type, format, fs, f, 0.0, q, r))
    return -1.0;
  if (fits_unscaled(type, format, fs, f, sign * FIT_LIMIT_DB, q, r))
    return FIT_LIMIT_DB;
  double low = 0.0, high = FIT_LIMIT_DB;
  for (int i = 0; i < 14; i++) {
    const double middle = 0.5 * (low + high);
    (fits_unscaled(type, format, fs, f, sign * middle, q, r) ? low : high) = middle;
  }
  return low;
}

// The rounding error table of FILTERS.md: the largest difference in dB, 5 Hz to the top, between a 5.27 high pass and
// the exact one (written, read back, the response compared at steps of 1 %)
static void print_rounding_error_table() {
  std::printf("== rounding error table\n| 5.27 high pass, Q 0.707 | 48 kHz | 96 kHz | 192 kHz |\n|---|---|---|---|\n");
  for (const double f0 : {15.0, 30.0}) {
    std::printf("| %.0f Hz |", f0);
    for (const double fs : {48000.0, 96000.0, 192000.0}) {
      const Biquad exact = design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_HIGH_PASS, f0, 0.0, 0.707).biquad;
      Biquad rounded;
      double worst = round_trip(TI_TAS58XX_EQ_FORMAT, exact, rounded) ? 0.0 : 999.0;
      for (double f = 5.0; f <= std::fmin(20000.0, 0.49 * fs); f *= 1.01) {
        const double w = 2.0 * PI * f / fs;
        worst = std::fmax(worst, std::fabs(db(rounded, w) - db(exact, w)));
      }
      std::printf(" %.3f dB |", worst);
    }
    std::printf("\n");
  }
}

// The table of fitting gains for FILTERS.md: for 5.27 at 88.2 and 96 kHz and 1.23 at 44.1 and 48 kHz, the boost and the
// cut that always fit
static void print_gain_fit_table(const double (&qs)[10]) {
  static const struct {
    int format;
    double fs;
  } COLUMNS[4] = {{0, 88200.0}, {0, 96000.0}, {1, 44100.0}, {1, 48000.0}};
  const BiquadFormat *formats[2] = {&TI_TAS58XX_EQ_FORMAT, &TI_TAS57XX_EQ_FORMAT};
  // [type][column][boost, cut]
  std::vector<std::array<std::array<double, 2>, 4>> fit(sizeof TYPES / sizeof TYPES[0]);
  // settings scaled even at 0 dB, left out of the table, and all settings: [type][column]
  std::vector<std::array<long, 4>> left_out(sizeof TYPES / sizeof TYPES[0]), settings(sizeof TYPES / sizeof TYPES[0]);
  for (size_t t = 0; t < sizeof TYPES / sizeof TYPES[0]; t++) {
    const TypeInfo &type = TYPES[t];
    const bool with_gain = type.uses == Uses::GAIN_Q || type.uses == Uses::GAIN || type.uses == Uses::GAIN_RIPPLE;
    const bool with_q = type.uses == Uses::GAIN_Q || type.uses == Uses::Q;
    const bool with_ripple = type.uses == Uses::GAIN_RIPPLE;
    std::mt19937_64 random(RANDOM_SEED + 1000 + t);
    for (auto &column : fit[t])
      column = {FIT_LIMIT_DB, FIT_LIMIT_DB};
    if (!with_gain)
      continue;
    for (int c = 0; c < 4; c++) {
      const double fs = COLUMNS[c].fs;
      const double top = std::fmin(20000.0, 0.49 * fs);
      for (int i = 0; i < 60; i++) {
        const double f = 5.0 * std::pow(top / 5.0, i / 59.0);
        const double w0 = 2.0 * PI * f / fs;
        std::vector<double> q_list =
            with_q ? std::vector<double>(std::begin(qs), std::end(qs)) : std::vector<double>{1.0};
        std::vector<double> r_list = with_ripple ? std::vector<double>{0.1, 0.5, 1.0, 3.0} : std::vector<double>{0.5};
        for (int n = 0; n < RANDOM_FIT_SETTINGS; n++) {
          if (with_q)
            q_list.push_back(0.1 * std::pow(200.0, std::uniform_real_distribution<double>(0.0, 1.0)(random)));
          if (with_ripple)
            r_list.push_back(std::uniform_real_distribution<double>(0.1, 3.0)(random));
        }
        for (const double q : q_list)
          for (const double r : r_list) {
            // a band wider than everything up to Nyquist is an impossible input: not a case
            const bool tan_type = type.type == FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK;
            if (tan_type && !(w0 / (2.0 * q) < PI / 2.0))
              continue;
            settings[t][c]++;
            for (int direction = 0; direction < 2; direction++) {
              const double gain =
                  largest_fitting_gain(type, *formats[COLUMNS[c].format], fs, f, direction == 0 ? 1.0 : -1.0, q, r);
              if (gain < 0.0) {
                left_out[t][c] += direction == 0 ? 1 : 0;
                continue;
              }
              fit[t][c][direction] = std::fmin(fit[t][c][direction], gain);
            }
          }
      }
    }
  }
  std::printf("\n== gains that fit without scaling (docs/FILTERS.md): boost then cut for each column\n");
  for (const TableRow &row : TABLE_ROWS) {
    std::printf("<tr><td>%s</td>", row.label);
    for (int c = 0; c < 4; c++)
      for (int direction = 0; direction < 2; direction++) {
        double lowest = FIT_LIMIT_DB;
        for (const char *name : row.types)
          for (size_t t = 0; t < sizeof TYPES / sizeof TYPES[0]; t++)
            if (std::strcmp(TYPES[t].name, name) == 0)
              lowest = std::fmin(lowest, fit[t][c][direction]);
        std::printf("<td align=\"right\">%.1f</td>", std::floor(lowest * 10.0) / 10.0);
      }
    std::printf("</tr>\n");
  }
  for (size_t t = 0; t < sizeof TYPES / sizeof TYPES[0]; t++)
    for (int c = 0; c < 4; c++)
      if (left_out[t][c] > 0)
        std::printf("left out, scaled even at 0 dB: %s, %s at %.0f Hz, %ld of %ld settings\n", TYPES[t].name,
                    COLUMNS[c].format == 0 ? "5.27" : "1.23", COLUMNS[c].fs, left_out[t][c], settings[t][c]);
}

// The format of --format I.F: 32 bit words or fewer, power of two scale, b0 b1 b2 -a1 -a2 (b1, a1 halved), big endian
static bool parse_format(const char *text, bool halve, std::optional<BiquadFormat> &format, char (&name)[40]) {
  int integer_bits = 0, fraction_bits = 0;
  if (std::sscanf(text, "%d.%d", &integer_bits, &fraction_bits) != 2 || integer_bits < 1 || fraction_bits < 1 ||
      integer_bits + fraction_bits > 32)
    return false;
  std::snprintf(name, sizeof name, "%d.%d%s", integer_bits, fraction_bits, halve ? " halved" : "");
  format.emplace(name,
                 "EQ", static_cast<uint8_t>(integer_bits), static_cast<uint8_t>(fraction_bits),
                 Scale::SCALE_POWER_OF_TWO, static_cast<uint8_t>((integer_bits + fraction_bits + 7) / 8),
                 Padding::PADDING_NONE, Endian::ENDIAN_BIG, Overflow::OVERFLOW_SCALE_NUMERATOR,
                 halve ? Biquad{1.0, 0.5, 1.0, -0.5, -1.0} : Biquad{1.0, 1.0, 1.0, -1.0, -1.0},
                 (const Coefficient(&)[5]){Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
                                           Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1,
                                           Coefficient::COEFFICIENT_A2});
  return true;
}

// test/format_limits.h: per format and type, the highest frequency not within 0.1 dB at each rate (5: none)
static void print_format_limits(const std::vector<Stat> &stats) {
  static const char *const ARRAYS[2] = {"TAS58XX_EQ", "TAS57XX_EQ"};
  std::printf("\n== format limits (test/format_limits.h)\n");
  for (int k = 0; k < 2; k++) {
    std::printf("inline constexpr Row %s[] = {\n", ARRAYS[k]);
    for (size_t t = 0; t < stats.size(); t++) {
      std::printf("    {\"%s\", {", TYPES[t].name);
      for (int i = 0; i < RATE_COUNT; i++)
        std::printf("%s%.4g", i ? ", " : "", stats[t].highest_bad[k][i] > 0 ? stats[t].highest_bad[k][i] : 5.0);
      std::printf("}},\n");
    }
    std::printf("};\n");
  }
}

int main(int argc, char **argv) {
  bool print_table = false;
  std::optional<BiquadFormat> custom;
  char custom_name[40] = "";
  const char *format_text = nullptr;
  bool halve = false;
  for (int a = 1; a < argc; a++) {
    if (std::strcmp(argv[a], "--table") == 0) {
      print_table = true;
    } else if (std::strcmp(argv[a], "--halve") == 0) {
      halve = true;
    } else if (std::strcmp(argv[a], "--format") == 0 && a + 1 < argc) {
      format_text = argv[++a];
    } else {
      format_text = "";  // the usage below
    }
  }
  if ((halve && format_text == nullptr) ||
      (format_text != nullptr && !parse_format(format_text, halve, custom, custom_name))) {
    std::printf("usage: range_tests [--table] [--format I.F [--halve]] (I + F 32 or fewer; --halve: b1, a1 halved)\n");
    return 2;
  }
  const bool with_custom = custom_name[0] != '\0';
  print_table = print_table && !with_custom;  // the tables are the built in formats'
  const int random_settings = print_table || with_custom ? TABLE_RANDOM_SETTINGS : QUICK_RANDOM_SETTINGS;
  const double gains[] = {-24, -18, -12, -6, -3, 0, 3, 6, 12, 18, 24};
  const double qs[] = {0.1, 0.2, 0.3, 0.5, 0.707106781186548, 1.0, 2.0, 5.0, 10.0, 20.0};
  const double ripples[] = {0.1, 0.5, 1.0, 3.0};
  const BiquadFormat *formats[2] = {&TI_TAS58XX_EQ_FORMAT, &TI_TAS57XX_EQ_FORMAT};
  const char *format_names[2] = {"5.27", "1.23"};
  const int format_count = with_custom ? 1 : 2;
  if (with_custom) {
    formats[0] = &*custom;
    format_names[0] = custom_name;
  }
  long failures = 0;
  // the highest frequency at which some filter is not within 0.1 dB (or not stable) after rounding, per format, sample
  // rate and Q (filters without a Q count for every Q): above it everything is
  std::map<std::tuple<int, double, double>, double> highest_bad;
  // the same for typical settings: Q 0.5 to 5, gain -12 to +12 dB (per format and sample rate)
  std::map<std::tuple<int, double>, double> highest_bad_typical;
  // typical settings: Q 0.5 to 5 and gain -12 to +12 dB
  const auto is_typical = [](bool with_q, double q, double g) {
    return std::fabs(g) <= 12.0 && (!with_q || (q >= 0.5 && q <= 5.0));
  };
  const auto bad = [&](int k, double fs, double q, bool with_q, double f, Stat &st, double g) {
    const bool typical = is_typical(with_q, q, g);
    if (typical) {
      double &h = highest_bad_typical[{k, fs}];
      if (f > h)
        h = f;
    }
    for (int i = 0; i < RATE_COUNT; i++)
      if (RATES[i] == fs) {
        st.highest_bad[k][i] = std::fmax(st.highest_bad[k][i], f);
        if (typical)
          st.typical_bad[k][i] = std::fmax(st.typical_bad[k][i], f);
      }
    for (const double each : qs)
      if (!with_q || each == q) {
        double &h = highest_bad[{k, fs, each}];
        if (f > h)
          h = f;
      }
  };

  // One setting of one type at one frequency: layer 1 (finite, stable, defining property), then layer 2 (rounding)
  const auto run_case = [&](const TypeInfo &type, Stat &s, double fs, double f, double g, double q, double r) {
    const double w0 = 2.0 * PI * f / fs;
    const bool with_q = type.uses == Uses::GAIN_Q || type.uses == Uses::Q;
    const bool with_ripple = type.uses == Uses::GAIN_RIPPLE;
    const DesignResult design = design_formula_biquad(fs, type.type, f, g, q, r);
    const Biquad b = design.biquad;
    // the analog-matched peak refuses a half bandwidth of pi / 2 or more (worked out here as FILTERS.md gives it):
    // not a case; any other refusal gives the flat biquad, which fails the defining property below
    if (type.type == FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED) {
      const double big_g = std::pow(10.0, std::fabs(g) / 20.0), x = (PI / w0) * (PI / w0), y = (1.0 - x) * (1.0 - x);
      const double g1 = std::sqrt((y + x * big_g / (q * q)) / (y + x / (big_g * q * q))), gb2 = g1 * big_g;
      if (gb2 > 1.0 && !(0.5 * w0 * std::sqrt((big_g - g1) / (q * q * (gb2 - 1.0))) < PI / 2.0))
        return;
    }
    // a band wider than everything up to Nyquist is an impossible input (the flat biquad): not a case
    const bool tan_type = type.type == FilterFormula::FILTER_FORMULA_NOTCH ||
                          type.type == FilterFormula::FILTER_FORMULA_BAND_PASS ||
                          type.type == FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER ||
                          type.type == FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK;
    if (tan_type && !(w0 / (2.0 * q) < PI / 2.0))
      return;
    // the centred band pass: a band reaching below 0 or above Nyquist is impossible too
    if (type.type == FilterFormula::FILTER_FORMULA_BAND_PASS && !(w0 / (2.0 * q) < w0 && w0 + w0 / (2.0 * q) < PI))
      return;
    s.cases++;
    if (!finite(b)) {
      s.not_finite++;
      return;
    }
    if (!stable(b))
      s.unstable++;
    const double e = property_error(type.type, b, w0, g, q, r);
    if (e > PROPERTY_TOLERANCE_DB) {
      s.property_failed++;
      if (e > s.worst_property) {
        s.worst_property = e;
        s.pf_fs = fs, s.pf_f = f, s.pf_g = g, s.pf_q = with_ripple ? r : q;
      }
    }
    for (int k = 0; k < format_count; k++) {
      Biquad rounded;
      if (!round_trip(*formats[k], b, rounded)) {
        s.r_failed[k]++;
        bad(k, fs, q, with_q, f, s, g);
        continue;
      }
      if (!stable(rounded)) {
        s.r_unstable[k]++;
        bad(k, fs, q, with_q, f, s, g);
        continue;
      }
      // response error over the audio band, where the response is within 40 dB of the filter's own peak:
      // the part that matters audibly (a stop band floor, or a notch's depth, below that is not counted)
      std::vector<double> ws;
      for (double x = 10.0; x < 0.49 * fs && x <= 20000.0; x *= CHECK_STEP)
        ws.push_back(2.0 * PI * x / fs);
      ws.push_back(w0);
      double peak = -1e9;
      for (const double w : ws)
        peak = std::fmax(peak, db(b, w));
      double err = 0.0;
      for (const double w : ws) {
        const double exact = db(b, w);
        if (exact > peak - 40.0)
          err = std::fmax(err, std::fabs(db(rounded, w) - exact));
      }
      if (err > 0.1) {
        s.r_over_01[k]++;
        bad(k, fs, q, with_q, f, s, g);
      }
      if (err > 1.0)
        s.r_over_1[k]++;
      if (err > s.r_worst[k]) {
        s.r_worst[k] = err;
        s.worst_fs[k] = fs, s.worst_f[k] = f, s.worst_g[k] = g, s.worst_q[k] = with_ripple ? r : q;
      }
    }
  };

  std::printf("%-22s %8s %6s %6s %6s %9s", "type", "cases", "nonfin", "unstab", "propty", "worst dB");
  for (int k = 0; k < format_count; k++)
    std::printf(" | %s: rejected / >0.1 dB / >1 dB / worst%*s", format_names[k],
                static_cast<int>(std::strlen(format_names[k]) < 4 ? 4 - std::strlen(format_names[k]) : 0), "");
  std::printf("\n");
  std::vector<Stat> stats;
  unsigned type_number = 0;
  for (const TypeInfo &type : TYPES) {
    Stat s;
    const bool with_gain = type.uses == Uses::GAIN_Q || type.uses == Uses::GAIN || type.uses == Uses::GAIN_RIPPLE;
    const bool with_q = type.uses == Uses::GAIN_Q || type.uses == Uses::Q;
    const bool with_ripple = type.uses == Uses::GAIN_RIPPLE;
    std::mt19937_64 random(RANDOM_SEED + type_number++);
    for (const double fs : RATES) {
      const double top = std::fmin(20000.0, 0.49 * fs);
      for (int i = 0; i < 60; i++) {
        const double f = 5.0 * std::pow(top / 5.0, i / 59.0);
        // the grid of settings
        for (const double g :
             with_gain ? std::vector<double>(std::begin(gains), std::end(gains)) : std::vector<double>{0.0})
          for (const double q : with_q ? std::vector<double>(std::begin(qs), std::end(qs)) : std::vector<double>{1.0})
            for (const double r :
                 with_ripple ? std::vector<double>(std::begin(ripples), std::end(ripples)) : std::vector<double>{0.5})
              run_case(type, s, fs, f, g, q, r);
        // random settings between the grid's: random_settings over the whole range, and as many in the typical range
        for (int set = 0; set < 2 * random_settings; set++) {
          const bool typical_range = set >= random_settings;
          const double g_limit = typical_range ? 12.0 : 24.0;
          const double q_low = typical_range ? 0.5 : 0.1, q_high = typical_range ? 5.0 : 20.0;
          const double g = with_gain ? std::uniform_real_distribution<double>(-g_limit, g_limit)(random) : 0.0;
          const double q =
              with_q ? q_low * std::pow(q_high / q_low, std::uniform_real_distribution<double>(0.0, 1.0)(random)) : 1.0;
          const double r = with_ripple ? std::uniform_real_distribution<double>(0.1, 3.0)(random) : 0.5;
          run_case(type, s, fs, f, g, q, r);
        }
      }
    }
    std::printf("%-22s %8ld %6ld %6ld %6ld %9.2g", type.name, s.cases, s.not_finite, s.unstable, s.property_failed,
                s.worst_property);
    for (int k = 0; k < format_count; k++)
      std::printf(" | %6ld %8ld %7ld %9.3g      ", s.r_failed[k], s.r_over_01[k], s.r_over_1[k], s.r_worst[k]);
    std::printf("\n");
    if (s.property_failed)
      std::printf("    worst property: fs %g f %.4g g %g q/ripple %g\n", s.pf_fs, s.pf_f, s.pf_g, s.pf_q);
    for (int k = 0; k < format_count; k++)
      if (s.r_worst[k] > 0.1)
        std::printf("    %s worst response: fs %g f %.4g g %g q/ripple %g (%.3g dB)\n", format_names[k], s.worst_fs[k],
                    s.worst_f[k], s.worst_g[k], s.worst_q[k], s.r_worst[k]);
    for (int k = 0; k < format_count; k++) {
      std::printf("    %s within 0.1 dB above (Hz) at 32k / 44.1k / 48k / 88.2k / 96k / 192k:", format_names[k]);
      for (int i = 0; i < RATE_COUNT; i++)
        std::printf(" %.4g", s.highest_bad[k][i] > 0 ? s.highest_bad[k][i] : 5.0);
      std::printf("\n");
    }
    // rounding results are reported, not failed; but a rounded filter that is unstable must have been rejected
    failures += s.not_finite + s.unstable + s.property_failed + s.r_unstable[0] + s.r_unstable[1];
    stats.push_back(s);
  }

  // layer 2 summary: above which frequency every filter type (every gain, ripple) is stable and within 0.1 dB
  for (int k = 0; k < format_count; k++) {
    std::printf("\n%s: every type within 0.1 dB and stable above (Hz), by Q:\n%10s", format_names[k], "rate / Q");
    for (const double q : qs)
      std::printf(" %7.3g", q);
    std::printf("\n");
    for (const double fs : RATES) {
      std::printf("%10g", fs);
      for (const double q : qs) {
        const auto it = highest_bad.find({k, fs, q});
        std::printf(" %7.4g", it == highest_bad.end() ? 5.0 : it->second);
      }
      std::printf("\n");
    }
  }

  for (int k = 0; k < format_count; k++) {
    std::printf("\n%s, typical settings (Q 0.5 to 5, gain -12 to +12 dB): every type within 0.1 dB above (Hz):",
                format_names[k]);
    for (const double fs : RATES) {
      const auto it = highest_bad_typical.find({k, fs});
      std::printf(" %g kHz %.4g;", fs / 1000.0, it == highest_bad_typical.end() ? 5.0 : it->second);
    }
  }
  std::printf("\n");

  if (print_table) {
    print_lowest_frequency_table(stats);
    print_gain_fit_table(qs);
    print_rounding_error_table();
    print_format_limits(stats);
  }

  std::printf("range tests: %ld failures (not finite, unstable, property)\n", failures);
  return failures == 0 ? 0 : 1;
}
