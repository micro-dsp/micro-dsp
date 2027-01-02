// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// C interface to micro-dsp. It wraps the C++ functions of micro_dsp.h one for one
// C++ callers use micro_dsp.h directly
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "micro_dsp_biquad.h"
#include "micro_dsp_version.h"

#ifdef __cplusplus
extern "C" {
#endif

// NOLINTBEGIN(modernize-use-using): a C header, where typedef is the only form

/// Result of the design functions, as micro_dsp::DesignResult
typedef struct {
  micro_dsp_biquad biquad;
  bool ok;
  bool validated;  // as micro_dsp::DesignResult::validated
} micro_dsp_design_result;

/// Scale micro_dsp_to_fixed_word multiplies by, as micro_dsp::Scale
typedef enum {
  MICRO_DSP_SCALE_POWER_OF_TWO = 0,
  MICRO_DSP_SCALE_FULL_SCALE,
} micro_dsp_scale;

/// Sign a1 and a2 are held in, as micro_dsp::ASign
typedef enum { MICRO_DSP_A_SIGN_STANDARD, MICRO_DSP_A_SIGN_NEGATED } micro_dsp_a_sign;

/// Filter types, the same values as micro_dsp::FilterType (see micro_dsp.h)
typedef enum {
  MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_Q = 0,
  MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_BANDWIDTH,
  MICRO_DSP_FILTER_TYPE_PEAKING_EQ,
  MICRO_DSP_FILTER_TYPE_BASS_SHELF,
  MICRO_DSP_FILTER_TYPE_TREBLE_SHELF,
  MICRO_DSP_FILTER_TYPE_LOW_SHELF,
  MICRO_DSP_FILTER_TYPE_HIGH_SHELF,
  MICRO_DSP_FILTER_TYPE_BUTTERWORTH_LOW_PASS_1,
  MICRO_DSP_FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1,
  MICRO_DSP_FILTER_TYPE_VARIABLE_Q_LOW_PASS_2,
  MICRO_DSP_FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2,
  MICRO_DSP_FILTER_TYPE_BUTTERWORTH_LOW_PASS_2,
  MICRO_DSP_FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2,
  MICRO_DSP_FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2,
  MICRO_DSP_FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2,
  MICRO_DSP_FILTER_TYPE_BESSEL_LOW_PASS_2,
  MICRO_DSP_FILTER_TYPE_BESSEL_HIGH_PASS_2,
  MICRO_DSP_FILTER_TYPE_CHEBYSHEV_LOW_PASS_2,
  MICRO_DSP_FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2,
  MICRO_DSP_FILTER_TYPE_NOTCH,
  MICRO_DSP_FILTER_TYPE_BAND_PASS,
  MICRO_DSP_FILTER_TYPE_ALL_PASS_1,
  MICRO_DSP_FILTER_TYPE_ALL_PASS_2,
} micro_dsp_filter_type;

/// A DAC profile (micro_dsp::DacProfile); defined in C++, C reaches them through these handles
// NOLINTNEXTLINE(readability-identifier-naming): the C name
typedef struct micro_dsp_dac_profile micro_dsp_dac_profile;
// NOLINTBEGIN(readability-identifier-naming): C names
extern const micro_dsp_dac_profile *const micro_dsp_standard_profile;
extern const micro_dsp_dac_profile *const micro_dsp_ti_tas58xx_profile;
extern const micro_dsp_dac_profile *const micro_dsp_ti_tas57xx_profile;
extern const micro_dsp_dac_profile *const micro_dsp_ti_aic3xxx_profile;
extern const micro_dsp_dac_profile *const micro_dsp_ti_pcm512x_profile;
// NOLINTEND(readability-identifier-naming)

/// micro_dsp::FLAT_BIQUAD, the flat biquad: b0 = 1, the rest 0
// NOLINTNEXTLINE(readability-identifier-naming): the C name
extern const micro_dsp_biquad micro_dsp_flat_biquad;

/// MICRO_DSP_VERSION, for example "0.5.0"
const char *micro_dsp_version(void);

/// micro_dsp::design_biquad(); dac NULL means micro_dsp_standard_profile, settings NULL gives ok false
micro_dsp_design_result micro_dsp_design_biquad(double sample_rate, const micro_dsp_dac_profile *dac,
                                                micro_dsp_filter_type type, double frequency,
                                                const micro_dsp_filter_settings *settings);

/// micro_dsp::bandwidth_hz_from_octaves()
double micro_dsp_bandwidth_hz_from_octaves(double octaves, double center_frequency);

/// micro_dsp::to_fixed_word()
int32_t micro_dsp_to_fixed_word(double value, uint8_t fraction_bits, micro_dsp_scale scale);

/// micro_dsp::db_to_linear(): 10^(gain_db / 20)
double micro_dsp_db_to_linear(double gain_db);

/// micro_dsp::q_from_octaves(): the Q for a bandwidth in octaves (RBJ cookbook)
double micro_dsp_q_from_octaves(double sample_rate, double octaves, double center_frequency);

/// micro_dsp::design_gain_biquad(): a biquad that only scales by gain_db, negated when invert
micro_dsp_design_result micro_dsp_design_gain_biquad(double gain_db, bool invert);

/// micro_dsp::all_pass_frequency_from_delay()
double micro_dsp_all_pass_frequency_from_delay(double sample_rate, double delay_seconds, double at_frequency);

/// micro_dsp::design_linkwitz_transform(): moves a sealed box's resonance f0, q0 to fp, qp
micro_dsp_design_result micro_dsp_design_linkwitz_transform(double sample_rate, double f0, double q0, double fp,
                                                            double qp);

/// micro_dsp::calculate_gain_db(): the gain of biquads in series at a frequency, in dB
double micro_dsp_calculate_gain_db(double sample_rate, const micro_dsp_biquad *biquads, size_t count, double frequency);

/// Result of micro_dsp_search_peak_gain_db(), as micro_dsp::PeakResult
typedef struct {
  double gain_db;
  double frequency;
  bool ok;
} micro_dsp_peak_result;

/// micro_dsp::peak_search_fits(): true when micro_dsp_search_peak_gain_db() takes the list (at most 16 not flat)
bool micro_dsp_peak_search_fits(const micro_dsp_biquad *biquads, size_t count);

/// micro_dsp::search_peak_gain_db(): the highest gain of biquads in series from f_start (1 Hz or more) to f_stop;
/// along true: the highest level along the list (docs/API.md#search_peak_gain_db)
micro_dsp_peak_result micro_dsp_search_peak_gain_db(double sample_rate, const micro_dsp_biquad *biquads, size_t count,
                                                    double f_start, double f_stop, bool along);

// ---- the DSP layer (micro_dsp_formats.h) ----

/// Result of micro_dsp_pack_biquad(), as micro_dsp::PackResult
typedef struct {
  double numerator_scale;
  uint8_t bytes_written;
  bool ok;
} micro_dsp_pack_result;

/// A processing block's format (micro_dsp::BiquadFormat); defined in C++, C reaches them through these handles
// NOLINTNEXTLINE(readability-identifier-naming): the C name
typedef struct micro_dsp_format micro_dsp_format;
// NOLINTBEGIN(readability-identifier-naming): C names
extern const micro_dsp_format *const micro_dsp_ti_tas58xx_eq_format;
extern const micro_dsp_format *const micro_dsp_ti_tas57xx_eq_format;
extern const micro_dsp_format *const micro_dsp_ti_tas57xx_bass_enhancer_format;
extern const micro_dsp_format *const micro_dsp_ti_aic32x4_eq_format;
extern const micro_dsp_format *const micro_dsp_ti_pcm512x_eq_format;
// NOLINTEND(readability-identifier-naming)

/// Largest biquad any format writes (an enum, so it is a constant in C as well)
enum { MICRO_DSP_MAX_PACKED_BIQUAD_BYTES = 40 };

/// micro_dsp::pack_biquad(): stores biquad in format; out holds out_size bytes, if ok = false, nothing is written
micro_dsp_pack_result micro_dsp_pack_biquad(const micro_dsp_format *format, const micro_dsp_biquad *biquad,
                                            micro_dsp_a_sign form, uint8_t *out, size_t out_size);

// NOLINTEND(modernize-use-using)

#ifdef __cplusplus
}
#endif
