// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// DAC profiles: design_biquad(rate, profile, type, ...).biquad must give exactly the formula and Q each profile
// names (docs/ADDING_A_DAC.md), the TAS57xx shelf rule must move the frequency from +-6 dB, and the helpers and the C
// interface must agree with the C++ functions.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "design_internal.h"
#include "formula_design.h"
#include "micro_dsp.h"
#include "micro_dsp_c.h"
#include "micro_dsp_formats.h"

using micro_dsp::Biquad;
using micro_dsp::DacProfile;
using micro_dsp::FilterSettings;
using micro_dsp::FilterType;
using micro_dsp::FilterFormula;

static constexpr double PI = 3.14159265358979323846;
static int failures = 0;

static bool same(const Biquad &a, const Biquad &b) { return std::memcmp(&a, &b, sizeof(Biquad)) == 0; }

// The largest difference in dB between two filters' responses, 20 Hz to 20 kHz at 48 kHz, 12 points an octave
static double response_difference(const Biquad &a, const Biquad &b) {
  double worst = 0.0;
  for (double f = 20.0; f <= 20000.0; f *= 1.0594630943592953)
    worst = std::fmax(
        worst, std::fabs(micro_dsp::calculate_gain_db(48000.0, a, f) - micro_dsp::calculate_gain_db(48000.0, b, f)));
  return worst;
}

