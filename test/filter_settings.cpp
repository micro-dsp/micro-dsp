// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// FilterSettings: the rules docs/API.md#filtersettings gives for design_biquad(). Each filter type takes one width: a Q,
// a bandwidth in Hz, or none. Both widths given is refused for every filter type, the width a filter type needs must be
// a finite number above 0, a width it does not use is ignored when it is 0, the gain and the ripple must be finite on
// every call, and the Chebyshev ripple must be above 0.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "micro_dsp.h"

using namespace micro_dsp;

enum class Width { Q, BANDWIDTH, NONE };

// The width each filter type takes, as the table of docs/API.md#filtertype gives it
static Width width_of(FilterType t) {
  switch (t) {
    case FilterType::FILTER_TYPE_EQUALIZER_BY_Q:
    case FilterType::FILTER_TYPE_PEAKING_EQ:
    case FilterType::FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED:
    case FilterType::FILTER_TYPE_LOW_SHELF:
    case FilterType::FILTER_TYPE_HIGH_SHELF:
    case FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2:
    case FilterType::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2:
      return Width::Q;
    case FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH:
    case FilterType::FILTER_TYPE_NOTCH:
    case FilterType::FILTER_TYPE_BAND_PASS:
    case FilterType::FILTER_TYPE_ALL_PASS_2:
      return Width::BANDWIDTH;
    default:
      return Width::NONE;
  }
}

static bool uses_gain(FilterType t) {  // the notch, band pass and all passes have no gain; it is checked all the same
  return t != FilterType::FILTER_TYPE_NOTCH && t != FilterType::FILTER_TYPE_BAND_PASS &&
         t != FilterType::FILTER_TYPE_ALL_PASS_1 && t != FilterType::FILTER_TYPE_ALL_PASS_2;
}

static bool is_chebyshev(FilterType t) {
  return t == FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2 || t == FilterType::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2;
}

static int failures = 0;
static void expect(bool ok, const char *what, int profile, int type) {
  if (!ok) {
    failures++;
    std::printf("  FAIL: %s (profile %d, filter type %d)\n", what, profile, type);
  }
}

static bool flat(const Biquad &b) { return b.b0 == 1.0 && b.b1 == 0.0 && b.b2 == 0.0 && b.a1 == 0.0 && b.a2 == 0.0; }
static bool same(const Biquad &a, const Biquad &b) { return std::memcmp(&a, &b, sizeof(Biquad)) == 0; }

// A refused design: ok false and the flat biquad
static bool refused(const DesignResult &r) { return !r.ok && flat(r.biquad); }

