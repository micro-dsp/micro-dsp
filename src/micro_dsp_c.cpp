// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The C interface: each function converts its arguments and calls the C++ function of the same name
// A separate file, so a C++ caller that never uses it links none of it
#include "micro_dsp_c.h"

#include <cmath>
#include <cstddef>

#include "micro_dsp.h"
#include "micro_dsp_formats.h"

using micro_dsp::BiquadFormat;
using micro_dsp::FilterType;
using micro_dsp::Scale;

// The C enumerations must keep the C++ values, so a cast converts them
// every value of each is checked here, so a value added to one list and not the other does not build
static_assert(static_cast<int>(FilterType::FILTER_TYPE_EQUALIZER_BY_Q) == MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_Q);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH) ==
              MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_BANDWIDTH);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_PEAKING_EQ) == MICRO_DSP_FILTER_TYPE_PEAKING_EQ);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BASS_SHELF) == MICRO_DSP_FILTER_TYPE_BASS_SHELF);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_TREBLE_SHELF) == MICRO_DSP_FILTER_TYPE_TREBLE_SHELF);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_LOW_SHELF) == MICRO_DSP_FILTER_TYPE_LOW_SHELF);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_HIGH_SHELF) == MICRO_DSP_FILTER_TYPE_HIGH_SHELF);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_1) ==
              MICRO_DSP_FILTER_TYPE_BUTTERWORTH_LOW_PASS_1);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1) ==
              MICRO_DSP_FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_VARIABLE_Q_LOW_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_BUTTERWORTH_LOW_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2) == MICRO_DSP_FILTER_TYPE_BESSEL_LOW_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BESSEL_HIGH_PASS_2) == MICRO_DSP_FILTER_TYPE_BESSEL_HIGH_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_CHEBYSHEV_LOW_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_CHEBYSHEV_LOW_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2) ==
              MICRO_DSP_FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_NOTCH) == MICRO_DSP_FILTER_TYPE_NOTCH);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_BAND_PASS) == MICRO_DSP_FILTER_TYPE_BAND_PASS);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_1) == MICRO_DSP_FILTER_TYPE_ALL_PASS_1);
static_assert(static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_2) == MICRO_DSP_FILTER_TYPE_ALL_PASS_2);
static_assert(sizeof(micro_dsp::FilterSettings) == 4 * sizeof(double) &&
                  alignof(micro_dsp::FilterSettings) == alignof(double),
              "C and C++ filter settings differ");
static_assert(static_cast<int>(Scale::SCALE_POWER_OF_TWO) == MICRO_DSP_SCALE_POWER_OF_TWO);
static_assert(static_cast<int>(Scale::SCALE_FULL_SCALE) == MICRO_DSP_SCALE_FULL_SCALE);
static_assert(static_cast<int>(micro_dsp::ASign::A_SIGN_STANDARD) == MICRO_DSP_A_SIGN_STANDARD);
static_assert(static_cast<int>(micro_dsp::ASign::A_SIGN_NEGATED) == MICRO_DSP_A_SIGN_NEGATED);

// Last value of each C enumeration: a value beyond it (or below 0) gives ok false, never another value's result
static bool in_range(int value, int last) { return value >= 0 && value <= last; }

// The failed design, as the C++ functions give it
static micro_dsp_design_result failed_c() {
  micro_dsp_design_result r;
  r.biquad.b0 = 1.0;
  r.biquad.b1 = 0.0;
  r.biquad.b2 = 0.0;
  r.biquad.a1 = 0.0;
  r.biquad.a2 = 0.0;
  r.ok = false;
  r.validated = false;
  return r;
}

static micro_dsp_design_result to_c(const micro_dsp::DesignResult &r) { return {r.biquad, r.ok, r.validated}; }

// The flat biquad: the C++ constant, one object for both interfaces
constinit const micro_dsp_biquad micro_dsp_flat_biquad = micro_dsp::FLAT_BIQUAD;

// A C handle is the address of the C++ profile (one shared type): a constant, set at build time, no start-up code
constinit const micro_dsp_dac_profile *const micro_dsp_standard_profile = &micro_dsp::STANDARD_PROFILE;
constinit const micro_dsp_dac_profile *const micro_dsp_ti_tas58xx_profile = &micro_dsp::TI_TAS58XX_PROFILE;
constinit const micro_dsp_dac_profile *const micro_dsp_ti_tas57xx_profile = &micro_dsp::TI_TAS57XX_PROFILE;
constinit const micro_dsp_dac_profile *const micro_dsp_ti_aic3xxx_profile = &micro_dsp::TI_AIC3XXX_PROFILE;
constinit const micro_dsp_dac_profile *const micro_dsp_ti_pcm512x_profile = &micro_dsp::TI_PCM512X_PROFILE;

