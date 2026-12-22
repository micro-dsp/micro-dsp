// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The biquad and the filter settings, one type each for C and C++ (micro_dsp::Biquad is micro_dsp_biquad,
// micro_dsp::FilterSettings is micro_dsp_filter_settings), so neither interface converts them
#pragma once

/// Biquad coefficients normalised so a0 = 1, with the standard sign convention
// NOLINTNEXTLINE(modernize-use-using,readability-identifier-naming): the C name, and typedef
typedef struct micro_dsp_biquad {
  double b0;
  double b1;
  double b2;
  double a1;
  double a2;
} micro_dsp_biquad;

/// A filter's values other than its frequency; see docs/API.md#filtersettings
/// C++ gives the fields their defaults (ripple_db 0.5); a field C leaves out is 0
// NOLINTNEXTLINE(modernize-use-using,readability-identifier-naming): the C name, and typedef
typedef struct micro_dsp_filter_settings {
#ifdef __cplusplus
  double gain_db = 0.0;       // the gain the filter applies (where: the FilterType table)
  double q = 0.0;             // a Q; 0 is not given
  double bandwidth_hz = 0.0;  // a bandwidth in Hz; 0 is not given
  double ripple_db = 0.5;     // the Chebyshev ripple
#else
  double gain_db;
  double q;
  double bandwidth_hz;
  double ripple_db;
#endif
} micro_dsp_filter_settings;
