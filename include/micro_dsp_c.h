// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// C interface to micro-dsp, for callers written in C. It wraps the C++ functions of micro_dsp.h one for
// one, with the same arguments and results; C++ callers use micro_dsp.h directly
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Filter formulas, the same values as micro_dsp::FilterFormula (see micro_dsp.h for each formula's inputs)
typedef enum {
  MICRO_DSP_FILTER_FORMULA_ALL_PASS = 0,
  MICRO_DSP_FILTER_FORMULA_EQUALIZER,
  MICRO_DSP_FILTER_FORMULA_PEAKING,
  MICRO_DSP_FILTER_FORMULA_LOW_SHELF,
  MICRO_DSP_FILTER_FORMULA_HIGH_SHELF,
  MICRO_DSP_FILTER_FORMULA_LOW_PASS,
  MICRO_DSP_FILTER_FORMULA_HIGH_PASS,
  MICRO_DSP_FILTER_FORMULA_NOTCH,
  MICRO_DSP_FILTER_FORMULA_BAND_PASS,
  MICRO_DSP_FILTER_FORMULA_LOW_PASS_CHEBYSHEV,
  MICRO_DSP_FILTER_FORMULA_HIGH_PASS_CHEBYSHEV,
  MICRO_DSP_FILTER_FORMULA_BASS_SHELF,
  MICRO_DSP_FILTER_FORMULA_TREBLE_SHELF,
  MICRO_DSP_FILTER_FORMULA_LOW_PASS_FIRST_ORDER,
  MICRO_DSP_FILTER_FORMULA_HIGH_PASS_FIRST_ORDER,
  MICRO_DSP_FILTER_FORMULA_PHASE_SHIFT,
  MICRO_DSP_FILTER_FORMULA_PEAKING_3DB_FROM_PEAK,
  MICRO_DSP_FILTER_FORMULA_NOTCH_RBJ,
  MICRO_DSP_FILTER_FORMULA_PHASE_SHIFT_RBJ,
  MICRO_DSP_FILTER_FORMULA_BAND_PASS_RBJ,
  MICRO_DSP_FILTER_FORMULA_ALL_PASS_FIRST_ORDER,
} micro_dsp_filter_formula;

/// Biquad coefficients, a0 = 1, standard signs
typedef struct {
  double b0;
  double b1;
  double b2;
  double a1;
  double a2;
} micro_dsp_biquad;

/// Coefficients converted to fixed point
typedef struct {
  int32_t b0;
  int32_t b1;
  int32_t b2;
  int32_t a1;
  int32_t a2;
} micro_dsp_fixed_coefficients;

/// The scale micro_dsp_to_fixed_biquad and micro_dsp_to_fixed_value multiply by, as micro_dsp::Scale
typedef enum {
  MICRO_DSP_POWER_OF_TWO = 0,
  MICRO_DSP_FULL_SCALE,
} micro_dsp_scale;

/// What micro_dsp_to_fixed_biquad does when a coefficient does not fit, as micro_dsp::Overflow
typedef enum {
  MICRO_DSP_SCALE_NUMERATOR = 0,
  MICRO_DSP_STRICT,
} micro_dsp_overflow;

/// Result of micro_dsp_to_fixed_biquad, as micro_dsp::FixedBiquad
typedef struct {
  micro_dsp_fixed_coefficients coefficients;  // all 0 when ok is false
  bool ok;
  double numerator_scale;  // 1.0 when nothing was scaled
} micro_dsp_fixed_biquad;

/// The sign a1 and a2 are held in, as micro_dsp::ASign
typedef enum { MICRO_DSP_A_STANDARD, MICRO_DSP_A_NEGATED } micro_dsp_a_sign;

/// The filters a DAC's tuning tool offers, the same values as micro_dsp::DacFilter (see micro_dsp.h)
typedef enum {
  MICRO_DSP_DAC_FILTER_FLAT = 0,
  MICRO_DSP_DAC_FILTER_EQ_Q,
  MICRO_DSP_DAC_FILTER_EQ_BANDWIDTH_HZ,
  MICRO_DSP_DAC_FILTER_PEAKING_EQ,
  MICRO_DSP_DAC_FILTER_LOW_SHELF,
  MICRO_DSP_DAC_FILTER_HIGH_SHELF,
  MICRO_DSP_DAC_FILTER_BASS_SHELF,
  MICRO_DSP_DAC_FILTER_TREBLE_SHELF,
  MICRO_DSP_DAC_FILTER_LOW_PASS,
  MICRO_DSP_DAC_FILTER_HIGH_PASS,
  MICRO_DSP_DAC_FILTER_BUTTERWORTH_LOW_PASS_1,
  MICRO_DSP_DAC_FILTER_BUTTERWORTH_HIGH_PASS_1,
  MICRO_DSP_DAC_FILTER_BUTTERWORTH_LOW_PASS_2,
  MICRO_DSP_DAC_FILTER_BUTTERWORTH_HIGH_PASS_2,
  MICRO_DSP_DAC_FILTER_LINKWITZ_RILEY_LOW_PASS_2,
  MICRO_DSP_DAC_FILTER_LINKWITZ_RILEY_HIGH_PASS_2,
  MICRO_DSP_DAC_FILTER_BESSEL_LOW_PASS_2,
  MICRO_DSP_DAC_FILTER_BESSEL_HIGH_PASS_2,
  MICRO_DSP_DAC_FILTER_CHEBYSHEV_LOW_PASS_2,
  MICRO_DSP_DAC_FILTER_CHEBYSHEV_HIGH_PASS_2,
  MICRO_DSP_DAC_FILTER_NOTCH,
  MICRO_DSP_DAC_FILTER_BAND_PASS,
  MICRO_DSP_DAC_FILTER_PHASE_SHIFT_2,
  MICRO_DSP_DAC_FILTER_PHASE_SHIFT_1,
} micro_dsp_dac_filter;

/// A DAC profile (micro_dsp::DacProfile); defined in C++, C reaches them through these handles
typedef struct micro_dsp_dac_profile micro_dsp_dac_profile;
// NOLINTBEGIN(readability-identifier-naming): C names
extern const micro_dsp_dac_profile *const micro_dsp_standard;
extern const micro_dsp_dac_profile *const micro_dsp_ti_tas58xx;
extern const micro_dsp_dac_profile *const micro_dsp_ti_tas57xx;
// NOLINTEND(readability-identifier-naming)

/// MICRO_DSP_VERSION, for example "0.1.0"
const char *micro_dsp_version(void);

/// micro_dsp::design_formula_biquad(); ripple_db is used by the Chebyshev filters only (0.5 is the usual value)
micro_dsp_biquad micro_dsp_design_formula_biquad(micro_dsp_filter_formula formula, double sample_rate, double frequency,
                                                 double gain_db, double q, double ripple_db, micro_dsp_a_sign form);

/// micro_dsp::design_dac_biquad(); dac NULL means micro_dsp_standard; q is the bandwidth in Hz for
/// MICRO_DSP_DAC_FILTER_EQ_BANDWIDTH_HZ; ripple_db is used by the Chebyshev filters only (0.5 is the usual value)
micro_dsp_biquad micro_dsp_design_dac_biquad(micro_dsp_dac_filter filter, double sample_rate, double frequency,
                                             double gain_db, double q, const micro_dsp_dac_profile *dac,
                                             double ripple_db);

/// micro_dsp::q_from_prewarped_bandwidth(): pi f / (Fs tan(pi BW / Fs))
double micro_dsp_q_from_prewarped_bandwidth(double bandwidth_hz, double sample_rate, double frequency);

/// micro_dsp::bandwidth_hz_from_octaves(): f (2^(N/2) - 2^(-N/2))
double micro_dsp_bandwidth_hz_from_octaves(double frequency, double octaves);

/// micro_dsp::to_fixed_biquad()
micro_dsp_fixed_biquad micro_dsp_to_fixed_biquad(const micro_dsp_biquad *biquad, uint8_t fraction_bits, bool negate_a,
                                                 micro_dsp_scale scale, micro_dsp_overflow overflow,
                                                 micro_dsp_a_sign form);

/// micro_dsp::to_fixed_value()
int32_t micro_dsp_to_fixed_value(double value, uint8_t fraction_bits, micro_dsp_scale scale);

/// micro_dsp::db_to_linear(): 10^(gain_db / 20)
double micro_dsp_db_to_linear(double gain_db);

/// micro_dsp::q_from_octaves(): the Q for a bandwidth in octaves (RBJ cookbook)
double micro_dsp_q_from_octaves(double octaves, double sample_rate, double frequency);

/// micro_dsp::gain_biquad(): a biquad that only scales by gain_db, negated when invert
micro_dsp_biquad micro_dsp_gain_biquad(double gain_db, bool invert);

/// micro_dsp::all_pass_frequency_for_delay(): the MICRO_DSP_FILTER_FORMULA_ALL_PASS_FIRST_ORDER frequency for a low
/// frequency delay
double micro_dsp_all_pass_frequency_for_delay(double delay_seconds);

/// micro_dsp::linkwitz_transform(): moves a sealed box's resonance f0, q0 to fp, qp
micro_dsp_biquad micro_dsp_linkwitz_transform(double f0, double q0, double fp, double qp, double sample_rate);

/// micro_dsp::magnitude_db(): a biquad's gain at a frequency, in dB
double micro_dsp_magnitude_db(const micro_dsp_biquad *biquad, double frequency, double sample_rate);

/// micro_dsp::chain_magnitude_db(): the gain of biquads in series at a frequency, in dB
double micro_dsp_chain_magnitude_db(const micro_dsp_biquad *biquads, size_t count, double frequency,
                                    double sample_rate);

/// Result of micro_dsp_chain_peak_db(), as micro_dsp::ChainPeak
typedef struct {
  double gain_db;
  double frequency;
} micro_dsp_chain_peak;

/// micro_dsp::chain_peak_db(): the highest gain of biquads in series from f_start to f_stop
micro_dsp_chain_peak micro_dsp_chain_peak_db(const micro_dsp_biquad *biquads, size_t count, double sample_rate,
                                             double f_start, double f_stop, unsigned steps_per_octave);

// ---- the DSP layer (micro_dsp_formats.h) ----

/// Result of micro_dsp_pack_biquad(), as micro_dsp::PackResult
typedef struct {
  bool ok;
  double numerator_scale;
  uint8_t bytes;
} micro_dsp_pack_result;

/// A processing block's format (micro_dsp::BiquadFormat); defined in C++, C reaches them through these handles
typedef struct micro_dsp_format micro_dsp_format;
// NOLINTBEGIN(readability-identifier-naming): C names
extern const micro_dsp_format *const micro_dsp_ti_tas58xx_eq;
extern const micro_dsp_format *const micro_dsp_ti_tas57xx_eq;
extern const micro_dsp_format *const micro_dsp_ti_tas57xx_bass_enhancer;
// NOLINTEND(readability-identifier-naming)

/// The largest biquad any format writes (an enum, so it is a constant in C as well)
enum { MICRO_DSP_MAX_PACKED_BIQUAD_BYTES = 40 };

/// micro_dsp::packed_biquad_bytes(): bytes one biquad takes in the format
uint8_t micro_dsp_packed_biquad_bytes(const micro_dsp_format *format);

/// micro_dsp::pack_biquad(): stores a biquad in the format
micro_dsp_pack_result micro_dsp_pack_biquad(const micro_dsp_format *format, const micro_dsp_biquad *biquad,
                                            uint8_t *out, micro_dsp_a_sign form);

#ifdef __cplusplus
}
#endif
