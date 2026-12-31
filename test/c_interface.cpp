// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Checks the C interface (include/micro_dsp_c.h) against the C++ functions it wraps: every filter type over a
// grid, through calls made from C (test/c_interface_calls.c), must give the same doubles and the same bytes.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "formula_design.h"
#include "micro_dsp.h"
#include "micro_dsp_c.h"
#include "micro_dsp_formats.h"

extern "C" {
micro_dsp_biquad c_flat_design(void);
micro_dsp_design_result c_chebyshev_left_out(void);
micro_dsp_biquad c_calculate(int profile, int type, double sample_rate, double frequency, double gain_db, double q,
                             double bandwidth_hz, double ripple_db);
int32_t c_to_fixed_word(double value);
double c_db_to_linear(double gain_db);
double c_q_from_octaves(double octaves, double sample_rate, double frequency);
micro_dsp_pack_result c_dsp(int format, int profile, int type, double frequency, double gain_db, double q,
                            double bandwidth_hz, double sample_rate, int negated, uint8_t *out);
}

using micro_dsp::FilterType;

static const micro_dsp::DacProfile *const PROFILES[4] = {&micro_dsp::STANDARD_PROFILE, &micro_dsp::TI_TAS58XX_PROFILE,
                                                          &micro_dsp::TI_TAS57XX_PROFILE, &micro_dsp::TI_AIC3XXX_PROFILE};

