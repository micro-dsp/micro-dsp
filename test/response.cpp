// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// calculate_gain_db(), search_peak_gain_db(), design_linkwitz_transform(), design_gain_biquad() and
// all_pass_frequency_from_delay(), and their C functions:
// - calculate_gain_db() of one biquad against the transfer function evaluated directly in long double complex
//   arithmetic, every type
// - known values: Butterworth -3.0103 dB at the corner, a peaking filter's gain at its centre, the flat biquad 0 dB
// - a chain equals the sum of its biquads' dB; search_peak_gain_db() finds a known peak
// - the Linkwitz transform against its analog response, and its low and high frequency gains
// - impossible inputs, and the C functions against the C++ ones
#include <cmath>
#include <complex>
#include <cstdio>
#include <initializer_list>

#include "formula_design.h"
#include "micro_dsp.h"
#include "reference_design.h"
#include "micro_dsp_c.h"

using namespace micro_dsp;

static int failures = 0;

static void expect(bool ok, const char *what, double got, double want) {
  if (ok)
    return;
  failures++;
  if (failures <= 20)
    std::printf("FAIL %s: got %.9g, want %.9g\n", what, got, want);
}

static double direct_db(const Biquad &b, double f, double fs) {
  const std::complex<long double> z1 = std::polar(1.0L, -2.0L * 3.14159265358979323846264338327950288L * f / fs);
  const std::complex<long double> z2 = z1 * z1;
  const std::complex<long double> n = (long double) b.b0 + (long double) b.b1 * z1 + (long double) b.b2 * z2;
  const std::complex<long double> d = 1.0L + (long double) b.a1 * z1 + (long double) b.a2 * z2;
  return (double) (20.0L * std::log10(std::abs(n) / std::abs(d)));
}

