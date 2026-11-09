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
using micro_dsp::FilterFormula;
using micro_dsp::Overflow;
using micro_dsp::Scale;

// The C enumerations must keep the C++ values, so a cast converts them
static_assert(static_cast<int>(FilterFormula::PHASE_SHIFT) == MICRO_DSP_FILTER_FORMULA_PHASE_SHIFT,
              "C and C++ filter types differ");
static_assert(static_cast<int>(FilterFormula::ALL_PASS_FIRST_ORDER) == MICRO_DSP_FILTER_FORMULA_ALL_PASS_FIRST_ORDER,
              "C and C++ filter types differ");
static_assert(static_cast<int>(FilterFormula::TREBLE_SHELF) == MICRO_DSP_FILTER_FORMULA_TREBLE_SHELF,
              "C and C++ filter types differ");
static_assert(static_cast<int>(FilterFormula::BAND_PASS) == MICRO_DSP_FILTER_FORMULA_BAND_PASS,
              "C and C++ filter types differ");
static_assert(static_cast<int>(Scale::FULL_SCALE) == MICRO_DSP_FULL_SCALE, "C and C++ scales differ");
static_assert(static_cast<int>(Overflow::STRICT) == MICRO_DSP_STRICT, "C and C++ overflow options differ");

static micro_dsp_biquad to_c(const micro_dsp::Biquad &b) { return {b.b0, b.b1, b.b2, b.a1, b.a2}; }

micro_dsp_biquad micro_dsp_design_formula_biquad(micro_dsp_filter_formula type, double sample_rate, double frequency,
                                                 double gain_db, double q, double ripple_db, micro_dsp_a_sign form) {
  return to_c(micro_dsp::design_formula_biquad(static_cast<FilterFormula>(type), sample_rate, frequency, gain_db, q,
                                               ripple_db, static_cast<micro_dsp::ASign>(form)));
}

static_assert(static_cast<int>(micro_dsp::DacFilter::PHASE_SHIFT_1) == MICRO_DSP_DAC_FILTER_PHASE_SHIFT_1,
              "C and C++ filters differ");
static_assert(static_cast<int>(micro_dsp::DacFilter::NOTCH) == MICRO_DSP_DAC_FILTER_NOTCH, "C and C++ filters differ");

// A C handle is a C++ DacProfile seen through an incomplete C type
static const micro_dsp_dac_profile *handle(const micro_dsp::DacProfile &dac) noexcept {
  return reinterpret_cast<const micro_dsp_dac_profile *>(&dac);
}
const micro_dsp_dac_profile *const micro_dsp_standard = handle(micro_dsp::STANDARD);
const micro_dsp_dac_profile *const micro_dsp_ti_tas58xx = handle(micro_dsp::TI_TAS58XX);
const micro_dsp_dac_profile *const micro_dsp_ti_tas57xx = handle(micro_dsp::TI_TAS57XX);

micro_dsp_biquad micro_dsp_design_dac_biquad(micro_dsp_dac_filter filter, double sample_rate, double frequency,
                                             double gain_db, double q, const micro_dsp_dac_profile *dac,
                                             double ripple_db) {
  const micro_dsp::DacProfile &profile =
      dac == nullptr ? micro_dsp::STANDARD : *reinterpret_cast<const micro_dsp::DacProfile *>(dac);
  return to_c(micro_dsp::design_dac_biquad(static_cast<micro_dsp::DacFilter>(filter), sample_rate, frequency, gain_db,
                                           q, profile, ripple_db));
}

double micro_dsp_q_from_prewarped_bandwidth(double bandwidth_hz, double sample_rate, double frequency) {
  return micro_dsp::q_from_prewarped_bandwidth(bandwidth_hz, sample_rate, frequency);
}

double micro_dsp_bandwidth_hz_from_octaves(double frequency, double octaves) {
  return micro_dsp::bandwidth_hz_from_octaves(frequency, octaves);
}

micro_dsp_fixed_biquad micro_dsp_to_fixed_biquad(const micro_dsp_biquad *biquad, uint8_t fraction_bits, bool negate_a,
                                                 micro_dsp_scale scale, micro_dsp_overflow overflow,
                                                 micro_dsp_a_sign form) {
  if (biquad == nullptr)
    return {{0, 0, 0, 0, 0}, false, 1.0};
  const micro_dsp::Biquad b{biquad->b0, biquad->b1, biquad->b2, biquad->a1, biquad->a2};
  const micro_dsp::FixedBiquad r =
      micro_dsp::to_fixed_biquad(b, fraction_bits, negate_a, static_cast<Scale>(scale), static_cast<Overflow>(overflow),
                                 static_cast<micro_dsp::ASign>(form));
  return {{r.coefficients.b0, r.coefficients.b1, r.coefficients.b2, r.coefficients.a1, r.coefficients.a2},
          r.ok,
          r.numerator_scale};
}