int main() {
  long compared = 0, different = 0;
  for (int profile = 0; profile < 4; profile++)
    for (int type = 0; type <= static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_2); type++)
      for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
        for (double f = 20.0; f < 20000.0; f *= 1.31)
          for (int g = -24; g <= 24; g += 3)
            for (const double q : {0.5, 0.707106781186548, 2.0, 10.0})
              for (const double bandwidth : {0.0, 150.0})  // with q set, a bandwidth too is refused by both
                for (const double ripple : {0.5, -1.0}) {
                  const micro_dsp_biquad c = c_calculate(profile, type, fs, f, g, q, bandwidth, ripple);
                  const auto b = micro_dsp::design_biquad(fs, *PROFILES[profile], static_cast<FilterType>(type), f,
                                                          {.gain_db = static_cast<double>(g),
                                                           .q = q,
                                                           .bandwidth_hz = bandwidth,
                                                           .ripple_db = ripple})
                                     .biquad;
                  compared++;
                  const bool same = c.b0 == b.b0 && c.b1 == b.b1 && c.b2 == b.b2 && c.a1 == b.a1 && c.a2 == b.a2;
                  if (!same) {
                    different++;
                    std::printf("different: profile %d, type %d, %g Hz, %d dB, Q %g, bandwidth %g, ripple %g, %g Hz "
                                "sample rate\n",
                                profile, type, f, g, q, bandwidth, ripple, fs);
                  }
                }
  for (const double v : {0.0, 1.0, -1.5, 3.14159, 15.99, -16.0}) {
    compared++;
    if (c_to_fixed_word(v) != micro_dsp::to_fixed_word(v, 27))
      different++;
  }
  for (const double g : {-12.0, 0.0, 6.0}) {
    compared++;
    if (c_db_to_linear(g) != micro_dsp::db_to_linear(g))
      different++;
  }
  for (const double octaves : {0.0, 0.3, 1.0, 3.0})
    for (const double f : {50.0, 5000.0}) {
      compared++;
      if (c_q_from_octaves(octaves, 48000.0, f) != micro_dsp::q_from_octaves(48000.0, octaves, f))
        different++;
    }

  // the DSP layer: every filter type, each format, from C against C++
  const micro_dsp::BiquadFormat *formats[4] = {&micro_dsp::TI_TAS58XX_EQ_FORMAT, &micro_dsp::TI_TAS57XX_EQ_FORMAT,
                                               &micro_dsp::TI_TAS57XX_BASS_ENHANCER_FORMAT, &micro_dsp::TI_AIC32X4_EQ_FORMAT};
  for (int format = 0; format < 4; format++)
    for (int type = 0; type <= static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_2); type++)
      for (double f = 20.0; f < 20000.0; f *= 1.9)
        for (int g = -24; g <= 24; g += 8)
          for (const double q : {0.3, 1.0, 5.0}) {
            uint8_t cpp_bytes[micro_dsp::MAX_PACKED_BIQUAD_BYTES] = {0};
            const auto b = micro_dsp::design_biquad(48000.0, micro_dsp::TI_TAS58XX_PROFILE, static_cast<FilterType>(type),
                                                    f, {.gain_db = static_cast<double>(g), .q = q})
                               .biquad;
            const auto r = micro_dsp::pack_biquad(*formats[format], b, cpp_bytes);
            // from C in the standard form, and in the negated form (which must give the same bytes)
            for (const int negated : {0, 1}) {
              uint8_t c_bytes[MICRO_DSP_MAX_PACKED_BIQUAD_BYTES] = {0};
              const auto cr = c_dsp(format, 1, type, f, g, q, 0.0, 48000.0, negated, c_bytes);
              compared++;
              bool same =
                  cr.ok == r.ok && cr.bytes_written == r.bytes_written && cr.numerator_scale == r.numerator_scale;
              for (int k = 0; same && k < r.bytes_written; k++)
                same = c_bytes[k] == cpp_bytes[k];
              if (!same)
                different++;
            }
          }
  // the handles are the C++ objects themselves (one shared type)
  const auto check = [&](bool ok) {
    compared++;
    different += ok ? 0 : 1;
  };
  check(micro_dsp_standard_profile == &micro_dsp::STANDARD_PROFILE && micro_dsp_ti_tas58xx_profile == &micro_dsp::TI_TAS58XX_PROFILE &&
        micro_dsp_ti_tas57xx_profile == &micro_dsp::TI_TAS57XX_PROFILE && micro_dsp_ti_aic3xxx_profile == &micro_dsp::TI_AIC3XXX_PROFILE);
  check(micro_dsp_ti_tas58xx_eq_format == &micro_dsp::TI_TAS58XX_EQ_FORMAT && micro_dsp_ti_tas57xx_eq_format == &micro_dsp::TI_TAS57XX_EQ_FORMAT &&
        micro_dsp_ti_tas57xx_bass_enhancer_format == &micro_dsp::TI_TAS57XX_BASS_ENHANCER_FORMAT &&
        micro_dsp_ti_aic32x4_eq_format == &micro_dsp::TI_AIC32X4_EQ_FORMAT);
  // an enum value out of range is refused, never taken as another value (257 is the second type after a uint8_t cast)
  for (const int bad : {-1, 24, 257, 1000}) {
    const micro_dsp_filter_settings eq = {1.0, 1.0, 0.0, 0.5};
    const micro_dsp_design_result r = micro_dsp_design_biquad(48000.0, micro_dsp_ti_tas58xx_profile,
                                                              static_cast<micro_dsp_filter_type>(bad), 1000.0, &eq);
    check(!r.ok && r.biquad.b0 == 1.0 && r.biquad.b1 == 0.0 && r.biquad.a2 == 0.0);
  }
  {  // settings by pointer: NULL gives ok false, a field left out is 0, and the flat biquad is one object
    const micro_dsp_design_result none =
        micro_dsp_design_biquad(48000.0, nullptr, MICRO_DSP_FILTER_TYPE_ALL_PASS_1, 1000.0, nullptr);
    check(!none.ok && none.biquad.b0 == 1.0 && none.biquad.a1 == 0.0);
    check(!c_chebyshev_left_out().ok);  // C leaves ripple_db 0, which a Chebyshev filter refuses
    const micro_dsp_biquad flat = c_flat_design();
    check(flat.b0 == 1.0 && flat.b1 == 0.0 && flat.b2 == 0.0 && flat.a1 == 0.0 && flat.a2 == 0.0);
    check(micro_dsp_flat_biquad.b0 == micro_dsp::FLAT_BIQUAD.b0);
  }
  check(micro_dsp_to_fixed_word(0.5, 27, static_cast<micro_dsp_scale>(2)) == 0);
  check(micro_dsp_to_fixed_word(0.5, 27, static_cast<micro_dsp_scale>(-1)) == 0);
  // more than 31 fraction bits is taken as 31
  check(micro_dsp::to_fixed_word(0.25, 32) == micro_dsp::to_fixed_word(0.25, 31));
  check(micro_dsp::to_fixed_word(0.25, 255, micro_dsp::Scale::SCALE_FULL_SCALE) ==
        micro_dsp::to_fixed_word(0.25, 31, micro_dsp::Scale::SCALE_FULL_SCALE));
  // a null list with a count is refused; the version is the header's
  const micro_dsp_peak_result none = micro_dsp_search_peak_gain_db(48000.0, nullptr, 1, 20.0, 20000.0, false);
  check(!none.ok && std::isnan(none.gain_db) && std::isnan(none.frequency));
  check(!micro_dsp_peak_search_fits(nullptr, 1) && micro_dsp_peak_search_fits(nullptr, 0));
  {  // the limit, as the C++ function: 16 biquads that are not flat fit, 17 do not, flat ones do not count
    const micro_dsp_filter_settings eq = {1.0, 1.0, 0.0, 0.5};
    const micro_dsp_biquad boost =
        micro_dsp_design_biquad(48000.0, micro_dsp_ti_tas58xx_profile, MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_Q, 1000.0, &eq)
            .biquad;
    micro_dsp_biquad list[20];
    for (size_t i = 0; i < 20; i++)
      list[i] = i < 16 ? boost : micro_dsp_biquad{1.0, 0.0, 0.0, 0.0, 0.0};
    check(micro_dsp_peak_search_fits(list, 20));
    list[19] = boost;
    check(!micro_dsp_peak_search_fits(list, 20) && !micro_dsp_search_peak_gain_db(48000.0, list, 20, 20.0, 20000.0, true).ok);
  }
  check(std::strcmp(micro_dsp_version(), MICRO_DSP_VERSION) == 0);
  const micro_dsp_biquad flat{1.0, 0.0, 0.0, 0.0, 0.0};
  uint8_t bytes[MICRO_DSP_MAX_PACKED_BIQUAD_BYTES];
  check(
      !micro_dsp_pack_biquad(micro_dsp_ti_tas58xx_eq_format, &flat, static_cast<micro_dsp_a_sign>(2), bytes, sizeof bytes).ok);
  check(micro_dsp_pack_biquad(micro_dsp_ti_tas58xx_eq_format, &flat, MICRO_DSP_A_SIGN_NEGATED, bytes, sizeof bytes).ok);
  // a buffer shorter than the format's biquad is refused
  check(!micro_dsp_pack_biquad(micro_dsp_ti_tas58xx_eq_format, &flat, MICRO_DSP_A_SIGN_STANDARD, bytes, 19).ok);
  check(micro_dsp_pack_biquad(micro_dsp_ti_tas58xx_eq_format, &flat, MICRO_DSP_A_SIGN_STANDARD, bytes, 20).bytes_written ==
        20);
  std::printf("C interface against C++: compared %ld, different %ld\n", compared, different);
  return different == 0 ? 0 : 1;
}