static void expect(bool ok, const char *what) {
  if (!ok) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

struct Case {
  FilterType type;
  FilterFormula formula;
  int q_from;  // 0 the caller's q, 1 Butterworth, 2 Bessel, 3 Linkwitz-Riley
};

// Every FilterType whose formula does not depend on the profile's formula choices (the shelves are below), with the Q it
// takes
static const Case FIXED[] = {
    {FilterType::FILTER_TYPE_PEAKING_EQ, FilterFormula::FILTER_FORMULA_PEAKING, 0},
    {FilterType::FILTER_TYPE_LOW_SHELF, FilterFormula::FILTER_FORMULA_LOW_SHELF, 0},
    {FilterType::FILTER_TYPE_HIGH_SHELF, FilterFormula::FILTER_FORMULA_HIGH_SHELF, 0},
    {FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_1, FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER, 0},
    {FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1, FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER, 0},
    {FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2, FilterFormula::FILTER_FORMULA_LOW_PASS, 0},
    {FilterType::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2, FilterFormula::FILTER_FORMULA_HIGH_PASS, 0},
    {FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2, FilterFormula::FILTER_FORMULA_LOW_PASS, 1},
    {FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2, FilterFormula::FILTER_FORMULA_HIGH_PASS, 1},
    {FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2, FilterFormula::FILTER_FORMULA_LOW_PASS, 3},
    {FilterType::FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2, FilterFormula::FILTER_FORMULA_HIGH_PASS, 3},
    {FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2, FilterFormula::FILTER_FORMULA_LOW_PASS, 2},
    {FilterType::FILTER_TYPE_BESSEL_HIGH_PASS_2, FilterFormula::FILTER_FORMULA_HIGH_PASS, 2},
    {FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2, FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV, 0},
    {FilterType::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2, FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV, 0},
    {FilterType::FILTER_TYPE_ALL_PASS_1, FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER, 0},
};

// What each profile's choices give: the formula for each filter type that depends on the profile
struct Expected {
  const DacProfile *dac;
  FilterFormula equalizer_by_q, equalizer_by_bandwidth, notch, band_pass, all_pass_second_order;
  bool prewarped;
};

static const Expected PROFILES[] = {
    {&micro_dsp::STANDARD_PROFILE, FilterFormula::FILTER_FORMULA_PEAKING, FilterFormula::FILTER_FORMULA_PEAKING,
     FilterFormula::FILTER_FORMULA_NOTCH_RBJ, FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ,
     FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ, false},
    {&micro_dsp::TI_TAS58XX_PROFILE, FilterFormula::FILTER_FORMULA_EQUALIZER, FilterFormula::FILTER_FORMULA_EQUALIZER,
     FilterFormula::FILTER_FORMULA_NOTCH, FilterFormula::FILTER_FORMULA_BAND_PASS,
     FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, false},
    {&micro_dsp::TI_TAS57XX_PROFILE, FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK,
     FilterFormula::FILTER_FORMULA_EQUALIZER, FilterFormula::FILTER_FORMULA_NOTCH, FilterFormula::FILTER_FORMULA_BAND_PASS,
     FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, true},
    {&micro_dsp::TI_AIC3XXX_PROFILE, FilterFormula::FILTER_FORMULA_PEAKING, FilterFormula::FILTER_FORMULA_EQUALIZER,
     FilterFormula::FILTER_FORMULA_NOTCH, FilterFormula::FILTER_FORMULA_BAND_PASS,
     FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, true},
};

static double pi_tan_q(double bandwidth, double fs, double f) {  // reference for the prewarped Q
  return PI * f / (fs * std::tan(PI * bandwidth / fs));
}

// design_biquad() against the formula and Q the profile names, designed by the formula code itself
static void check_mappings() {
  const double rates[] = {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0};
  const double frequencies[] = {31.5, 100.0, 1000.0, 6300.0, 16000.0};
  const double gains[] = {-12.0, -6.0, -3.0, 0.0, 3.0, 6.0, 12.0};
  const double qs[] = {0.5, 0.707, 1.4, 4.0};
  int compared = 0;
  for (const Expected &e : PROFILES) {
    const DacProfile &dac = *e.dac;
    const double fixed_q[] = {0.0, dac.q_butterworth, dac.q_bessel, 0.5};
    for (double fs : rates)
      for (double f : frequencies)
        for (double g : gains)
          for (double q : qs) {
            const FilterSettings by_q{.gain_db = g, .q = q, .ripple_db = 1.0};
            for (const Case &c : FIXED) {
              const double cq = c.q_from == 0 ? q : fixed_q[c.q_from];
              compared++;
              if (!same(micro_dsp::design_biquad(fs, dac, c.type, f, by_q).biquad,
                        micro_dsp::design_formula_biquad(fs, c.formula, f, g, cq, 1.0).biquad)) {
                std::printf("  profile %d, filter type %d at %g Hz\n", static_cast<int>(&e - PROFILES), static_cast<int>(c.type), f);
                expect(false, "fixed formula");
              }
            }
            const double bandwidth = f / q;
            const double band_q = f / bandwidth;  // the Q the library makes of a bandwidth: f / BW on every profile
            const FilterSettings by_bandwidth{.gain_db = g, .bandwidth_hz = bandwidth, .ripple_db = 1.0};
            compared++;
            expect(same(micro_dsp::design_biquad(fs, dac, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, f, by_q).biquad,
                        micro_dsp::design_formula_biquad(fs, e.equalizer_by_q, f, g, q, 1.0).biquad),
                   "the profile's equalizer by Q");
            const struct {
              FilterType type;
              FilterFormula formula;
            } chosen[] = {{FilterType::FILTER_TYPE_NOTCH, e.notch},
                          {FilterType::FILTER_TYPE_BAND_PASS, e.band_pass},
                          {FilterType::FILTER_TYPE_ALL_PASS_2, e.all_pass_second_order}};
            for (const auto &c : chosen) {
              compared++;
              expect(same(micro_dsp::design_biquad(fs, dac, c.type, f, by_bandwidth).biquad,
                          micro_dsp::design_formula_biquad(fs, c.formula, f, g, band_q, 1.0).biquad),
                     "the profile's formula for a bandwidth");
            }
            // the equalizer by bandwidth: the profile's rule for the Q, then the profile's formula; kept below Nyquist
            if (bandwidth < 0.45 * fs) {
              // a centre at or above Nyquist is refused (Q 0), as the prewarped rule does on its own
              const double eq_q = e.prewarped    ? micro_dsp::internal::q_from_prewarped_bandwidth(bandwidth, fs, f)
                                  : f < 0.5 * fs ? f / bandwidth
                                                 : 0.0;
              const double helper_q = micro_dsp::internal::q_from_bandwidth_hz(fs, dac.bandwidth_to_q, bandwidth, f);
              compared++;
              expect(helper_q == eq_q, "q_from_bandwidth_hz: the profile's rule");
              expect(same(micro_dsp::design_biquad(fs, dac, FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, f,
                                                   by_bandwidth)
                              .biquad,
                          micro_dsp::design_formula_biquad(fs, e.equalizer_by_bandwidth, f, g, eq_q, 1.0).biquad),
                     "the equalizer by bandwidth");
            }
          }
  }
  std::printf("profile mappings: %d compared\n", compared);
}

// The shelf rules: TAS58xx is the formula level's BASS_SHELF; TAS57xx moves the frequency from +-6 dB; STANDARD_PROFILE is
// the RBJ shelf at Q 1/sqrt(2) with the frequency at the half gain point
static void check_shelves() {
  const double gains[] = {-24.0, -12.0, -6.5, -6.0, -5.9, -4.0, 0.0, 4.0, 5.9, 6.0, 6.5, 12.0, 24.0};
  const double frequencies[] = {50.0, 100.0, 1000.0, 5000.0};
  for (int treble = 0; treble <= 1; treble++) {
    const FilterType filter = treble ? FilterType::FILTER_TYPE_TREBLE_SHELF : FilterType::FILTER_TYPE_BASS_SHELF;
    const FilterFormula type =
        treble ? FilterFormula::FILTER_FORMULA_TREBLE_SHELF : FilterFormula::FILTER_FORMULA_BASS_SHELF;
    const FilterFormula plain =
        treble ? FilterFormula::FILTER_FORMULA_HIGH_SHELF : FilterFormula::FILTER_FORMULA_LOW_SHELF;
    for (double f : frequencies)
      for (double g : gains) {
        const FilterSettings gain_only{.gain_db = g};
        const Biquad formula = micro_dsp::design_formula_biquad(48000.0, type, f, g, 0.0).biquad;
        expect(same(micro_dsp::design_biquad(48000.0, micro_dsp::TI_TAS58XX_PROFILE, filter, f, gain_only).biquad, formula),
               "TAS58xx shelf = formula level");
        const Biquad standard = micro_dsp::design_biquad(48000.0, micro_dsp::STANDARD_PROFILE, filter, f, gain_only).biquad;
        const Biquad rbj = g == 0.0
                               ? micro_dsp::FLAT_BIQUAD
                               : micro_dsp::design_formula_biquad(48000.0, plain, f, g, 0.70710678118654752440).biquad;
        expect(same(standard, rbj), "STANDARD_PROFILE shelf = RBJ shelf at Q 1/sqrt(2)");
        const Biquad tas57 = micro_dsp::design_biquad(48000.0, micro_dsp::TI_TAS57XX_PROFILE, filter, f, gain_only).biquad;
        expect(same(micro_dsp::design_biquad(48000.0, micro_dsp::TI_AIC3XXX_PROFILE, filter, f, gain_only).biquad, tas57),
               "AIC3xxx shelf = TAS57xx shelf");
        if (std::fabs(g) == 6.0) {
          // the frequency moves by r = (G - 2 / G)^(1/4) on the tan(w / 2) axis
          const double big_g = std::pow(10.0, 6.0 / 20.0);
          const double r = std::pow(big_g - 2.0 / big_g, 0.25);
          const double t = std::tan(PI * f / 48000.0);
          const double moved = 48000.0 / PI * std::atan(treble ? t / r : t * r);
          // the same filter by another route (the frequency moved first, then designed): the same to rounding
          const Biquad expected =
              micro_dsp::design_formula_biquad(48000.0, plain, moved, g, 0.70710678118654752440).biquad;
          expect(response_difference(tas57, expected) < 1e-8, "TAS57xx shelf at 6 dB moved");
          expect(!same(tas57, formula), "TAS57xx shelf at 6 dB differs from TAS58xx");
          if (!treble && f == 100.0 && g > 0.0)
            expect(std::fabs(moved - 99.8217) < 0.001, "TAS57xx 100 Hz shelf at 6 dB designed at 99.82 Hz");
        } else {
          expect(same(tas57, formula), "TAS57xx shelf away from 6 dB = TAS58xx");
        }
      }
  }
}

// 9.23 gains as the manufacturer's tuning software for TAS5805M writes them (channel volume and input mixer, D10min
// export and readings, 2026-11-06): to_fixed_word(db_to_linear(gain_db), 23); its lowest setting, -110 dB, is written
// as 0
static void check_9_23() {
  const struct {
    double gain_db;
    uint32_t word;
  } TOOL[] = {
      {10.0, 0x0194C584},   {-18.0, 0x00101D3F},  {-10.0, 0x00287A27}, {8.0, 0x0141857F},   {18.0, 0x03F8BD7A},
      {-100.0, 0x00000054}, {-109.0, 0x0000001E}, {0.0, 0x00800000},   {-110.0, 0x0000001B}};  // channel volume at -110
                                                                                               // dB is calculated (the
                                                                                               // input mixer writes 0
                                                                                               // there)
  for (const auto &t : TOOL)
    expect(static_cast<uint32_t>(micro_dsp::to_fixed_word(micro_dsp::db_to_linear(t.gain_db), 23)) == t.word,
           "9.23 gain as the tool writes it");
}

static void check_helpers() {
  check_9_23();
  // octaves to Hz: 1 octave about 1 kHz is 707.1 Hz; Q = f / BW gives the analog relation 1 / Q = 2 sinh(ln 2 / 2 N)
  const double one_octave = micro_dsp::bandwidth_hz_from_octaves(1.0, 1000.0);
  expect(std::fabs(one_octave - 1000.0 * (std::sqrt(2.0) - 1.0 / std::sqrt(2.0))) < 1e-9, "1 octave in Hz");
  for (double n = 0.1; n < 4.0; n += 0.1) {
    const double q = 1000.0 / micro_dsp::bandwidth_hz_from_octaves(n, 1000.0);
    expect(std::fabs(1.0 / q - 2.0 * std::sinh(std::log(2.0) / 2.0 * n)) < 1e-12, "analog octave relation");
  }
  expect(micro_dsp::bandwidth_hz_from_octaves(1.0, 0.0) == 0.0, "octaves: no frequency");
  expect(micro_dsp::bandwidth_hz_from_octaves(0.0, 1000.0) == 0.0, "octaves: no width");
  expect(micro_dsp::bandwidth_hz_from_octaves(NAN, 1000.0) == 0.0, "octaves: NaN");
  // prewarped bandwidth: against tan
  for (double bw = 10.0; bw < 20000.0; bw *= 1.7) {
    const double q = micro_dsp::internal::q_from_prewarped_bandwidth(bw, 48000.0, 1000.0);
    expect(std::fabs(q / pi_tan_q(bw, 48000.0, 1000.0) - 1.0) < 1e-13, "prewarped Q");
  }
  expect(micro_dsp::internal::q_from_prewarped_bandwidth(0.0, 48000.0, 1000.0) == 0.0, "prewarped: no width");
  expect(micro_dsp::internal::q_from_prewarped_bandwidth(24000.0, 48000.0, 1000.0) == 0.0, "prewarped: Nyquist");
  expect(micro_dsp::internal::q_from_prewarped_bandwidth(NAN, 48000.0, 1000.0) == 0.0, "prewarped: NaN");
  // q_from_bandwidth_hz: impossible inputs give 0, and a bandwidth of 0 gives the flat biquad
  for (const DacProfile *dac : {&micro_dsp::STANDARD_PROFILE, &micro_dsp::TI_TAS57XX_PROFILE}) {
    const micro_dsp::BandwidthToQ rule = dac->bandwidth_to_q;
    expect(micro_dsp::internal::q_from_bandwidth_hz(48000.0, rule, 0.0, 1000.0) == 0.0, "bandwidth 0");
    expect(micro_dsp::internal::q_from_bandwidth_hz(48000.0, rule, NAN, 1000.0) == 0.0, "bandwidth NaN");
    expect(micro_dsp::internal::q_from_bandwidth_hz(48000.0, rule, 100.0, 24000.0) == 0.0, "frequency at Nyquist");
    expect(micro_dsp::internal::q_from_bandwidth_hz(NAN, rule, 100.0, 1000.0) == 0.0, "sample rate NaN");
    const micro_dsp::DesignResult d = micro_dsp::design_biquad(
        48000.0, *dac, FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, 1000.0, {.gain_db = 6.0});
    expect(!d.ok && same(d.biquad, micro_dsp::FLAT_BIQUAD), "equalizer by bandwidth 0 is flat");
  }
  expect(micro_dsp::internal::q_from_bandwidth_hz(48000.0, micro_dsp::BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, 200.0,
                                                  1000.0) == 5.0,
         "200 Hz at 1 kHz is Q 5");
  // docs/API.md#the-equalizers-of-the-manufacturers-tuning-software: the Qs it states, and on the TAS58xx the equalizer
  // by bandwidth is the equalizer by Q with Q = f / BW
  const double q58 =
      micro_dsp::internal::q_from_bandwidth_hz(96000.0, micro_dsp::TI_TAS58XX_PROFILE.bandwidth_to_q, 200.0, 1000.0);
  const double q57 =
      micro_dsp::internal::q_from_bandwidth_hz(48000.0, micro_dsp::TI_TAS57XX_PROFILE.bandwidth_to_q, 200.0, 1000.0);
  expect(q58 == 5.0 && std::fabs(q57 - 4.9997) < 5e-5, "the docs' bandwidth Qs");
  expect(same(micro_dsp::design_biquad(96000.0, micro_dsp::TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q,
                                       1000.0, {.gain_db = 3.0, .q = q58})
                  .biquad,
              micro_dsp::design_biquad(96000.0, micro_dsp::TI_TAS58XX_PROFILE,
                                       FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, 1000.0,
                                       {.gain_db = 3.0, .bandwidth_hz = 200.0})
                  .biquad),
         "TAS58xx: the equalizer by bandwidth is the equalizer by Q");
  expect(micro_dsp::internal::q_from_bandwidth_hz(48000.0, static_cast<micro_dsp::BandwidthToQ>(2), 200.0, 1000.0) ==
             0.0,
         "a rule out of range gives 0");
  // a filter type out of range is refused, with the flat biquad
  const micro_dsp::DesignResult out_of_range = micro_dsp::design_biquad(
      48000.0, micro_dsp::STANDARD_PROFILE, static_cast<FilterType>(200), 1000.0, {.gain_db = 6.0, .q = 1.0});
  expect(!out_of_range.ok && same(out_of_range.biquad, micro_dsp::FLAT_BIQUAD), "FilterType out of range");
  // a profile of the caller's own
  static constexpr DacProfile MINE{micro_dsp::EqualizerFormula::EQUALIZER_FORMULA_ZOLZER,
                                   micro_dsp::EqualizerFormula::EQUALIZER_FORMULA_RBJ,
                                   micro_dsp::BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW,
                                   micro_dsp::BandFormula::BAND_FORMULA_RBJ,
                                   micro_dsp::ShelfRule::SHELF_RULE_HALF_GAIN,
                                   0.7,
                                   0.6};
  expect(same(micro_dsp::design_biquad(48000.0, MINE, FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2, 1000.0, {}).biquad,
              micro_dsp::design_formula_biquad(48000.0, FilterFormula::FILTER_FORMULA_LOW_PASS, 1000.0, 0.0, 0.7).biquad),
         "a caller's own profile");
  expect(same(micro_dsp::design_biquad(48000.0, MINE, FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, 1000.0,
                                       {.gain_db = 3.0, .bandwidth_hz = 250.0})
                  .biquad,
              micro_dsp::design_formula_biquad(48000.0, FilterFormula::FILTER_FORMULA_PEAKING, 1000.0, 3.0, 4.0).biquad),
         "a caller's own profile: the equalizer by bandwidth is its own formula");
}

// validated: true for a filter type confirmed on that profile, as the table of docs/ADDING_A_DAC.md lists them, and
// false with ok false, for a caller's own profile that names none, and for each type it does not name
static void check_validated() {
  using T = FilterType;
  const auto names = [](std::initializer_list<T> list, T type) {
    for (const T t : list)
      if (t == type)
        return true;
    return false;
  };
  DacProfile mine = micro_dsp::TI_TAS58XX_PROFILE;
  mine.validated_types = micro_dsp::filter_type_mask({T::FILTER_TYPE_NOTCH});
  DacProfile none = micro_dsp::TI_TAS58XX_PROFILE;
  none.validated_types = 0;
  int confirmed[6] = {};
  for (int i = 0; i <= static_cast<int>(T::FILTER_TYPE_ALL_PASS_2); i++) {
    const T type = static_cast<T>(i);
    const bool by_bandwidth = names(
        {T::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, T::FILTER_TYPE_NOTCH, T::FILTER_TYPE_BAND_PASS, T::FILTER_TYPE_ALL_PASS_2},
        type);
    const FilterSettings settings{
        .gain_db = 3.0, .q = by_bandwidth ? 0.0 : 1.0, .bandwidth_hz = by_bandwidth ? 200.0 : 0.0, .ripple_db = 0.5};
    const bool tas58xx = !names({T::FILTER_TYPE_ALL_PASS_1}, type);
    const bool tas57xx =
        !names({T::FILTER_TYPE_PEAKING_EQ, T::FILTER_TYPE_LOW_SHELF, T::FILTER_TYPE_HIGH_SHELF,
                T::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2, T::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2,
                T::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2, T::FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2, T::FILTER_TYPE_ALL_PASS_1},
               type);
    const bool aic3xxx =
        !names({T::FILTER_TYPE_EQUALIZER_BY_Q, T::FILTER_TYPE_PEAKING_EQ, T::FILTER_TYPE_LOW_SHELF,
                T::FILTER_TYPE_HIGH_SHELF, T::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2, T::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2,
                T::FILTER_TYPE_BAND_PASS, T::FILTER_TYPE_ALL_PASS_1},
               type);
    const struct {
      const DacProfile *dac;
      bool want;
    } rows[6] = {{&micro_dsp::STANDARD_PROFILE, true},      {&micro_dsp::TI_TAS58XX_PROFILE, tas58xx},
                 {&micro_dsp::TI_TAS57XX_PROFILE, tas57xx}, {&micro_dsp::TI_AIC3XXX_PROFILE, aic3xxx},
                 {&mine, type == T::FILTER_TYPE_NOTCH},     {&none, false}};
    for (int p = 0; p < 6; p++) {
      const micro_dsp::DesignResult good = micro_dsp::design_biquad(48000.0, *rows[p].dac, type, 1000.0, settings);
      const micro_dsp::DesignResult bad = micro_dsp::design_biquad(48000.0, *rows[p].dac, type, 24000.0, settings);
      if (!good.ok || good.validated != rows[p].want)
        std::printf("  profile %d, filter type %d: ok %d, validated %d\n", p, i, good.ok, good.validated);
      expect(good.ok && good.validated == rows[p].want, "validated");
      expect(!bad.ok && !bad.validated, "validated false with ok false");
      confirmed[p] += good.validated;
    }
    const micro_dsp_filter_settings c{settings.gain_db, settings.q, settings.bandwidth_hz, settings.ripple_db};
    const micro_dsp_design_result r =
        micro_dsp_design_biquad(48000.0, micro_dsp_ti_aic3xxx_profile, static_cast<micro_dsp_filter_type>(i), 1000.0, &c);
    expect(r.ok && r.validated == aic3xxx, "C validated");
  }
  expect(confirmed[0] == 23 && confirmed[1] == 22 && confirmed[2] == 15 && confirmed[3] == 15 && confirmed[4] == 1 &&
             confirmed[5] == 0,
         "the number of confirmed types on each profile");
  expect(!micro_dsp::design_biquad(48000.0, micro_dsp::STANDARD_PROFILE, static_cast<T>(200), 1000.0, {}).validated,
         "FilterType out of range is not validated");
  expect(micro_dsp::design_gain_biquad(6.0).validated && !micro_dsp::design_gain_biquad(NAN).validated, "gain biquad");
  expect(micro_dsp::design_linkwitz_transform(48000.0, 50.0, 0.7, 20.0, 0.5).validated &&
             !micro_dsp::design_linkwitz_transform(48000.0, 50.0, 0.0, 20.0, 0.5).validated,
         "Linkwitz transform");
  expect(micro_dsp_design_gain_biquad(6.0, false).validated &&
             !micro_dsp_design_biquad(48000.0, nullptr, MICRO_DSP_FILTER_TYPE_NOTCH, 1000.0, nullptr).validated,
         "C gain biquad and NULL settings");
}

// The PCM512x shares the AIC3xxx's profile and format: the same biquads and bytes, and validated false
static void check_shared_setup() {
  const DacProfile &pcm = micro_dsp::TI_PCM512X_PROFILE;
  for (int i = 0; i <= static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_2); i++)
    for (const double f : {100.0, 1000.0, 15000.0})
      for (const double gain : {-9.0, 3.0})
        for (const bool by_q : {false, true}) {  // the width a filter type does not take is refused on both
          const FilterSettings settings{.gain_db = gain, .q = by_q ? 1.4 : 0.0, .bandwidth_hz = by_q ? 0.0 : 200.0};
          const FilterType type = static_cast<FilterType>(i);
          const micro_dsp::DesignResult d = micro_dsp::design_biquad(48000.0, pcm, type, f, settings);
          const micro_dsp::DesignResult shared =
              micro_dsp::design_biquad(48000.0, micro_dsp::TI_AIC3XXX_PROFILE, type, f, settings);
          expect(d.ok == shared.ok && same(d.biquad, shared.biquad) && !d.validated, "PCM512x design");
          uint8_t bytes[micro_dsp::MAX_PACKED_BIQUAD_BYTES] = {}, want[micro_dsp::MAX_PACKED_BIQUAD_BYTES] = {};
          const micro_dsp::PackResult packed = micro_dsp::pack_biquad<micro_dsp::TI_PCM512X_EQ_FORMAT>(d.biquad, bytes);
          expect(packed.ok && micro_dsp::pack_biquad(micro_dsp::TI_AIC32X4_EQ_FORMAT, d.biquad, want).ok &&
                     std::memcmp(bytes, want, sizeof(bytes)) == 0,
                 "PCM512x bytes");
        }
  expect(micro_dsp_ti_pcm512x_profile == &pcm && micro_dsp_ti_pcm512x_eq_format == micro_dsp_ti_aic32x4_eq_format,
         "PCM512x C handles");
}

