// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Runs micro-dsp's design_biquad(FilterType, ...) for every FilterType in every DAC profile, the design code of every
// formula (internal::design_formula), design_linkwitz_transform, all_pass_frequency_from_delay, design_gain_biquad,
// db_to_linear, q_from_octaves, bandwidth_hz_from_octaves, to_fixed_word, pack_biquad and calculate_gain_db, over
// grids, and prints JSON for the tests to check against the formulas of reference/ (reference/library.py builds and runs it).
#include <cstdio>
#include <initializer_list>

#include "design_internal.h"
#include "micro_dsp.h"
#include "micro_dsp_formats.h"

using namespace micro_dsp;
using micro_dsp::internal::FilterFormula;

// The FilterTypes of reference/profiles.py (PEAKING_EQ_ANALOG_MATCHED is checked with the formulas), each with the
// width it takes: Q, or a bandwidth in Hz, or none
enum class Width { Q, BANDWIDTH, NONE };
static const struct {
  const char *name;
  FilterType type;
  Width width;
} FILTERS[] = {
    {"EQUALIZER_BY_Q", FilterType::FILTER_TYPE_EQUALIZER_BY_Q, Width::Q},
    {"EQUALIZER_BY_BANDWIDTH", FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, Width::BANDWIDTH},
    {"PEAKING_EQ", FilterType::FILTER_TYPE_PEAKING_EQ, Width::Q},
    {"BASS_SHELF", FilterType::FILTER_TYPE_BASS_SHELF, Width::NONE},
    {"TREBLE_SHELF", FilterType::FILTER_TYPE_TREBLE_SHELF, Width::NONE},
    {"LOW_SHELF", FilterType::FILTER_TYPE_LOW_SHELF, Width::Q},
    {"HIGH_SHELF", FilterType::FILTER_TYPE_HIGH_SHELF, Width::Q},
    {"BUTTERWORTH_LOW_PASS_1", FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_1, Width::NONE},
    {"BUTTERWORTH_HIGH_PASS_1", FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1, Width::NONE},
    {"VARIABLE_Q_LOW_PASS_2", FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2, Width::Q},
    {"VARIABLE_Q_HIGH_PASS_2", FilterType::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2, Width::Q},
    {"BUTTERWORTH_LOW_PASS_2", FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2, Width::NONE},
    {"BUTTERWORTH_HIGH_PASS_2", FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2, Width::NONE},
    {"LINKWITZ_RILEY_LOW_PASS_2", FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2, Width::NONE},
    {"LINKWITZ_RILEY_HIGH_PASS_2", FilterType::FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2, Width::NONE},
    {"BESSEL_LOW_PASS_2", FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2, Width::NONE},
    {"BESSEL_HIGH_PASS_2", FilterType::FILTER_TYPE_BESSEL_HIGH_PASS_2, Width::NONE},
    {"CHEBYSHEV_LOW_PASS_2", FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2, Width::NONE},
    {"CHEBYSHEV_HIGH_PASS_2", FilterType::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2, Width::NONE},
    {"NOTCH", FilterType::FILTER_TYPE_NOTCH, Width::BANDWIDTH},
    {"BAND_PASS", FilterType::FILTER_TYPE_BAND_PASS, Width::BANDWIDTH},
    {"ALL_PASS_1", FilterType::FILTER_TYPE_ALL_PASS_1, Width::NONE},
    {"ALL_PASS_2", FilterType::FILTER_TYPE_ALL_PASS_2, Width::BANDWIDTH},
};
static constexpr int FILTER_COUNT = sizeof(FILTERS) / sizeof(FILTERS[0]);

// The sample rates of every grid: both rate families, 32 to 96 kHz
static const double RATES[] = {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0};

// design_biquad() for a FILTERS entry. The grid's q is a Q: for the filters that take a bandwidth it is passed as the
// bandwidth in Hz f / q (the equalizer by bandwidth is printed with that bandwidth as its q)
static DesignResult dac_design(int f, double fs, double freq, double gain, double q, const DacProfile &dac,
                               double ripple) {
  FilterSettings s{.gain_db = gain, .ripple_db = ripple};
  if (FILTERS[f].width == Width::Q)
    s.q = q;
  else if (FILTERS[f].width == Width::BANDWIDTH)
    s.bandwidth_hz = freq / q;
  return design_biquad(fs, dac, FILTERS[f].type, freq, s);
}

