// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The C side of test/c_interface.cpp: compiled as C (C99, -pedantic), so it also proves the header is valid C. It
// calls the C interface the way a C caller would.
#include "micro_dsp_c.h"

/* a filter type through a DAC profile (0 standard, 1 TAS58xx, 2 TAS57xx, 3 AIC3xxx), as a C caller asks for one */
static const micro_dsp_dac_profile *profile_of(int profile) {
  const micro_dsp_dac_profile *profiles[4] = {micro_dsp_standard_profile, micro_dsp_ti_tas58xx_profile,
                                              micro_dsp_ti_tas57xx_profile, micro_dsp_ti_aic3xxx_profile};
  return profiles[profile];
}

micro_dsp_biquad c_calculate(int profile, int type, double sample_rate, double frequency, double gain_db, double q,
                             double bandwidth_hz, double ripple_db) {
  const micro_dsp_filter_settings settings = {gain_db, q, bandwidth_hz, ripple_db};
  return micro_dsp_design_biquad(sample_rate, profile_of(profile), (micro_dsp_filter_type) type, frequency, &settings)
      .biquad;
}

int32_t c_to_fixed_word(double value) { return micro_dsp_to_fixed_word(value, 27, MICRO_DSP_SCALE_POWER_OF_TWO); }

double c_db_to_linear(double gain_db) { return micro_dsp_db_to_linear(gain_db); }

double c_q_from_octaves(double octaves, double sample_rate, double frequency) {
  return micro_dsp_q_from_octaves(sample_rate, octaves, frequency);
}

/* calculate, then store: the two calls a C caller makes; negated holds a1 and a2 negated in between */
micro_dsp_pack_result c_dsp(int format, int profile, int type, double frequency, double gain_db, double q,
                            double bandwidth_hz, double sample_rate, int negated, uint8_t *out) {
  const micro_dsp_a_sign form = negated ? MICRO_DSP_A_SIGN_NEGATED : MICRO_DSP_A_SIGN_STANDARD;
  const micro_dsp_format *formats[4] = {micro_dsp_ti_tas58xx_eq_format, micro_dsp_ti_tas57xx_eq_format,
                                        micro_dsp_ti_tas57xx_bass_enhancer_format, micro_dsp_ti_aic32x4_eq_format};
  const micro_dsp_filter_settings settings = {gain_db, q, bandwidth_hz, 0.5};
  micro_dsp_biquad b =
      micro_dsp_design_biquad(sample_rate, profile_of(profile), (micro_dsp_filter_type) type, frequency, &settings)
          .biquad;
  if (negated) {
    b.a1 = -b.a1;
    b.a2 = -b.a2;
  }
  return micro_dsp_pack_biquad(formats[format], &b, form, out, MICRO_DSP_MAX_PACKED_BIQUAD_BYTES);
}

/* the flat biquad object, and settings left out of an initializer (0 in C, so a Chebyshev ripple is 0) */
micro_dsp_biquad c_flat_design(void) { return micro_dsp_flat_biquad; }

micro_dsp_design_result c_chebyshev_left_out(void) {
  const micro_dsp_filter_settings settings = {.gain_db = 1.0};
  return micro_dsp_design_biquad(48000.0, NULL, MICRO_DSP_FILTER_TYPE_CHEBYSHEV_LOW_PASS_2, 1000.0, &settings);
}