int main() {
  constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
  constexpr double INF = std::numeric_limits<double>::infinity();
  const DacProfile *profiles[4] = {&STANDARD_PROFILE, &TI_TAS58XX_PROFILE, &TI_TAS57XX_PROFILE, &TI_AIC3XXX_PROFILE};
  constexpr double FS = 48000.0, F = 1000.0;
  long checks = 0;
  for (int p = 0; p < 4; p++)
    for (int t = 0; t <= static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_2); t++) {
      const DacProfile &dac = *profiles[p];
      const FilterType type = static_cast<FilterType>(t);
      const Width width = width_of(type);
      // the settings that work: the width the filter type takes, a gain, the default ripple
      FilterSettings good{.gain_db = 3.0};
      if (width == Width::Q)
        good.q = 1.4;
      else if (width == Width::BANDWIDTH)
        good.bandwidth_hz = 200.0;
      const DesignResult base = design_biquad(FS, dac, type, F, good);
      checks++;
      expect(base.ok, "the settings of the filter type design", p, t);

      // both widths given: refused for every filter type, even one that uses neither
      FilterSettings both = good;
      both.q = 1.4;
      both.bandwidth_hz = 200.0;
      checks++;
      expect(refused(design_biquad(FS, dac, type, F, both)), "both q and bandwidth_hz given", p, t);
      both.q = NaN;  // not 0, so given
      checks++;
      expect(refused(design_biquad(FS, dac, type, F, both)), "q NaN and bandwidth_hz given", p, t);

      // the width the filter type takes: missing (0), or not a finite number above 0
      if (width != Width::NONE)
        for (const double bad : {0.0, -1.0, -0.0, NaN, INF, -INF}) {
          FilterSettings s = good;
          (width == Width::Q ? s.q : s.bandwidth_hz) = bad;
          checks++;
          expect(refused(design_biquad(FS, dac, type, F, s)), "the width the filter type takes is not usable", p, t);
        }

      // the width a filter type does not use is ignored when it is 0, and the other one is the one given
      if (width == Width::NONE)
        for (const double ignored : {0.0}) {
          FilterSettings s = good;
          s.q = ignored;
          s.bandwidth_hz = ignored;
          checks++;
          expect(same(design_biquad(FS, dac, type, F, s).biquad, base.biquad), "a width not used is ignored", p, t);
        }
      if (width == Width::Q) {  // a bandwidth is 0: the same as the settings of the filter type
        FilterSettings s = good;
        s.bandwidth_hz = 0.0;
        checks++;
        expect(same(design_biquad(FS, dac, type, F, s).biquad, base.biquad), "bandwidth_hz 0 is not given", p, t);
      }

      // the gain and the ripple must be finite on every call, even where the filter type does not use them
      for (const double bad : {NaN, INF, -INF}) {
        FilterSettings s = good;
        s.gain_db = bad;
        checks++;
        expect(refused(design_biquad(FS, dac, type, F, s)), "gain_db not finite", p, t);
        s = good;
        s.ripple_db = bad;
        checks++;
        expect(refused(design_biquad(FS, dac, type, F, s)), "ripple_db not finite", p, t);
      }

      // a ripple that is finite is ignored by every filter type but the Chebyshev pair, which needs it above 0
      for (const double ripple : {0.0, -0.5, 0.25, 6.0}) {
        FilterSettings s = good;
        s.ripple_db = ripple;
        const DesignResult r = design_biquad(FS, dac, type, F, s);
        checks++;
        if (is_chebyshev(type) && !(ripple > 0.0))
          expect(refused(r), "a Chebyshev ripple of 0 or below", p, t);
        else if (!is_chebyshev(type))
          expect(same(r.biquad, base.biquad), "a ripple a filter type does not use is ignored", p, t);
        else
          expect(r.ok && !same(r.biquad, base.biquad), "a Chebyshev ripple above 0", p, t);
      }

      // the gain of a filter type that has none changes nothing (the notch, the band pass, the all passes)
      if (!uses_gain(type)) {
        FilterSettings s = good;
        s.gain_db = -12.0;
        checks++;
        expect(same(design_biquad(FS, dac, type, F, s).biquad, base.biquad), "a gain a filter type does not use", p, t);
      }
    }

  // the default ripple is 0.5 dB, and a profile's fixed Q makes q unused: a q given to a Butterworth filter changes nothing
  {
    const FilterSettings defaults{};
    expect(defaults.ripple_db == 0.5 && defaults.gain_db == 0.0 && defaults.q == 0.0 && defaults.bandwidth_hz == 0.0,
           "the defaults of FilterSettings", 0, 0);
    const Biquad plain =
        design_biquad(FS, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2, 2000.0, {}).biquad;
    const Biquad with_q =
        design_biquad(FS, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2, 2000.0, {.q = 5.0}).biquad;
    expect(same(plain, with_q), "a q given to a Butterworth filter is ignored", 2, 12);
    const Biquad chebyshev_default =
        design_biquad(FS, STANDARD_PROFILE, FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2, 2000.0, {}).biquad;
    const Biquad chebyshev_half =
        design_biquad(FS, STANDARD_PROFILE, FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2, 2000.0, {.ripple_db = 0.5}).biquad;
    expect(same(chebyshev_default, chebyshev_half), "the default ripple is 0.5 dB", 0, 18);
    checks += 3;
  }

  // a bandwidth that gives no Q: on the prewarped axis (the TAS57xx equalizer) a bandwidth at or above sample_rate / 2
  expect(refused(design_biquad(FS, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, F,
                               {.gain_db = 3.0, .bandwidth_hz = FS / 2.0})),
         "a prewarped bandwidth at Nyquist", 2, 1);
  expect(design_biquad(FS, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, F,
                       {.gain_db = 3.0, .bandwidth_hz = FS / 2.0})
             .ok,
         "the same bandwidth by f / BW is a Q of 1/24", 1, 1);
  checks += 2;

  std::printf("filter settings: %ld checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