// FilterFormula (src/design_internal.h) in its enumeration order, without the FILTER_FORMULA_ prefix
static const char *const FORMULA_NAMES[] = {
    "ALL_PASS", "EQUALIZER", "PEAKING", "PEAKING_3DB_FROM_PEAK", "PEAKING_ANALOG_MATCHED", "BASS_SHELF",
    "TREBLE_SHELF", "LOW_SHELF", "HIGH_SHELF", "LOW_PASS_FIRST_ORDER", "HIGH_PASS_FIRST_ORDER", "LOW_PASS",
    "HIGH_PASS", "LOW_PASS_CHEBYSHEV", "HIGH_PASS_CHEBYSHEV", "NOTCH", "NOTCH_RBJ", "BAND_PASS", "BAND_PASS_RBJ",
    "ALL_PASS_FIRST_ORDER", "ALL_PASS_SECOND_ORDER", "ALL_PASS_SECOND_ORDER_RBJ"};
static constexpr int FORMULAS = sizeof(FORMULA_NAMES) / sizeof(FORMULA_NAMES[0]);
static_assert(static_cast<int>(FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ) == FORMULAS - 1,
              "FORMULA_NAMES follows the FilterFormula order");

// A list of values printed as a JSON array of arrays: open, one row at a time, close
static bool first_row = true;
static void open_list(const char *name) {
  std::printf(", \"%s\": [", name);
  first_row = true;
}
static void row(const char *text) {
  std::printf("%s[%s]", first_row ? "" : ",\n  ", text);
  first_row = false;
}
static void close_list() { std::printf("]"); }

static bool first = true;
static void print(const char *json_case, const Biquad &b) {
  std::printf("%s  {%s, \"coefficients\": [%.17g, %.17g, %.17g, %.17g, %.17g]}", first ? "" : ",\n", json_case, b.b0,
              b.b1, b.b2, b.a1, b.a2);
  first = false;
}

