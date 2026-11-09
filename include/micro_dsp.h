// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The core: biquad design, fixed point, response and transforms; see docs/API.md
// formulas and sources; see docs/FILTERS.md
#pragma once

#include <cstddef>
#include <cstdint>

/// The library version, the same as `version` in idf_component.yml
#define MICRO_DSP_VERSION "0.1.0"

namespace micro_dsp {

/// MICRO_DSP_VERSION as a string constant
inline constexpr const char *VERSION = MICRO_DSP_VERSION;

// Internal (not part of the API): the mathematical constants the library uses, each written out once here, where both
// this header and the sources see them (C++17 has no std::numbers)
namespace internal {
// NOLINTBEGIN(modernize-use-std-numbers): C++17
inline constexpr double PI = 3.14159265358979323846;
inline constexpr double LN2 = 0.69314718055994530942;
inline constexpr double SQRT1_2 = 0.70710678118654752440;    // 1 / sqrt(2)
inline constexpr double INV_SQRT3 = 0.57735026918962576451;  // 1 / sqrt(3)
// NOLINTEND(modernize-use-std-numbers)
}  // namespace internal

/// Filter formulas: each value is one way of calculating a biquad, with the caller's Q; inputs see
/// docs/API.md#filterformula, formulas and sources see docs/FILTERS.md
enum class FilterFormula : uint8_t {
  ALL_PASS,             // flat: b0 = 1, everything else 0
  EQUALIZER,            // boost / cut around the frequency, the TAS58xx tool's "Equalizer (Q Factor)"
  PEAKING,              // boost / cut around the frequency, RBJ cookbook peakingEQ
  LOW_SHELF,            // RBJ cookbook lowShelf
  HIGH_SHELF,           // RBJ cookbook highShelf
  LOW_PASS,             // 2nd order, Q 0.707 is Butterworth, Q 0.5 Linkwitz-Riley; gain sets the pass band level
  HIGH_PASS,            // 2nd order, Q 0.707 is Butterworth, Q 0.5 Linkwitz-Riley; gain sets the pass band level
  NOTCH,                // no gain, bandwidth = frequency / Q
  BAND_PASS,            // no gain, bandwidth = frequency / Q
  LOW_PASS_CHEBYSHEV,   // 2nd order Chebyshev type I, frequency is the ripple band edge; gain sets the pass band level
  HIGH_PASS_CHEBYSHEV,  // 2nd order Chebyshev type I, frequency is the ripple band edge; gain sets the pass band level
  BASS_SHELF,    // RBJ cookbook lowShelf with Q 1/sqrt(2); frequency is the half gain point up to +-6 dB, beyond that
                 // the point 3 dB short of the full gain
  TREBLE_SHELF,  // RBJ cookbook highShelf with Q 1/sqrt(2); frequency as for BASS_SHELF
  LOW_PASS_FIRST_ORDER,   // 1st order Butterworth, -3 dB at the frequency; gain sets the pass band level
  HIGH_PASS_FIRST_ORDER,  // 1st order Butterworth, -3 dB at the frequency; gain sets the pass band level
  PHASE_SHIFT,            // 2nd order all pass, phase -180 degrees at the frequency; no gain, bandwidth = frequency / Q
  PEAKING_3DB_FROM_PEAK,  // boost / cut with Q measured 3 dB back from the peak (Orfanidis), as the TAS57xx tool
  NOTCH_RBJ,              // RBJ cookbook notch: no gain, Q as RBJ defines it
  PHASE_SHIFT_RBJ,        // RBJ cookbook APF (2nd order all pass): no gain, Q as RBJ defines it
  BAND_PASS_RBJ,          // RBJ cookbook BPF, 0 dB at the peak, not centred between the band edges: no gain
  ALL_PASS_FIRST_ORDER,   // 1st order all pass, phase -90 degrees at the frequency; no gain, no Q
};

/// Biquad coefficients normalised so a0 = 1, with the standard sign convention:
/// H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2)
struct Biquad {
  double b0;
  double b1;
  double b2;
  double a1;
  double a2;
};

/// The sign a1 and a2 are held in: STANDARD as above, NEGATED for y = b0 x + b1 x1 + b2 x2 + a1 y1 + a2 y2
enum class ASign : uint8_t { STANDARD, NEGATED };

/// Coefficients converted to fixed point
struct FixedCoefficients {
  int32_t b0;
  int32_t b1;
  int32_t b2;
  int32_t a1;
  int32_t a2;
};

/// The flat biquad
inline constexpr Biquad ALL_PASS_BIQUAD{1.0, 0.0, 0.0, 0.0, 0.0};

/// The scale to_fixed_biquad() and to_fixed_value() multiply by before rounding to nearest
enum class Scale : uint8_t {
  POWER_OF_TWO,  // 2^fraction_bits, the exact fixed point value
  FULL_SCALE,    // (2^31 - 1) / 2^(31 - fraction_bits), slightly smaller, as the TAS58xx tool does
};

/// What to_fixed_biquad() does when a coefficient does not fit. Nothing is ever clipped
enum class Overflow : uint8_t {
  SCALE_NUMERATOR,  // b0, b1, b2 scaled down together so the largest fits (the level drops, the shape is kept);
                    // a1 or a2 not fitting fails
  STRICT,           // any coefficient not fitting fails
};

/// A biquad in fixed point, the result of to_fixed_biquad()
struct FixedBiquad {
  FixedCoefficients coefficients;  // all 0 when ok is false
  bool ok;                 // false: a coefficient is not a number or did not fit, or the rounded filter is unstable
  double numerator_scale;  // factor b0, b1, b2 were multiplied by to fit; 1.0 when nothing was scaled
};

/// The coefficients of one biquad; the flat biquad for an impossible input or a type the build leaves out
/// see docs/API.md#design_formula_biquad
Biquad design_formula_biquad(FilterFormula formula, double sample_rate, double frequency, double gain_db, double q,
                             double ripple_db = 0.5, ASign form = ASign::STANDARD);

/// The filters a DAC's tuning tool offers; a DAC profile decides which formula and Q calculate each. The q argument
/// of design_dac_biquad() is a Q, except for EQ_BANDWIDTH_HZ, where it is the bandwidth in Hz; see
/// docs/API.md#dacfilter
enum class DacFilter : uint8_t {
  FLAT,                        // b0 = 1, everything else 0
  EQ_Q,                        // boost / cut by Q, the DAC's own equalizer
  EQ_BANDWIDTH_HZ,             // boost / cut by bandwidth in Hz, the DAC's own equalizer
  PEAKING_EQ,                  // boost / cut by Q, RBJ cookbook peakingEQ on every DAC
  LOW_SHELF,                   // RBJ cookbook shelf with Q, frequency at the half gain point
  HIGH_SHELF,                  // RBJ cookbook shelf with Q, frequency at the half gain point
  BASS_SHELF,                  // shelf set by frequency and gain alone (the DAC's shelf rule)
  TREBLE_SHELF,                // shelf set by frequency and gain alone (the DAC's shelf rule)
  LOW_PASS,                    // 2nd order with Q
  HIGH_PASS,                   // 2nd order with Q
  BUTTERWORTH_LOW_PASS_1,      // 1st order, -3 dB at the frequency
  BUTTERWORTH_HIGH_PASS_1,     // 1st order, -3 dB at the frequency
  BUTTERWORTH_LOW_PASS_2,      // 2nd order, the DAC's Butterworth Q
  BUTTERWORTH_HIGH_PASS_2,     // 2nd order, the DAC's Butterworth Q
  LINKWITZ_RILEY_LOW_PASS_2,   // 2nd order, the DAC's Linkwitz-Riley Q
  LINKWITZ_RILEY_HIGH_PASS_2,  // 2nd order, the DAC's Linkwitz-Riley Q
  BESSEL_LOW_PASS_2,           // 2nd order, the DAC's Bessel Q
  BESSEL_HIGH_PASS_2,          // 2nd order, the DAC's Bessel Q
  CHEBYSHEV_LOW_PASS_2,        // 2nd order Chebyshev type I; ripple_db sets the ripple
  CHEBYSHEV_HIGH_PASS_2,       // 2nd order Chebyshev type I; ripple_db sets the ripple
  NOTCH,                       // by Q; for a bandwidth in Hz pass Q = frequency / bandwidth
  BAND_PASS,                   // by Q; for a bandwidth in Hz pass Q = frequency / bandwidth
  PHASE_SHIFT_2,               // 2nd order all pass, -180 degrees at the frequency; by Q
  PHASE_SHIFT_1,               // 1st order all pass, -90 degrees at the frequency
};

/// Which peak formula a DAC uses for an equalizer
enum class PeakFormula : uint8_t {
  RBJ,        // FilterFormula::PEAKING
  ZOLZER,     // FilterFormula::EQUALIZER
  ORFANIDIS,  // FilterFormula::PEAKING_3DB_FROM_PEAK
};

/// How a DAC turns an equalizer's bandwidth in Hz into a Q
enum class BandwidthToQ : uint8_t {
  F_OVER_BW,  // Q = frequency / bandwidth
  PREWARPED,  // q_from_prewarped_bandwidth()
};

/// Which formulas a DAC uses for the notch, band pass and 2nd order phase shift
enum class BandFormula : uint8_t {
  RBJ,    // FilterFormula::NOTCH_RBJ, BAND_PASS_RBJ, PHASE_SHIFT_RBJ
  MITRA,  // FilterFormula::NOTCH, BAND_PASS, PHASE_SHIFT
};

/// Where a DAC's bass and treble shelf put the frequency; see docs/FILTERS.md#bass-and-treble-shelf
enum class ShelfRule : uint8_t {
  HALF_GAIN,   // always the half gain point
  BEYOND_6DB,  // the half gain point up to +-6 dB, beyond that the point 3 dB short of the full gain
  FROM_6DB,    // as BEYOND_6DB, the second point from +-6 dB itself
};

/// How one DAC family calculates each DacFilter. Profiles are plain data: a caller can define its own
/// see docs/ADDING_A_DAC.md
struct DacProfile {
  const char *name;
  PeakFormula eq_q;             // DacFilter::EQ_Q
  PeakFormula eq_bandwidth;     // DacFilter::EQ_BANDWIDTH_HZ
  BandwidthToQ bandwidth_to_q;  // DacFilter::EQ_BANDWIDTH_HZ
  BandFormula band;             // DacFilter::NOTCH, BAND_PASS, PHASE_SHIFT_2
  ShelfRule shelf_rule;         // DacFilter::BASS_SHELF, TREBLE_SHELF
  double q_butterworth;
  double q_bessel;
  double q_linkwitz_riley;
};

/// Industry conventions (RBJ cookbook): the default profile, and every DAC's fallback; see docs/FILTERS.md
inline constexpr DacProfile STANDARD{
    "Standard (RBJ cookbook)",
    PeakFormula::RBJ,         // eq_q
    PeakFormula::RBJ,         // eq_bandwidth
    BandwidthToQ::F_OVER_BW,  // bandwidth_to_q
    BandFormula::RBJ,         // band
    ShelfRule::HALF_GAIN,     // shelf_rule
    internal::SQRT1_2,        // q_butterworth: 1/sqrt(2)
    internal::INV_SQRT3,      // q_bessel: 1/sqrt(3), phase matched
    0.5,                      // q_linkwitz_riley
};

/// TI TAS5805M, TAS5825M, each filter's source; see docs/ADDING_A_DAC.md
inline constexpr DacProfile TI_TAS58XX{
    "TI TAS58xx (TAS5805M, TAS5825M)",
    PeakFormula::ZOLZER,      // eq_q: the tool's "Equalizer (Q Factor)"
    PeakFormula::ZOLZER,      // eq_bandwidth: the tool's "Equalizer (Bandwidth)"
    BandwidthToQ::F_OVER_BW,  // bandwidth_to_q
    BandFormula::MITRA,       // band
    ShelfRule::BEYOND_6DB,    // shelf_rule
    internal::SQRT1_2,        // q_butterworth
    internal::INV_SQRT3,      // q_bessel
    0.5,                      // q_linkwitz_riley
};

/// TI TAS5754M, TAS5756M, each filter's source; see docs/ADDING_A_DAC.md
inline constexpr DacProfile TI_TAS57XX{
    "TI TAS57xx (TAS5754M, TAS5756M)",
    PeakFormula::ORFANIDIS,   // eq_q
    PeakFormula::ZOLZER,      // eq_bandwidth
    BandwidthToQ::PREWARPED,  // bandwidth_to_q
    BandFormula::MITRA,       // band
    ShelfRule::FROM_6DB,      // shelf_rule
    0.707,                    // q_butterworth
    0.58,                     // q_bessel
    0.5,                      // q_linkwitz_riley
};

/// The coefficients of one DacFilter as the DAC calculates it; the flat biquad for an impossible input or a formula the
/// build leaves out; see docs/API.md#design_dac_biquad
Biquad design_dac_biquad(DacFilter filter, double sample_rate, double frequency, double gain_db, double q,
                         const DacProfile &dac = STANDARD, double ripple_db = 0.5);

/// The Q for an equalizer bandwidth in Hz measured on the prewarped frequency axis: pi f / (Fs tan(pi BW / Fs));
/// 0 for impossible inputs; see docs/API.md#q_from_prewarped_bandwidth
double q_from_prewarped_bandwidth(double bandwidth_hz, double sample_rate, double frequency);

/// The bandwidth in Hz of a band `octaves` wide centred (geometrically) on frequency: f (2^(N/2) - 2^(-N/2)); 0 for
/// impossible inputs; see docs/API.md#bandwidth_hz_from_octaves
double bandwidth_hz_from_octaves(double frequency, double octaves);

/// One value in fixed point, rounded to nearest and saturated; NaN gives 0; see docs/API.md#to_fixed_value
int32_t to_fixed_value(double value, uint8_t fraction_bits, Scale scale = Scale::POWER_OF_TWO);

/// A biquad in fixed point; fails when a coefficient does not fit or the rounded filter is unstable
/// see docs/API.md#to_fixed_biquad
FixedBiquad to_fixed_biquad(const Biquad &biquad, uint8_t fraction_bits, bool negate_a = false,
                            Scale scale = Scale::POWER_OF_TWO, Overflow overflow = Overflow::SCALE_NUMERATOR,
                            ASign form = ASign::STANDARD);

/// 10^(gain_db / 20)
double db_to_linear(double gain_db);

/// The Q for a bandwidth in octaves (RBJ cookbook); 0 for impossible inputs; see docs/API.md#q_from_octaves
double q_from_octaves(double octaves, double sample_rate, double frequency);

/// A biquad that only scales: b0 = 10^(gain_db / 20), negated when invert; see docs/API.md#gain_biquad
inline Biquad gain_biquad(double gain_db, bool invert = false) {
  const double gain = db_to_linear(gain_db);
  return {invert ? -gain : gain, 0.0, 0.0, 0.0, 0.0};
}

/// The ALL_PASS_FIRST_ORDER frequency that delays low frequencies by about delay_seconds: 1 / (pi T); 0 for a delay
/// not above 0; see docs/API.md#all_pass_frequency_for_delay
inline double all_pass_frequency_for_delay(double delay_seconds) {
  return delay_seconds > 0.0 ? 1.0 / (internal::PI * delay_seconds) : 0.0;
}

/// The Linkwitz transform: moves a sealed box's resonance f0, q0 to fp, qp; the flat biquad for impossible inputs
/// see docs/API.md#linkwitz_transform
Biquad linkwitz_transform(double f0, double q0, double fp, double qp, double sample_rate);

/// The gain of a biquad at a frequency (0 to sample_rate / 2), in dB, down to -200 dB; NaN for inputs out of range
double magnitude_db(const Biquad &biquad, double frequency, double sample_rate);

/// The gain of biquads in series at a frequency, in dB (0 dB for none); as magnitude_db()
double chain_magnitude_db(const Biquad *biquads, size_t count, double frequency, double sample_rate);

/// Result of chain_peak_db()
struct ChainPeak {
  double gain_db;    // the highest gain found
  double frequency;  // where it was found, in Hz
};

/// The highest gain of biquads in series from f_start to f_stop and where it is; NaN in both for impossible inputs
/// see docs/API.md#chain_peak_db
ChainPeak chain_peak_db(const Biquad *biquads, size_t count, double sample_rate, double f_start, double f_stop,
                        unsigned steps_per_octave = 24);

}  // namespace micro_dsp
