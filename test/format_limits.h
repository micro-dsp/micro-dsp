// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Printed by test/range_tests --table: for each format and type, the highest frequency in Hz with a setting more than
// 0.1 dB from its design once rounded, at each rate of RATES (5: none); docs/FILTERS.md#lowest-frequency-limits
#pragma once

namespace format_limits {

inline constexpr double RATES[6] = {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0};

struct Row {
  const char *type;
  double hz[6];
};

inline constexpr Row TAS58XX_EQ[] = {
    {"equalizer", {5, 5, 11.62, 15.4, 23.47, 41.19}},
    {"peaking", {11.34, 17.72, 20.39, 35.78, 35.78, 72.27}},
    {"peaking_3db_from_peak", {5, 8.774, 13.38, 27.01, 23.47, 41.19}},
    {"peaking_analog_matched", {11.34, 17.72, 20.39, 35.78, 35.78, 72.27}},
    {"bass_shelf", {5, 5, 5, 7.623, 7.623, 15.4}},
    {"treble_shelf", {5, 6.623, 7.623, 31.09, 27.01, 62.79}},
    {"low_shelf", {13, 20.39, 23.47, 35.78, 41.19, 83.18}},
    {"high_shelf", {13, 20.39, 20.39, 35.78, 35.78, 72.27}},
    {"low_pass_first_order", {5, 5, 5, 5, 5, 5}},
    {"high_pass_first_order", {5, 5, 5, 5, 5, 5}},
    {"low_pass", {11.34, 15.4, 15.4, 31.09, 35.78, 62.79}},
    {"high_pass", {5, 5, 10.1, 15.4, 17.72, 23.47}},
    {"low_pass_chebyshev", {13, 17.72, 17.72, 41.19, 35.78, 83.18}},
    {"high_pass_chebyshev", {5, 5, 5, 5.755, 5.755, 13.38}},
    {"notch", {22.43, 146, 146, 146, 146, 146}},
    {"notch_rbj", {22.43, 146, 146, 146, 146, 146}},
    {"band_pass", {13, 6.623, 15.4, 35.78, 27.01, 41.19}},
    {"band_pass_rbj", {5, 5, 10.1, 15.4, 17.72, 23.47}},
    {"all_pass_first_order", {5, 5, 5, 5, 5, 5}},
    {"all_pass_second_order", {5, 5, 5, 5.755, 5, 17.72}},
    {"all_pass_second_order_rbj", {5, 5, 5, 5.755, 5, 17.72}},
};
inline constexpr Row TAS57XX_EQ[] = {
    {"equalizer", {58.3, 83.18, 83.18, 168, 146, 294.8}},
    {"peaking", {87.79, 110.2, 110.2, 222.5, 222.5, 595.3}},
    {"peaking_3db_from_peak", {66.82, 110.2, 110.2, 222.5, 294.8, 449.4}},
    {"peaking_analog_matched", {87.79, 110.2, 110.2, 222.5, 294.8, 517.2}},
    {"bass_shelf", {22.43, 31.09, 35.78, 72.27, 72.27, 168}},
    {"treble_shelf", {76.59, 95.73, 126.8, 222.5, 256.1, 517.2}},
    {"low_shelf", {87.79, 95.73, 126.8, 256.1, 256.1, 449.4}},
    {"high_shelf", {87.79, 126.8, 126.8, 222.5, 256.1, 517.2}},
    {"low_pass_first_order", {5, 5, 5, 5, 5, 5}},
    {"high_pass_first_order", {5, 5, 5, 5, 5, 5}},
    {"low_pass", {87.79, 110.2, 126.8, 222.5, 256.1, 517.2}},
    {"high_pass", {50.86, 62.79, 72.27, 126.8, 168, 294.8}},
    {"low_pass_chebyshev", {100.6, 146, 146, 339.3, 339.3, 595.3}},
    {"high_pass_chebyshev", {17.07, 41.19, 41.19, 83.18, 83.18, 168}},
    {"notch", {261.5, 294.8, 294.8, 788.6, 788.6, 1593}},
    {"notch_rbj", {261.5, 294.8, 294.8, 788.6, 788.6, 1593}},
    {"band_pass", {44.38, 83.18, 83.18, 126.8, 146, 294.8}},
    {"band_pass_rbj", {50.86, 62.79, 54.56, 110.2, 168, 339.3}},
    {"all_pass_first_order", {5, 5, 5, 5, 5, 5}},
    {"all_pass_second_order", {5, 5, 5, 5.755, 5.755, 11.62}},
    {"all_pass_second_order_rbj", {5, 5, 5, 5.755, 5.755, 11.62}},
};

}  // namespace format_limits