int main() {
  struct Profile { const char *name; const DacProfile *dac; } profiles[] = {
      {"STANDARD", &STANDARD_PROFILE},
      {"TI_TAS58XX", &TI_TAS58XX_PROFILE},
      {"TI_TAS57XX", &TI_TAS57XX_PROFILE},
      {"TI_AIC3XXX", &TI_AIC3XXX_PROFILE}};
  char text[320];
  std::printf("{\"library\": \"%s\", \"cases\": [\n", MICRO_DSP_VERSION);
  for (const Profile &p : profiles)
    for (int f = 0; f < FILTER_COUNT; f++)
      for (double fs : RATES)
        for (double freq : {50.0, 1000.0, 5000.0, 15000.0})
          for (double gain : {-6.0, 0.0, 3.1, 6.0, 6.9, 12.0})
            for (double q : {0.5, 1.0, 5.0}) {
              // the equalizer by bandwidth is printed with its bandwidth in Hz as q: a bandwidth of freq / q
              const double value = FILTERS[f].type == FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH ? freq / q : q;
              std::snprintf(text, sizeof text,
                            "\"profile\": \"%s\", \"filter\": \"%s\", \"fs\": %.17g, \"frequency_hz\": %.17g, "
                            "\"gain_db\": %.17g, \"q\": %.17g, \"ripple_db\": 0.5",
                            p.name, FILTERS[f].name, fs, freq, gain, value);
              print(text, dac_design(f, fs, freq, gain, q, *p.dac, 0.5).biquad);
            }
  for (double fs : RATES)
    for (double f0 : {30.0, 50.0, 80.0})
      for (double q0 : {0.5, 0.707, 1.2})
        for (double fp : {20.0, 35.0})
          for (double qp : {0.5, 0.707}) {
            std::snprintf(text, sizeof text,
                          "\"function\": \"linkwitz_transform\", \"fs\": %.17g, \"f0\": %.17g, \"q0\": %.17g, "
                          "\"fp\": %.17g, \"qp\": %.17g",
                          fs, f0, q0, fp, qp);
            print(text, design_linkwitz_transform(fs, f0, q0, fp, qp).biquad);
          }
  for (int f = 0; f < FORMULAS; f++)
    for (double fs : RATES)
      for (double freq : {50.0, 1000.0, 5000.0, 15000.0})
        for (double gain : {-6.0, 0.0, 3.1, 6.0, 6.9, 12.0})
          for (double q : {0.5, 1.0, 5.0}) {
            const DesignResult d = internal::design_formula(fs, static_cast<FilterFormula>(f), freq, gain, q, 0.5,
                                                            ShelfRule::SHELF_RULE_BEYOND_6DB);
            std::snprintf(text, sizeof text,
                          "\"function\": \"design_formula\", \"formula\": \"%s\", \"fs\": %.17g, "
                          "\"frequency_hz\": %.17g, \"gain_db\": %.17g, \"q\": %.17g, \"ripple_db\": 0.5, \"ok\": %s",
                          FORMULA_NAMES[f], fs, freq, gain, q, d.ok ? "true" : "false");
            print(text, d.biquad);
          }
  std::printf("\n], \"all_pass_frequency_for_delay\": [");
  bool first_delay = true;
  // [fs, seconds, all_pass_frequency_from_delay(fs, seconds)]
  for (double fs : RATES)
    for (double seconds : {0.00001, 0.0001, 0.001, 0.003}) {
      std::printf("%s[%.17g, %.17g, %.17g]", first_delay ? "" : ", ", fs, seconds,
                  all_pass_frequency_from_delay(fs, seconds));
      first_delay = false;
    }
  std::printf("]");
  // [gain_db, invert, ok, b0, b1, b2, a1, a2]; 7000 dB overflows a double (ok false)
  open_list("design_gain_biquad");
  for (double gain : {-80.0, -6.0, 0.0, 3.1, 12.0, 24.0, 7000.0})
    for (bool invert : {false, true}) {
      const DesignResult d = design_gain_biquad(gain, invert);
      std::snprintf(text, sizeof text, "%.17g, %s, %s, %.17g, %.17g, %.17g, %.17g, %.17g", gain,
                    invert ? "true" : "false", d.ok ? "true" : "false", d.biquad.b0, d.biquad.b1, d.biquad.b2,
                    d.biquad.a1, d.biquad.a2);
      row(text);
    }
  close_list();
  // [gain_db, value]
  open_list("db_to_linear");
  for (double gain : {-200.0, -80.0, -6.0, -0.1, 0.0, 0.1, 3.1, 6.0, 12.0, 24.0, 120.0}) {
    std::snprintf(text, sizeof text, "%.17g, %.17g", gain, db_to_linear(gain));
    row(text);
  }
  close_list();
  // [octaves, fs, center_frequency, q]; octaves 0 and a centre at or above Nyquist are impossible (0)
  open_list("q_from_octaves");
  for (double octaves : {0.0, 0.1, 0.5, 1.0, 2.0, 3.0})
    for (double fs : RATES)
      for (double freq : {50.0, 1000.0, 10000.0, 20000.0, fs / 2}) {
        std::snprintf(text, sizeof text, "%.17g, %.17g, %.17g, %.17g", octaves, fs, freq,
                      q_from_octaves(fs, octaves, freq));
        row(text);
      }
  close_list();
  // [center_frequency, octaves, bandwidth]; octaves 0 is impossible (0)
  open_list("bandwidth_hz_from_octaves");
  for (double freq : {50.0, 1000.0, 10000.0})
    for (double octaves : {0.0, 0.1, 1.0, 3.0}) {
      std::snprintf(text, sizeof text, "%.17g, %.17g, %.17g", freq, octaves, bandwidth_hz_from_octaves(octaves, freq));
      row(text);
    }
  close_list();
  // [value, fraction_bits, full_scale, word]; values beyond the format saturate
  open_list("to_fixed_word");
  for (double value : {0.0, 0.25, -0.5, 0.1, -0.1, 1.0, -1.0, 0.999, 15.99, 16.0, -16.0, -17.0, 1e10, -1e10})
    for (int bits : {23, 27, 31})
      for (Scale scale : {Scale::SCALE_POWER_OF_TWO, Scale::SCALE_FULL_SCALE}) {
        std::snprintf(text, sizeof text, "%.17g, %d, %s, %ld", value, bits,
                      scale == Scale::SCALE_FULL_SCALE ? "true" : "false",
                      static_cast<long>(to_fixed_word(value, static_cast<uint8_t>(bits), scale)));
        row(text);
      }
  close_list();
  // Every FilterType in each format, designed by its DAC's profile (an impossible input is left out): [format, profile,
  // filter, fs, frequency_hz, gain_db, q, ripple_db, ok, numerator_scale, the bytes in hexadecimal]
  open_list("pack_biquad");
  const struct {
    const char *name;
    const BiquadFormat *format;
    const char *profile_name;
    const DacProfile *dac;
  } formats[] = {
      {"TI_TAS58XX_EQ_FORMAT", &TI_TAS58XX_EQ_FORMAT, "TI_TAS58XX", &TI_TAS58XX_PROFILE},
      {"TI_TAS57XX_EQ_FORMAT", &TI_TAS57XX_EQ_FORMAT, "TI_TAS57XX", &TI_TAS57XX_PROFILE},
      {"TI_TAS57XX_BASS_ENHANCER_FORMAT", &TI_TAS57XX_BASS_ENHANCER_FORMAT, "TI_TAS57XX", &TI_TAS57XX_PROFILE},
      {"TI_AIC32X4_EQ_FORMAT", &TI_AIC32X4_EQ_FORMAT, "TI_AIC3XXX", &TI_AIC3XXX_PROFILE},
  };
  for (const auto &p : formats)
    for (int f = 0; f < FILTER_COUNT; f++)
      for (double fs : {48000.0, 88200.0, 96000.0})
        for (double freq : {5.0, 47.0, 333.3, 1000.0, 5300.0, 20000.0})
          for (double gain : {-24.0, -5.9, 3.1, 24.0})
            for (double q : {0.6, 1.3, 20.0}) {
              const DesignResult d = dac_design(f, fs, freq, gain, q, *p.dac, 0.5);
              if (!d.ok)
                continue;
              uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
              const PackResult packed = pack_biquad(*p.format, d.biquad, bytes);
              char hex[2 * MAX_PACKED_BIQUAD_BYTES + 1] = "";
              for (int i = 0; i < packed.bytes_written; i++)
                std::snprintf(hex + 2 * i, 3, "%02x", bytes[i]);
              const double value = FILTERS[f].type == FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH ? freq / q : q;
              std::snprintf(text, sizeof text,
                            "\"%s\", \"%s\", \"%s\", %.17g, %.17g, %.17g, %.17g, 0.5, %s, %.17g, \"%s\"", p.name,
                            p.profile_name, FILTERS[f].name, fs, freq, gain, value, packed.ok ? "true" : "false",
                            packed.numerator_scale, hex);
              row(text);
            }
  close_list();
  // chains of biquads and their gain at frequencies from 10 Hz to Nyquist: [fs, [biquads], [[frequency, gain_db]]].
  // No chain reaches the -200 dB floor (its rule is micro-dsp's own test), so none has a pass filter at its stop band
  open_list("calculate_gain_db");
  struct Band {
    FilterFormula formula;
    double frequency, gain_db, q;
  };
  const Band chains[][5] = {
      {{FilterFormula::FILTER_FORMULA_PEAKING, 1000.0, 6.0, 1.0}},
      {{FilterFormula::FILTER_FORMULA_LOW_SHELF, 100.0, 6.0, 0.707},
       {FilterFormula::FILTER_FORMULA_PEAKING, 1000.0, -3.0, 2.0},
       {FilterFormula::FILTER_FORMULA_TREBLE_SHELF, 8000.0, -4.0, 1.0},
       {FilterFormula::FILTER_FORMULA_NOTCH_RBJ, 50.0, 0.0, 5.0},
       {FilterFormula::FILTER_FORMULA_EQUALIZER, 3000.0, 9.0, 4.0}},
      {{FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK, 200.0, -12.0, 3.0},
       {FilterFormula::FILTER_FORMULA_HIGH_SHELF, 12000.0, 3.0, 0.5},
       {FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, 500.0, 0.0, 1.0}},
  };
  const int sizes[] = {1, 5, 3};
  for (double fs : RATES)
    for (int c = -1; c < 3; c++) {  // -1: no biquads (0 dB)
      Biquad biquads[5];
      const int n = c < 0 ? 0 : sizes[c];
      std::printf("%s[%.17g, [", first_row ? "" : ",\n  ", fs);
      first_row = false;
      for (int i = 0; i < n; i++) {
        const Band &b = chains[c][i];
        biquads[i] = internal::design_formula(fs, b.formula, b.frequency, b.gain_db, b.q, 0.5, ShelfRule::SHELF_RULE_BEYOND_6DB).biquad;
        std::printf("%s[%.17g, %.17g, %.17g, %.17g, %.17g]", i ? ", " : "", biquads[i].b0, biquads[i].b1,
                    biquads[i].b2, biquads[i].a1, biquads[i].a2);
      }
      std::printf("], [");
      bool first_gain = true;
      for (double freq : {10.0, 49.0, 100.0, 997.0, 3000.0, 5000.0, 15000.0, fs / 2}) {
        std::printf("%s[%.17g, %.17g]", first_gain ? "" : ", ", freq,
                    calculate_gain_db(fs, std::span<const Biquad>(biquads, n), freq));
        first_gain = false;
      }
      std::printf("]]");
    }
  close_list();
  std::printf("}\n");
  return 0;
}