int main() {
  // calculate_gain_db against the direct evaluation (above -120 dB, where both are meaningful), within 1e-6 dB per dB
  // of level
  long compared = 0;
  double worst = 0.0;
  for (int type = 0; type <= static_cast<int>(FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ); type++)
    for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
      for (double f0 = 20.0; f0 < std::fmin(20000.0, 0.49 * fs); f0 *= 1.7)
        for (const double g : {-12.0, 6.0})
          for (const double q : {0.5, 0.707, 3.0}) {
            const Biquad b = design_formula_biquad(fs, static_cast<FilterFormula>(type), f0, g, q).biquad;
            for (double f = 10.0; f < 0.5 * fs; f *= 1.37) {
              const double want = direct_db(b, f, fs);
              if (want < -120.0)
                continue;
              const double got = calculate_gain_db(fs, b, f);
              compared++;
              const double diff = std::fabs(got - want);
              if (diff > worst)
                worst = diff;
              // 1e-6 dB, relative to the level deep in a stopband, where the numerator cancels
              expect(diff < 1e-6 * (1.0 + std::fabs(want)), "calculate_gain_db against the direct evaluation", got,
                     want);
            }
          }
  std::printf("calculate_gain_db against direct evaluation: %ld values, largest difference %.3g dB\n", compared, worst);

  // known values, to the design's accuracy (about 1e-6 dB)
  static constexpr double DESIGN_DB = 1e-5;
  expect(
      std::fabs(
          calculate_gain_db(
              48000,
              design_formula_biquad(48000, FilterFormula::FILTER_FORMULA_LOW_PASS, 1000, 0, std::sqrt(0.5)).biquad,
              1000) +
          10.0 * std::log10(2.0)) < DESIGN_DB,
      "Butterworth low pass at its corner",
      calculate_gain_db(
          48000, design_formula_biquad(48000, FilterFormula::FILTER_FORMULA_LOW_PASS, 1000, 0, std::sqrt(0.5)).biquad,
          1000),
      -3.0103);
  const double peak_at_centre = calculate_gain_db(
      96000, design_formula_biquad(96000, FilterFormula::FILTER_FORMULA_PEAKING, 1000, 6, 2).biquad, 1000);
  expect(std::fabs(peak_at_centre - 6.0) < DESIGN_DB, "peaking filter at its centre", peak_at_centre, 6.0);
  for (const double f : {0.0, 100.0, 24000.0})
    expect(calculate_gain_db(48000, FLAT_BIQUAD, f) == 0.0, "flat biquad",
           calculate_gain_db(48000, FLAT_BIQUAD, f), 0);
  // a notch with its zero exactly on the unit circle at Fs / 4 (b0 = b2, b1 = 0), so the floor is reached
  const double notch_floor = calculate_gain_db(48000, Biquad{1.0, 0.0, 1.0, 0.0, 0.9}, 12000);
  expect(notch_floor < -150.0 && notch_floor >= -200.0, "notch at its centre (floor -200 dB)", notch_floor, -200);

  // a chain is the sum of its biquads
  const Biquad chain[3] = {design_formula_biquad(96000, FilterFormula::FILTER_FORMULA_HIGH_PASS, 40, 0, 0.707).biquad,
                           design_formula_biquad(96000, FilterFormula::FILTER_FORMULA_PEAKING, 1000, 6, 2).biquad,
                           design_formula_biquad(96000, FilterFormula::FILTER_FORMULA_LOW_SHELF, 100, 4, 0.7).biquad};
  for (double f = 20.0; f < 48000.0; f *= 1.5) {
    const double sum = calculate_gain_db(96000, chain[0], f) + calculate_gain_db(96000, chain[1], f) +
                       calculate_gain_db(96000, chain[2], f);
    const double got = calculate_gain_db(96000, chain, f);
    expect(std::fabs(got - sum) < 1e-9, "chain against the sum of its biquads", got, sum);
  }
  expect(calculate_gain_db(96000, std::span<const Biquad>{}, 1000) == 0.0, "empty chain",
         calculate_gain_db(96000, std::span<const Biquad>{}, 1000), 0);

  // the peak of one peaking filter is exactly its gain at its centre: found within 0.02 dB for sharp peaks too, near
  // Nyquist included, where a plain sweep reads them several dB low
  double peak_worst = 0.0, peak_f_worst = 0.0;
  for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
    for (double f0 = 20.0; f0 < std::fmin(20000.0, 0.49 * fs); f0 *= 1.0137)
      for (const double q : {1.0, 3.0, 10.0})
        for (const double g : {3.0, 15.0}) {
          const Biquad b = design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_PEAKING, f0, g, q).biquad;
          const PeakResult found = search_peak_gain_db(fs, b, 5, 20000);
          peak_worst = std::fmax(peak_worst, std::fabs(found.gain_db - g));
          peak_f_worst = std::fmax(peak_f_worst, std::fabs(found.frequency / f0 - 1.0));
        }
  expect(peak_worst < 0.02, "single peaks found within 0.02 dB (Q 1 to 10, 20 Hz to 20 kHz)", peak_worst, 0.0);
  expect(peak_f_worst < 1e-3, "single peaks found at their frequency (0.1 %)", peak_f_worst, 0.0);
  std::printf("search_peak_gain_db on single peaks: largest gain error %.2g dB, frequency error %.2g\n", peak_worst,
              peak_f_worst);
  // a narrow peak beside a broad, lower one: the narrow one is the answer
  const Biquad two[2] = {design_formula_biquad(48000, FilterFormula::FILTER_FORMULA_PEAKING, 300, 6, 0.5).biquad,
                         design_formula_biquad(48000, FilterFormula::FILTER_FORMULA_PEAKING, 18517, 12, 10).biquad};
  const PeakResult narrow = search_peak_gain_db(48000, {two, 2}, 20, 20000);
  const double narrow_true = calculate_gain_db(48000, {two, 2}, 18517);
  expect(std::fabs(narrow.gain_db - narrow_true) < 0.01, "narrow peak beside a broad one", narrow.gain_db, narrow_true);
  // the stop frequency is included, and limited to Nyquist
  const Biquad treble = design_formula_biquad(48000, FilterFormula::FILTER_FORMULA_HIGH_SHELF, 5000, 6, 0.707).biquad;
  const PeakResult top = search_peak_gain_db(48000, treble, 1000, 100000);
  // the response is flat at Nyquist (zero slope), so the refined maximum may land a hair below it with the same value:
  // within the golden-section search's resolution there (12 steps over 1/24 octave, about 2.3 Hz)
  expect(std::fabs(top.frequency - 24000.0) < 3.0, "sweep stops at Nyquist", top.frequency, 24000.0);
  expect(std::fabs(top.gain_db - calculate_gain_db(48000, treble, 24000)) < 1e-9, "peak at Nyquist", top.gain_db,
         calculate_gain_db(48000, treble, 24000));

  // the Linkwitz transform: 80 Hz Q 0.707 to 50 Hz Q 0.5 at 96 kHz
  const Biquad lt = design_linkwitz_transform(96000, 80, 0.707, 50, 0.5).biquad;
  const double low_gain = 40.0 * std::log10(80.0 / 50.0);  // (f0 / fp)^2 in dB, 8.16 dB
  const double at_1hz = calculate_gain_db(96000, lt, 1);
  expect(std::fabs(at_1hz - low_gain) < 0.01, "Linkwitz transform low frequency gain", at_1hz, low_gain);
  const double at_10k = calculate_gain_db(96000, lt, 10000);
  expect(std::fabs(at_10k) < 0.01, "Linkwitz transform high frequency gain", at_10k, 0.0);
  double lt_worst = 0.0;
  for (double f = 5.0; f < 2000.0; f *= 1.2) {
    const std::complex<double> s(0.0, 2.0 * 3.14159265358979323846 * f);
    const double w0 = 2.0 * 3.14159265358979323846 * 80.0, wp = 2.0 * 3.14159265358979323846 * 50.0;
    const double analog =
        20.0 * std::log10(std::abs((s * s + w0 / 0.707 * s + w0 * w0) / (s * s + wp / 0.5 * s + wp * wp)));
    const double diff = std::fabs(calculate_gain_db(96000, lt, f) - analog);
    if (diff > lt_worst)
      lt_worst = diff;
  }
  expect(lt_worst < 0.001, "Linkwitz transform against its analog response, 5 Hz to 2 kHz", lt_worst, 0.0);
  std::printf("Linkwitz transform: low gain %.4f dB (want %.4f), at 10 kHz %.5f dB, largest difference from the "
              "analog response %.2g dB\n",
              at_1hz, low_gain, at_10k, lt_worst);
  // the transform against a plain version (test/reference_design.cpp), over a grid of drivers and targets: the
  // responses within LT_DB from 5 Hz to 0.45 of the sample rate
  static constexpr double LT_DB = 1e-7;
  double lt_grid_worst = 0.0;
  long lt_compared = 0;
  for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
    for (double f0 = 10.0; f0 < 2000.0; f0 *= 1.7)
      for (double fp = 10.0; fp < 2000.0; fp *= 1.9)
        for (const double q0 : {0.3, 0.5, 0.707, 1.0, 2.0})
          for (const double qp : {0.3, 0.5, 0.707, 1.0, 2.0}) {
            const Biquad ours = design_linkwitz_transform(fs, f0, q0, fp, qp).biquad;
            const Biquad ref = reference::linkwitz_transform(f0, q0, fp, qp, fs);
            lt_compared++;
            for (double f = 5.0; f < 0.45 * fs; f *= 1.1) {
              const double diff = std::fabs(calculate_gain_db(fs, ours, f) - calculate_gain_db(fs, ref, f));
              if (diff > lt_grid_worst)
                lt_grid_worst = diff;
            }
          }
  expect(lt_grid_worst < LT_DB, "Linkwitz transform against the plain version", lt_grid_worst, 0.0);
  std::printf("Linkwitz transform against the plain version: %ld transforms, largest difference %.2g dB (limit %g)\n",
              lt_compared, lt_grid_worst, LT_DB);

  // gain_biquad: the level in dB at every frequency, and polarity
  for (const double g : {-12.0, 0.0, 3.5}) {
    const Biquad up = design_gain_biquad(g).biquad, inverted = design_gain_biquad(g, true).biquad;
    expect(up.b0 == db_to_linear(g) && up.b1 == 0.0 && up.b2 == 0.0 && up.a1 == 0.0 && up.a2 == 0.0, "gain_biquad",
           up.b0, db_to_linear(g));
    expect(inverted.b0 == -up.b0, "gain_biquad inverted", inverted.b0, -up.b0);
    for (const double f : {20.0, 1000.0, 20000.0})
      expect(std::fabs(calculate_gain_db(48000, inverted, f) - g) < 1e-9, "gain_biquad level",
             calculate_gain_db(48000, inverted, f), g);
  }

  // all_pass_frequency_from_delay: the 1st order all pass at that frequency delays low frequencies by about the delay
  // (group delay from the phase slope at 10 Hz, at 96 kHz)
  expect(all_pass_frequency_from_delay(96000.0, 0.0) == 0.0 && all_pass_frequency_from_delay(96000.0, -1.0) == 0.0,
         "no delay gives 0 Hz", all_pass_frequency_from_delay(96000.0, 0.0), 0.0);
  // the delay is 1 / (Fs tan(pi f / Fs)) at DC (any delay); within 1 % of the target for 6 samples or more
  for (const double mm : {5.0, 22.0, 50.0}) {
    const double delay = mm / 343000.0;  // millimetres at the speed of sound
    const double f = all_pass_frequency_from_delay(96000.0, delay);
    const Biquad ap = design_formula_biquad(96000, FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER, f, 0, 0).biquad;
    auto phase = [&](double at) {
      const std::complex<double> z1 = std::polar(1.0, -2.0 * 3.14159265358979323846 * at / 96000);
      return std::arg((ap.b0 + ap.b1 * z1 + ap.b2 * z1 * z1) / (1.0 + ap.a1 * z1 + ap.a2 * z1 * z1));
    };
    const double group_delay = -(phase(10.01) - phase(9.99)) / (2.0 * 3.14159265358979323846 * 0.02);
    const double digital = 1.0 / (96000.0 * std::tan(3.14159265358979323846 * f / 96000.0));
    expect(std::fabs(group_delay / digital - 1.0) < 0.001, "all pass delay against 1 / (Fs tan(pi f / Fs))",
           group_delay, digital);
    if (delay * 96000.0 >= 6.0)
      expect(std::fabs(group_delay / delay - 1.0) < 0.01, "all pass delay within 1 % from 6 samples", group_delay,
             delay);
  }

  // impossible inputs
  expect(std::isnan(calculate_gain_db(48000, FLAT_BIQUAD, 30000)), "frequency above Nyquist gives NaN", 0, 0);
  expect(std::isnan(calculate_gain_db(48000, FLAT_BIQUAD, -1)), "negative frequency gives NaN", 0, 0);
  const PeakResult from_0 = search_peak_gain_db(96000, chain, 0, 1000);
  expect(!from_0.ok && std::isnan(from_0.gain_db) && std::isnan(from_0.frequency), "a sweep from 0 Hz is refused", 0,
         0);
  const PeakResult below_1 = search_peak_gain_db(96000, chain, 0.999, 1000);
  expect(!below_1.ok && std::isnan(below_1.gain_db), "a sweep from below 1 Hz is refused", 0, 0);
  expect(search_peak_gain_db(96000, chain, 1.0, 1000).ok, "a sweep from 1 Hz is searched", 0, 0);
  for (const Biquad &b : {design_linkwitz_transform(96000, 0, 0.7, 50, 0.5).biquad,
                          design_linkwitz_transform(96000, 80, 0, 50, 0.5).biquad,
                          design_linkwitz_transform(96000, 80, 0.7, 60000, 0.5).biquad,
                          design_linkwitz_transform(0, 80, 0.7, 50, 0.5).biquad})
    expect(b.b0 == 1.0 && b.b1 == 0.0 && b.b2 == 0.0 && b.a1 == 0.0 && b.a2 == 0.0,
           "impossible Linkwitz inputs give the flat biquad", b.b0, 1.0);

  // the C functions give the C++ results
  const micro_dsp_biquad c_lt = micro_dsp_design_linkwitz_transform(96000, 80, 0.707, 50, 0.5).biquad;
  expect(c_lt.b0 == lt.b0 && c_lt.b1 == lt.b1 && c_lt.b2 == lt.b2 && c_lt.a1 == lt.a1 && c_lt.a2 == lt.a2,
         "C Linkwitz transform", c_lt.b0, lt.b0);
  const micro_dsp_biquad c_chain[3] = {{chain[0].b0, chain[0].b1, chain[0].b2, chain[0].a1, chain[0].a2},
                                       {chain[1].b0, chain[1].b1, chain[1].b2, chain[1].a1, chain[1].a2},
                                       {chain[2].b0, chain[2].b1, chain[2].b2, chain[2].a1, chain[2].a2}};
  expect(micro_dsp_calculate_gain_db(96000, &c_chain[1], 1, 1000) == calculate_gain_db(96000, chain[1], 1000),
         "C gain of one biquad", micro_dsp_calculate_gain_db(96000, &c_chain[1], 1, 1000),
         calculate_gain_db(96000, chain[1], 1000));
  expect(micro_dsp_calculate_gain_db(96000, c_chain, 3, 300) == calculate_gain_db(96000, chain, 300),
         "C calculate_gain_db", 0, 0);
  for (const bool along : {false, true}) {
    const micro_dsp_peak_result cp = micro_dsp_search_peak_gain_db(96000, c_chain, 3, 20, 20000, along);
    const PeakResult pp = search_peak_gain_db(96000, chain, 20, 20000, along);
    expect(cp.ok == pp.ok && cp.gain_db == pp.gain_db && cp.frequency == pp.frequency,
           along ? "C search_peak_gain_db along" : "C search_peak_gain_db", cp.gain_db, pp.gain_db);
  }
  expect(std::isnan(micro_dsp_calculate_gain_db(96000, nullptr, 1, 1000)), "C gain of a null biquad", 0, 0);
  const micro_dsp_biquad c_gain = micro_dsp_design_gain_biquad(-6.0, true).biquad;
  expect(c_gain.b0 == design_gain_biquad(-6.0, true).biquad.b0 && c_gain.a2 == 0.0, "C gain_biquad", c_gain.b0,
         design_gain_biquad(-6.0, true).biquad.b0);
  for (const double at : {0.0, 2500.0})
    expect(
        micro_dsp_all_pass_frequency_from_delay(96000.0, 1e-4, at) == all_pass_frequency_from_delay(96000.0, 1e-4, at),
        "C all_pass_frequency_from_delay", micro_dsp_all_pass_frequency_from_delay(96000.0, 1e-4, at),
        all_pass_frequency_from_delay(96000.0, 1e-4, at));

  // the level at the set frequency of a 2nd order pass is 20 log10(Q): Butterworth -3.01, Bessel -4.77, LR2 -6.02 dB
  for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
    for (const double f0 : {100.0, 1000.0, 8000.0})
      for (const FilterType f :
           {FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2, FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2,
            FilterType::FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2}) {
        const double want = f == FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_2 ? -3.0103
                            : f == FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2    ? -4.7712
                                                                                : -6.0206;
        const double got = calculate_gain_db(fs, design_biquad(fs, STANDARD_PROFILE, f, f0, {}).biquad, f0);
        expect(std::fabs(got - want) < 1e-3, "2nd order pass level at its frequency", got, want);
      }
  const double tas57xx_bessel = calculate_gain_db(
      48000.0, design_biquad(48000.0, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_BESSEL_LOW_PASS_2, 1000.0, {}).biquad,
      1000.0);
  expect(std::fabs(tas57xx_bessel + 4.7313) < 1e-3, "TAS57xx Bessel level at its frequency", tas57xx_bessel, -4.7313);

  std::printf("response and Linkwitz checks: %s (%d failures)\n", failures == 0 ? "all pass" : "FAILED", failures);
  return failures == 0 ? 0 : 1;
}
