// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The core: biquad design, fixed point, response and transforms; see docs/API.md
// formulas and sources; see docs/FILTERS.md
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <span>

#include "micro_dsp_biquad.h"
#include "micro_dsp_version.h"

namespace micro_dsp {

// Internal: the mathematical constants the library uses
namespace internal {
inline constexpr double PI_RAD = std::numbers::pi;  // not PI: Arduino.h defines PI, TWO_PI, HALF_PI
inline constexpr double LN2 = std::numbers::ln2;
inline constexpr double SQRT1_2 = std::numbers::sqrt2 / 2.0;  // 1 / sqrt(2)
inline constexpr double INV_SQRT3 = std::numbers::inv_sqrt3;
}  // namespace internal

/// Biquad coefficients, a0 = 1, standard signs: the C type micro_dsp_biquad (include/micro_dsp_biquad.h)
using Biquad = ::micro_dsp_biquad;

/// Sign a1 and a2 held in: A_SIGN_STANDARD as above, A_SIGN_NEGATED for y = b0 x + b1 x1 + b2 x2 + a1 y1 + a2 y2
enum class ASign : uint8_t { A_SIGN_STANDARD, A_SIGN_NEGATED };

/// Flat biquad, b0 = 1 and the rest 0: the All Pass of the manufacturer's tuning software; see docs/API.md#biquad
inline constexpr Biquad FLAT_BIQUAD{1.0, 0.0, 0.0, 0.0, 0.0};

/// Result of the design functions: ok false, with the flat biquad, for an impossible input; see
/// docs/API.md#designresult
struct [[nodiscard]] DesignResult {
  Biquad biquad;
  bool ok;
  bool validated;  // the design is confirmed against its primary source; see docs/API.md#validated
};

/// Value of 1.0 in a fixed point format (BiquadFormat, to_fixed_word())
enum class Scale : uint8_t {
  SCALE_POWER_OF_TWO,  // 2^fraction_bits, the exact fixed point value
  SCALE_FULL_SCALE,    // (2^31 - 1) / 2^(31 - fraction_bits), slightly smaller: the scaling of the TAS58xx exports
};

/// What pack_biquad() does when a coefficient does not fit (BiquadFormat). Nothing is ever clipped
enum class Overflow : uint8_t {
  OVERFLOW_SCALE_NUMERATOR,  // b0, b1, b2 scaled down together so largest fits; a1 or a2 not fitting fails
  OVERFLOW_STRICT,           // any coefficient not fitting fails
};

/// A filter as a DAC's tuning software offers it; the profile picks the formula; see docs/API.md#filtertype
enum class FilterType : uint8_t {
  FILTER_TYPE_EQUALIZER_BY_Q,             // gain, q: the profile's equalizer_by_q
  FILTER_TYPE_EQUALIZER_BY_BANDWIDTH,     // gain, bandwidth_hz: the profile's equalizer_by_bandwidth and bandwidth_to_q
  FILTER_TYPE_PEAKING_EQ,                 // gain, q: RBJ peakingEQ on every profile
  FILTER_TYPE_BASS_SHELF,                 // gain: placed by the profile's shelf_rule
  FILTER_TYPE_TREBLE_SHELF,               // gain: placed by the profile's shelf_rule
  FILTER_TYPE_LOW_SHELF,                  // gain, q: RBJ cookbook shelf
  FILTER_TYPE_HIGH_SHELF,                 // gain, q: RBJ cookbook shelf
  FILTER_TYPE_BUTTERWORTH_LOW_PASS_1,     // gain: 1st order, -3 dB at the frequency
  FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1,    // gain: 1st order, -3 dB at the frequency
  FILTER_TYPE_VARIABLE_Q_LOW_PASS_2,      // gain, q: 2nd order with Q
  FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2,     // gain, q: 2nd order with Q
  FILTER_TYPE_BUTTERWORTH_LOW_PASS_2,     // gain: 2nd order, the profile's q_butterworth
  FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2,    // gain: 2nd order, the profile's q_butterworth
  FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2,  // gain: 2nd order, Q 0.5
  FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2,  // gain: 2nd order, Q 0.5
  FILTER_TYPE_BESSEL_LOW_PASS_2,           // gain: 2nd order, the profile's q_bessel
  FILTER_TYPE_BESSEL_HIGH_PASS_2,          // gain: 2nd order, the profile's q_bessel
  FILTER_TYPE_CHEBYSHEV_LOW_PASS_2,        // gain, ripple_db: 2nd order Chebyshev type I
  FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2,       // gain, ripple_db: 2nd order Chebyshev type I
  FILTER_TYPE_NOTCH,                       // bandwidth_hz: Q = frequency / bandwidth_hz
  FILTER_TYPE_BAND_PASS,                   // bandwidth_hz: Q = frequency / bandwidth_hz
  FILTER_TYPE_ALL_PASS_1,                  // 1st order all pass, -90 degrees at the frequency
  FILTER_TYPE_ALL_PASS_2,                  // bandwidth_hz: 2nd order all pass, -180 degrees at the frequency
};

/// A mask of filter types, a bit for each
constexpr uint32_t filter_type_mask(std::initializer_list<FilterType> types) {
  uint32_t mask = 0;
  for (const FilterType type : types)
    mask |= uint32_t{1} << static_cast<unsigned>(type);
  return mask;
}

/// The mask of every filter type but these
constexpr uint32_t all_filter_types_except(std::initializer_list<FilterType> types) { return ~filter_type_mask(types); }

/// A filter's values other than its frequency (include/micro_dsp_biquad.h); see docs/API.md#filtersettings
using FilterSettings = ::micro_dsp_filter_settings;

/// Which equalizer formula a DAC uses
enum class EqualizerFormula : uint8_t {
  EQUALIZER_FORMULA_RBJ,        // RBJ cookbook peakingEQ: band edges at half the gain in dB
  EQUALIZER_FORMULA_ZOLZER,     // Zolzer: band edges at the mean of the powers at 0 dB and the peak
  EQUALIZER_FORMULA_ORFANIDIS,  // Orfanidis: band edges 3 dB below the peak
};

/// How a DAC turns an equalizer's bandwidth in Hz into a Q, for FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH
enum class BandwidthToQ : uint8_t {
  BANDWIDTH_TO_Q_F_OVER_BW,  // Q = frequency / bandwidth
  BANDWIDTH_TO_Q_PREWARPED,  // the bandwidth measured on the prewarped frequency axis
};

/// Which formulas a DAC uses for the notch, band pass and 2nd order all pass
enum class BandFormula : uint8_t {
  BAND_FORMULA_RBJ,    // RBJ cookbook notch, BPF and APF
  BAND_FORMULA_MITRA,  // Mitra: bandwidth f / Q, the band pass centred between its band edges
};

/// Where a DAC's bass and treble shelf put the frequency; see docs/FILTERS.md#bass-and-treble-shelf
enum class ShelfRule : uint8_t {
  SHELF_RULE_HALF_GAIN,   // always the half gain point
  SHELF_RULE_BEYOND_6DB,  // the half gain point up to +-6 dB, beyond that the point 3 dB short of the full gain
  SHELF_RULE_FROM_6DB,    // as SHELF_RULE_BEYOND_6DB, the second point from +-6 dB itself
};

}  // namespace micro_dsp

