// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The build options of src/selected_types.h: test/run.sh builds this with MICRO_DSP_SELECTED_FILTER_TYPES and some
// MICRO_DSP_WITH_<FILTER_TYPE> flags, and with MICRO_DSP_SELECTED_PROFILES and some MICRO_DSP_WITH_PROFILE_<PROFILE>
// flags, and passes the types and profiles it selected as bit masks. A design must work when its filter type is selected
// and its formula is one that a selected type uses on a selected profile (or on every profile), and give the flat biquad with ok false
// otherwise. The model of which formula each filter type and profile give is written out here, apart from the library's.
// usage: build_options <types mask> <profiles mask>; bit n of the types mask is FilterType n; bits 0 to 3 of the
// profiles mask are STANDARD, TI_TAS58XX, TI_TAS57XX, TI_AIC3XXX, and 16 means no profile selection (a profile of the caller's own
// can use any formula)
#include <cstdio>
#include <cstdlib>

#include "design_internal.h"
#include "micro_dsp.h"

using micro_dsp::FilterType;
using F = micro_dsp::internal::FilterFormula;

// The formula a built-in profile (0 standard, 1 TAS58xx, 2 TAS57xx, 3 AIC3xxx) gives a filter type
static F formula_of(FilterType t, int p) {
  const bool mitra = p != 0;
  switch (t) {
    case FilterType::FILTER_TYPE_EQUALIZER_BY_Q:
      return p == 0 || p == 3 ? F::FILTER_FORMULA_PEAKING : p == 1 ? F::FILTER_FORMULA_EQUALIZER : F::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK;
    case FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH:
      return p == 0 ? F::FILTER_FORMULA_PEAKING : F::FILTER_FORMULA_EQUALIZER;
    case FilterType::FILTER_TYPE_PEAKING_EQ:
      return F::FILTER_FORMULA_PEAKING;
    case FilterType::FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED:
      return F::FILTER_FORMULA_PEAKING_ANALOG_MATCHED;
    case FilterType::FILTER_TYPE_BASS_SHELF:
      return F::FILTER_FORMULA_BASS_SHELF;
    case FilterType::FILTER_TYPE_TREBLE_SHELF:
      return F::FILTER_FORMULA_TREBLE_SHELF;
    case FilterType::FILTER_TYPE_LOW_SHELF:
      return F::FILTER_FORMULA_LOW_SHELF;
    case FilterType::FILTER_TYPE_HIGH_SHELF:
      return F::FILTER_FORMULA_HIGH_SHELF;
    case FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_1:
      return F::FILTER_FORMULA_LOW_PASS_FIRST_ORDER;
    case FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1:
      return F::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER;
    case FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2:
    case FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2:
    case FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2:
    case FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2:
      return F::FILTER_FORMULA_LOW_PASS;
    case FilterType::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2:
    case FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2:
    case FilterType::FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2:
    case FilterType::FILTER_TYPE_BESSEL_HIGH_PASS_2:
      return F::FILTER_FORMULA_HIGH_PASS;
    case FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2:
      return F::FILTER_FORMULA_LOW_PASS_CHEBYSHEV;
    case FilterType::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2:
      return F::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV;
    case FilterType::FILTER_TYPE_NOTCH:
      return mitra ? F::FILTER_FORMULA_NOTCH : F::FILTER_FORMULA_NOTCH_RBJ;
    case FilterType::FILTER_TYPE_BAND_PASS:
      return mitra ? F::FILTER_FORMULA_BAND_PASS : F::FILTER_FORMULA_BAND_PASS_RBJ;
    case FilterType::FILTER_TYPE_ALL_PASS_1:
      return F::FILTER_FORMULA_ALL_PASS_FIRST_ORDER;
    case FilterType::FILTER_TYPE_ALL_PASS_2:
      return mitra ? F::FILTER_FORMULA_ALL_PASS_SECOND_ORDER : F::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ;
  }
  return F::FILTER_FORMULA_ALL_PASS;
}

// The width a filter type takes
static micro_dsp::FilterSettings settings_of(FilterType t) {
  const bool by_bandwidth = t == FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH || t == FilterType::FILTER_TYPE_NOTCH ||
                            t == FilterType::FILTER_TYPE_BAND_PASS || t == FilterType::FILTER_TYPE_ALL_PASS_2;
  return by_bandwidth ? micro_dsp::FilterSettings{.gain_db = 6.0, .bandwidth_hz = 200.0}
                      : micro_dsp::FilterSettings{.gain_db = 6.0, .q = 1.0};
}

static bool is_flat(const micro_dsp::Biquad &b) {
  return b.b0 == 1.0 && b.b1 == 0.0 && b.b2 == 0.0 && b.a1 == 0.0 && b.a2 == 0.0;
}

int main(int argc, char **argv) {
  if (argc != 3)
    return 2;
  const unsigned types = static_cast<unsigned>(std::strtoul(argv[1], nullptr, 0));
  const int profiles = std::atoi(argv[2]);
  const bool any_profile = (profiles & 16) != 0;
  const micro_dsp::DacProfile *const built_in[4] = {&micro_dsp::STANDARD_PROFILE, &micro_dsp::TI_TAS58XX_PROFILE,
                                                    &micro_dsp::TI_TAS57XX_PROFILE, &micro_dsp::TI_AIC3XXX_PROFILE};
  // the formulas the build holds: those of a selected type on a selected profile, and those of a selected type that is
  // the same formula on every profile (a profile of the caller's own can use them whichever profiles are selected)
  bool built[32] = {};
  for (int t = 0; t < 24; t++) {
    const FilterType type = static_cast<FilterType>(t);
    const bool profile_independent = formula_of(type, 0) == formula_of(type, 1) && formula_of(type, 1) == formula_of(type, 2) &&
                                     formula_of(type, 2) == formula_of(type, 3);
    for (int p = 0; p < 4; p++)
      if (((types >> t) & 1u) != 0 && (any_profile || profile_independent || ((profiles >> p) & 1) != 0))
        built[static_cast<int>(formula_of(type, p))] = true;
  }
  int wrong = 0;
  for (int t = 0; t < 24; t++)
    for (int p = 0; p < 4; p++) {
      const FilterType type = static_cast<FilterType>(t);
      const bool want_ok = ((types >> t) & 1u) != 0 && built[static_cast<int>(formula_of(type, p))];
      const micro_dsp::DesignResult d = micro_dsp::design_biquad(48000.0, *built_in[p], type, 1000.0, settings_of(type));
      if (d.ok != want_ok || (!d.ok && !is_flat(d.biquad))) {
        wrong++;
        std::printf("  type %d, profile %d: %s\n", t, p, d.ok ? "calculated, but not built" : "refused, but built");
      }
    }
  if (any_profile) {  // a profile of the caller's own can use any formula, so the equalizer by bandwidth can be Orfanidis
    micro_dsp::DacProfile mine = micro_dsp::STANDARD_PROFILE;
    mine.equalizer_by_bandwidth = micro_dsp::EqualizerFormula::EQUALIZER_FORMULA_ORFANIDIS;
    const bool want_ok = ((types >> static_cast<int>(FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH)) & 1u) != 0;
    const FilterType t = FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH;
    if (micro_dsp::design_biquad(48000.0, mine, t, 1000.0, settings_of(t)).ok != want_ok) {
      wrong++;
      std::printf("  a profile of the caller's own: Orfanidis equalizer by bandwidth\n");
    }
  }
  if (wrong != 0)
    std::printf("build options: %d wrong\n", wrong);
  return wrong == 0 ? 0 : 1;
}