static void check_c_interface() {
  const micro_dsp_dac_profile *handles[] = {micro_dsp_standard_profile, micro_dsp_ti_tas58xx_profile,
                                            micro_dsp_ti_tas57xx_profile, micro_dsp_ti_aic3xxx_profile};
  const DacProfile *profiles[] = {&micro_dsp::STANDARD_PROFILE, &micro_dsp::TI_TAS58XX_PROFILE,
                                  &micro_dsp::TI_TAS57XX_PROFILE, &micro_dsp::TI_AIC3XXX_PROFILE};
  for (int p = 0; p < 4; p++)
    for (int t = 0; t <= static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_2); t++)
      for (int widths = 0; widths < 3; widths++) {  // both widths (refused), the Q alone, the bandwidth alone
        const micro_dsp_filter_settings c_settings{3.0, widths == 2 ? 0.0 : 2.0, widths == 1 ? 0.0 : 250.0, 0.5};
        const FilterSettings cpp_settings{.gain_db = 3.0, .q = c_settings.q, .bandwidth_hz = c_settings.bandwidth_hz};
        const micro_dsp_biquad c =
            micro_dsp_design_biquad(48000.0, handles[p], static_cast<micro_dsp_filter_type>(t), 1000.0, &c_settings)
                .biquad;
        const Biquad cpp =
            micro_dsp::design_biquad(48000.0, *profiles[p], static_cast<FilterType>(t), 1000.0, cpp_settings).biquad;
        expect(same(Biquad{c.b0, c.b1, c.b2, c.a1, c.a2}, cpp), "C design_biquad");
      }
  const micro_dsp_filter_settings eq{3.0, 2.0, 0.0, 0.5};
  const micro_dsp_biquad c_null =
      micro_dsp_design_biquad(48000.0, nullptr, MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_Q, 1000.0, &eq).biquad;
  expect(same(Biquad{c_null.b0, c_null.b1, c_null.b2, c_null.a1, c_null.a2},
              micro_dsp::design_biquad(48000.0, micro_dsp::STANDARD_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q,
                                       1000.0, {.gain_db = 3.0, .q = 2.0})
                  .biquad),
         "C NULL = STANDARD_PROFILE");
  const micro_dsp_design_result no_settings =
      micro_dsp_design_biquad(48000.0, nullptr, MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_Q, 1000.0, nullptr);
  expect(!no_settings.ok && same(Biquad{no_settings.biquad.b0, no_settings.biquad.b1, no_settings.biquad.b2,
                                        no_settings.biquad.a1, no_settings.biquad.a2},
                                 micro_dsp::FLAT_BIQUAD),
         "C NULL settings give ok false");
  expect(same(Biquad{micro_dsp_flat_biquad.b0, micro_dsp_flat_biquad.b1, micro_dsp_flat_biquad.b2,
                     micro_dsp_flat_biquad.a1, micro_dsp_flat_biquad.a2},
              micro_dsp::FLAT_BIQUAD),
         "C flat biquad");
  expect(micro_dsp_bandwidth_hz_from_octaves(0.5, 1000.0) == micro_dsp::bandwidth_hz_from_octaves(0.5, 1000.0),
         "C octaves");
}

int main() {
  check_mappings();
  check_shelves();
  check_helpers();
  check_validated();
  check_shared_setup();
  check_c_interface();
  if (failures == 0)
    std::printf("DAC profiles: all checks passed\n");
  else
    std::printf("DAC profiles: %d failures\n", failures);
  return failures == 0 ? 0 : 1;
}