/// How a DAC family calculates each FilterType (micro_dsp::DacProfile); see docs/ADDING_A_DAC.md
/// Named for C at global scope, so a C handle is the address of the C++ profile
// NOLINTNEXTLINE(readability-identifier-naming): the C name
struct micro_dsp_dac_profile {
  micro_dsp::EqualizerFormula equalizer_by_q;          // FilterType's EQUALIZER_BY_Q
  micro_dsp::EqualizerFormula equalizer_by_bandwidth;  // FilterType's EQUALIZER_BY_BANDWIDTH
  micro_dsp::BandwidthToQ bandwidth_to_q;              // FilterType's EQUALIZER_BY_BANDWIDTH
  micro_dsp::BandFormula band_formula;                 // FilterType's NOTCH, BAND_PASS, ALL_PASS_2
  micro_dsp::ShelfRule shelf_rule;                     // FilterType's BASS_SHELF, TREBLE_SHELF
  double q_butterworth;
  double q_bessel;
  uint32_t validated_types = 0;  // filter_type_mask() of those confirmed; see docs/ADDING_A_DAC.md
};

namespace micro_dsp {

using DacProfile = ::micro_dsp_dac_profile;

/// Industry conventions (RBJ cookbook): every DAC's fallback; see docs/FILTERS.md
inline constexpr DacProfile STANDARD_PROFILE{
    .equalizer_by_q = EqualizerFormula::EQUALIZER_FORMULA_RBJ,
    .equalizer_by_bandwidth = EqualizerFormula::EQUALIZER_FORMULA_RBJ,
    .bandwidth_to_q = BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW,
    .band_formula = BandFormula::BAND_FORMULA_RBJ,
    .shelf_rule = ShelfRule::SHELF_RULE_HALF_GAIN,
    .q_butterworth = internal::SQRT1_2,              // 1/sqrt(2)
    .q_bessel = internal::INV_SQRT3,                 // 1/sqrt(3), phase matched
    .validated_types = all_filter_types_except({}),  // the published formulas themselves
};

/// TI TAS5805M, TAS5825M, each filter's source; see docs/ADDING_A_DAC.md
inline constexpr DacProfile TI_TAS58XX_PROFILE{
    .equalizer_by_q = EqualizerFormula::EQUALIZER_FORMULA_ZOLZER,
    .equalizer_by_bandwidth = EqualizerFormula::EQUALIZER_FORMULA_ZOLZER,
    .bandwidth_to_q = BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW,
    .band_formula = BandFormula::BAND_FORMULA_MITRA,
    .shelf_rule = ShelfRule::SHELF_RULE_BEYOND_6DB,
    .q_butterworth = internal::SQRT1_2,
    .q_bessel = internal::INV_SQRT3,
    .validated_types = all_filter_types_except({FilterType::FILTER_TYPE_ALL_PASS_1}),
};

/// TI TAS5754M, TAS5756M, each filter's source; see docs/ADDING_A_DAC.md
inline constexpr DacProfile TI_TAS57XX_PROFILE{
    .equalizer_by_q = EqualizerFormula::EQUALIZER_FORMULA_ORFANIDIS,
    .equalizer_by_bandwidth = EqualizerFormula::EQUALIZER_FORMULA_ZOLZER,
    .bandwidth_to_q = BandwidthToQ::BANDWIDTH_TO_Q_PREWARPED,
    .band_formula = BandFormula::BAND_FORMULA_MITRA,
    .shelf_rule = ShelfRule::SHELF_RULE_FROM_6DB,
    .q_butterworth = 0.707,
    .q_bessel = 0.58,
    .validated_types = all_filter_types_except(
        {FilterType::FILTER_TYPE_PEAKING_EQ, FilterType::FILTER_TYPE_LOW_SHELF, FilterType::FILTER_TYPE_HIGH_SHELF,
         FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2, FilterType::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2,
         FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2, FilterType::FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2,
         FilterType::FILTER_TYPE_ALL_PASS_1}),
};

/// TI TLV320AIC3xxx codecs, each filter's source; see docs/ADDING_A_DAC.md
inline constexpr DacProfile TI_AIC3XXX_PROFILE{
    .equalizer_by_q = EqualizerFormula::EQUALIZER_FORMULA_RBJ,
    .equalizer_by_bandwidth = EqualizerFormula::EQUALIZER_FORMULA_ZOLZER,
    .bandwidth_to_q = BandwidthToQ::BANDWIDTH_TO_Q_PREWARPED,
    .band_formula = BandFormula::BAND_FORMULA_MITRA,
    .shelf_rule = ShelfRule::SHELF_RULE_FROM_6DB,
    .q_butterworth = 0.707,
    .q_bessel = 0.58,
    .validated_types = all_filter_types_except(
        {FilterType::FILTER_TYPE_EQUALIZER_BY_Q, FilterType::FILTER_TYPE_PEAKING_EQ, FilterType::FILTER_TYPE_LOW_SHELF,
         FilterType::FILTER_TYPE_HIGH_SHELF, FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2,
         FilterType::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2, FilterType::FILTER_TYPE_BAND_PASS,
         FilterType::FILTER_TYPE_ALL_PASS_1}),
};

/// TI PCM5121, PCM5122: TI_AIC3XXX_PROFILE with what differs on the PCM512x; see docs/ADDING_A_DAC.md
inline constexpr DacProfile TI_PCM512X_PROFILE = [] {
  DacProfile dac = TI_AIC3XXX_PROFILE;
  dac.validated_types = 0;  // no filter type confirmed by exports
  return dac;
}();

/// Designs one FilterType with the profile's conventions, matching the manufacturer's tuning software for that DAC;
/// see docs/API.md#design_biquad
DesignResult design_biquad(double sample_rate, const DacProfile &dac, FilterType type, double frequency,
                           const FilterSettings &settings) noexcept;

/// The bandwidth in Hz of a band `octaves` wide centred on center_frequency; 0 for impossible inputs
/// see docs/API.md#bandwidth_hz_from_octaves
double bandwidth_hz_from_octaves(double octaves, double center_frequency) noexcept;

/// One value in fixed point, rounded to nearest and saturated; NaN gives 0; see docs/API.md#to_fixed_word
int32_t to_fixed_word(double value, uint8_t fraction_bits, Scale scale = Scale::SCALE_POWER_OF_TWO) noexcept;

/// 10^(gain_db / 20)
double db_to_linear(double gain_db) noexcept;

/// Q for a bandwidth in octaves (RBJ cookbook); 0 for impossible inputs; see docs/API.md#q_from_octaves
double q_from_octaves(double sample_rate, double octaves, double center_frequency) noexcept;

/// Biquad that only scales: b0 = 10^(gain_db / 20), negated when invert; see docs/API.md#design_gain_biquad
DesignResult design_gain_biquad(double gain_db, bool invert = false) noexcept;

/// All Pass first order: the frequency that delays by delay_seconds at DC, or in phase at at_frequency; 0 for
/// impossible inputs; see docs/API.md#all_pass_frequency_from_delay
double all_pass_frequency_from_delay(double sample_rate, double delay_seconds, double at_frequency = 0.0) noexcept;

/// Linkwitz transform: moves a sealed box's resonance f0, q0 to fp, qp; see docs/API.md#design_linkwitz_transform
DesignResult design_linkwitz_transform(double sample_rate, double f0, double q0, double fp, double qp) noexcept;

/// Gain of biquads in series at a frequency (0 to sample_rate / 2), in dB, down to -200 dB; NaN for inputs out of
/// range; see docs/API.md#calculate_gain_db
double calculate_gain_db(double sample_rate, std::span<const Biquad> biquads, double frequency) noexcept;
/// Gain of one biquad at a frequency
inline double calculate_gain_db(double sample_rate, const Biquad &biquad, double frequency) noexcept {
  return calculate_gain_db(sample_rate, std::span<const Biquad>(&biquad, 1), frequency);
}

/// Result of search_peak_gain_db(): ok false, with NaN in both values, for impossible inputs
struct [[nodiscard]] PeakResult {
  double gain_db;    // the highest gain found
  double frequency;  // where it was found, in Hz
  bool ok;
};

/// True when search_peak_gain_db() takes the list: at most 16 biquads that are not flat (flat ones are left out);
/// see docs/API.md#peak_search_fits
bool peak_search_fits(std::span<const Biquad> biquads) noexcept;

/// Highest gain (along: highest level) of biquads in series from f_start (1 Hz or more) to f_stop, and where; ok false
/// for a biquad not finite or not stable or a list peak_search_fits() is false for; see docs/API.md#search_peak_gain_db
PeakResult search_peak_gain_db(double sample_rate, std::span<const Biquad> biquads, double f_start, double f_stop,
                               bool along = false) noexcept;
/// Highest gain of one biquad
inline PeakResult search_peak_gain_db(double sample_rate, const Biquad &biquad, double f_start,
                                      double f_stop) noexcept {
  return search_peak_gain_db(sample_rate, std::span<const Biquad>(&biquad, 1), f_start, f_stop);
}

}  // namespace micro_dsp