micro_dsp_design_result micro_dsp_design_biquad(double sample_rate, const micro_dsp_dac_profile *dac,
                                                micro_dsp_filter_type type, double frequency,
                                                const micro_dsp_filter_settings *settings) {
  if (settings == nullptr || !in_range(type, MICRO_DSP_FILTER_TYPE_ALL_PASS_2))
    return failed_c();
  const micro_dsp::DacProfile &profile = dac == nullptr ? micro_dsp::STANDARD_PROFILE : *dac;
  return to_c(micro_dsp::design_biquad(sample_rate, profile, static_cast<FilterType>(type), frequency, *settings));
}

double micro_dsp_bandwidth_hz_from_octaves(double octaves, double center_frequency) {
  return micro_dsp::bandwidth_hz_from_octaves(octaves, center_frequency);
}

int32_t micro_dsp_to_fixed_word(double value, uint8_t fraction_bits, micro_dsp_scale scale) {
  if (!in_range(scale, MICRO_DSP_SCALE_FULL_SCALE))
    return 0;
  return micro_dsp::to_fixed_word(value, fraction_bits, static_cast<Scale>(scale));
}

double micro_dsp_db_to_linear(double gain_db) { return micro_dsp::db_to_linear(gain_db); }

micro_dsp_design_result micro_dsp_design_gain_biquad(double gain_db, bool invert) {
  return to_c(micro_dsp::design_gain_biquad(gain_db, invert));
}

double micro_dsp_all_pass_frequency_from_delay(double sample_rate, double delay_seconds, double at_frequency) {
  return micro_dsp::all_pass_frequency_from_delay(sample_rate, delay_seconds, at_frequency);
}

micro_dsp_design_result micro_dsp_design_linkwitz_transform(double sample_rate, double f0, double q0, double fp,
                                                            double qp) {
  return to_c(micro_dsp::design_linkwitz_transform(sample_rate, f0, q0, fp, qp));
}

double micro_dsp_calculate_gain_db(double sample_rate, const micro_dsp_biquad *biquads, size_t count,
                                   double frequency) {
  if (biquads == nullptr && count != 0)
    return std::nan("");
  return micro_dsp::calculate_gain_db(sample_rate, {biquads, count}, frequency);
}

bool micro_dsp_peak_search_fits(const micro_dsp_biquad *biquads, size_t count) {
  if (biquads == nullptr && count != 0)
    return false;
  return micro_dsp::peak_search_fits({biquads, count});
}

micro_dsp_peak_result micro_dsp_search_peak_gain_db(double sample_rate, const micro_dsp_biquad *biquads, size_t count,
                                                    double f_start, double f_stop, bool along) {
  // one result, filled in field by field and returned in place: a copy of the whole is a call to memcpy on the ESP32
  micro_dsp_peak_result out;
  out.ok = false;
  out.gain_db = std::nan("");
  out.frequency = out.gain_db;
  if (biquads == nullptr && count != 0)
    return out;
  const micro_dsp::PeakResult p = micro_dsp::search_peak_gain_db(sample_rate, {biquads, count}, f_start, f_stop, along);
  out.ok = p.ok;
  out.gain_db = p.gain_db;
  out.frequency = p.frequency;
  return out;
}

double micro_dsp_q_from_octaves(double sample_rate, double octaves, double center_frequency) {
  return micro_dsp::q_from_octaves(sample_rate, octaves, center_frequency);
}

// ---- the DSP layer ----

static_assert(MICRO_DSP_MAX_PACKED_BIQUAD_BYTES == micro_dsp::MAX_PACKED_BIQUAD_BYTES,
              "C and C++ largest biquad sizes differ");

// A C handle is the address of the C++ format (one shared type), set at build time
constinit const micro_dsp_format *const micro_dsp_ti_tas58xx_eq_format = &micro_dsp::TI_TAS58XX_EQ_FORMAT;
constinit const micro_dsp_format *const micro_dsp_ti_tas57xx_eq_format = &micro_dsp::TI_TAS57XX_EQ_FORMAT;
constinit const micro_dsp_format *const micro_dsp_ti_tas57xx_bass_enhancer_format =
    &micro_dsp::TI_TAS57XX_BASS_ENHANCER_FORMAT;
constinit const micro_dsp_format *const micro_dsp_ti_aic32x4_eq_format = &micro_dsp::TI_AIC32X4_EQ_FORMAT;
constinit const micro_dsp_format *const micro_dsp_ti_pcm512x_eq_format = &micro_dsp::TI_PCM512X_EQ_FORMAT;

static micro_dsp_pack_result to_c(const micro_dsp::PackResult &r) { return {r.numerator_scale, r.bytes_written, r.ok}; }

micro_dsp_pack_result micro_dsp_pack_biquad(const micro_dsp_format *format, const micro_dsp_biquad *biquad,
                                            micro_dsp_a_sign form, uint8_t *out, size_t out_size) {
  if (format == nullptr || biquad == nullptr || out == nullptr || !in_range(form, MICRO_DSP_A_SIGN_NEGATED))
    return {1.0, 0, false};
  return to_c(micro_dsp::pack_biquad(*format, *biquad, static_cast<micro_dsp::ASign>(form), {out, out_size}));
}

const char *micro_dsp_version(void) { return MICRO_DSP_VERSION; }