int32_t micro_dsp_to_fixed_value(double value, uint8_t fraction_bits, micro_dsp_scale scale) {
  return micro_dsp::to_fixed_value(value, fraction_bits, static_cast<Scale>(scale));
}

double micro_dsp_db_to_linear(double gain_db) { return micro_dsp::db_to_linear(gain_db); }

// a C array of biquads is read as the C++ type: the same five doubles in the same order
static_assert(sizeof(micro_dsp_biquad) == sizeof(micro_dsp::Biquad), "C and C++ biquads differ");
static_assert(offsetof(micro_dsp_biquad, a2) == offsetof(micro_dsp::Biquad, a2), "C and C++ biquads differ");
static const micro_dsp::Biquad *from_c(const micro_dsp_biquad *biquads) {
  return reinterpret_cast<const micro_dsp::Biquad *>(biquads);
}

micro_dsp_biquad micro_dsp_gain_biquad(double gain_db, bool invert) {
  return to_c(micro_dsp::gain_biquad(gain_db, invert));
}

double micro_dsp_all_pass_frequency_for_delay(double delay_seconds) {
  return micro_dsp::all_pass_frequency_for_delay(delay_seconds);
}

micro_dsp_biquad micro_dsp_linkwitz_transform(double f0, double q0, double fp, double qp, double sample_rate) {
  return to_c(micro_dsp::linkwitz_transform(f0, q0, fp, qp, sample_rate));
}

double micro_dsp_magnitude_db(const micro_dsp_biquad *biquad, double frequency, double sample_rate) {
  if (biquad == nullptr)
    return std::nan("");
  return micro_dsp::magnitude_db(*from_c(biquad), frequency, sample_rate);
}

double micro_dsp_chain_magnitude_db(const micro_dsp_biquad *biquads, size_t count, double frequency,
                                    double sample_rate) {
  return micro_dsp::chain_magnitude_db(from_c(biquads), count, frequency, sample_rate);
}

micro_dsp_chain_peak micro_dsp_chain_peak_db(const micro_dsp_biquad *biquads, size_t count, double sample_rate,
                                             double f_start, double f_stop, unsigned steps_per_octave) {
  const micro_dsp::ChainPeak p =
      micro_dsp::chain_peak_db(from_c(biquads), count, sample_rate, f_start, f_stop, steps_per_octave);
  return {p.gain_db, p.frequency};
}

double micro_dsp_q_from_octaves(double octaves, double sample_rate, double frequency) {
  return micro_dsp::q_from_octaves(octaves, sample_rate, frequency);
}

// ---- the DSP layer ----

static_assert(MICRO_DSP_MAX_PACKED_BIQUAD_BYTES == micro_dsp::MAX_PACKED_BIQUAD_BYTES,
              "C and C++ largest biquad sizes differ");

// A C handle is a C++ BiquadFormat seen through an incomplete C type
static const micro_dsp_format *handle(const BiquadFormat &format) noexcept {
  return reinterpret_cast<const micro_dsp_format *>(&format);
}
static const BiquadFormat *format_of(const micro_dsp_format *handle) {
  return reinterpret_cast<const BiquadFormat *>(handle);
}

const micro_dsp_format *const micro_dsp_ti_tas58xx_eq = handle(micro_dsp::TI_TAS58XX_EQ);
const micro_dsp_format *const micro_dsp_ti_tas57xx_eq = handle(micro_dsp::TI_TAS57XX_EQ);
const micro_dsp_format *const micro_dsp_ti_tas57xx_bass_enhancer = handle(micro_dsp::TI_TAS57XX_BASS_ENHANCER);

static micro_dsp_pack_result to_c(const micro_dsp::PackResult &r) { return {r.ok, r.numerator_scale, r.bytes}; }

uint8_t micro_dsp_packed_biquad_bytes(const micro_dsp_format *format) {
  return format == nullptr ? 0 : micro_dsp::packed_biquad_bytes(*format_of(format));
}

micro_dsp_pack_result micro_dsp_pack_biquad(const micro_dsp_format *format, const micro_dsp_biquad *biquad,
                                            uint8_t *out, micro_dsp_a_sign form) {
  if (format == nullptr || biquad == nullptr)
    return {false, 1.0, 0};
  const micro_dsp::Biquad b{biquad->b0, biquad->b1, biquad->b2, biquad->a1, biquad->a2};
  return to_c(micro_dsp::pack_biquad(*format_of(format), b, out, static_cast<micro_dsp::ASign>(form)));
}

const char *micro_dsp_version(void) { return micro_dsp::VERSION; }
