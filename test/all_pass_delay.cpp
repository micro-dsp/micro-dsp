// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// all_pass_frequency_from_delay() (docs/API.md#all_pass_frequency_from_delay): the 1st order all pass at the returned
// frequency has the phase of the true delay at at_frequency (DC when it is 0), and impossible inputs give 0. Prints the
// tables of the same section (96 kHz, 343 m/s).
#include <cmath>
#include <complex>
#include <cstdio>
#include <limits>

#include "formula_design.h"
#include "micro_dsp.h"

using namespace micro_dsp;

static constexpr double PI = 3.14159265358979323846;
static int failures = 0;

static void expect(bool ok, const char *what, double a, double b) {
  if (!ok) {
    failures++;
    std::printf("FAIL %s: %.12g, %.12g\n", what, a, b);
  }
}

// Phase in degrees of the 1st order all pass with its corner at fc, at f
static double phase_deg(double fs, double fc, double f) {
  const Biquad b = design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER, fc, 0, 0).biquad;
  const std::complex<double> z1 = std::polar(1.0, -2.0 * PI * f / fs);
  return std::arg((b.b0 + b.b1 * z1 + b.b2 * z1 * z1) / (1.0 + b.a1 * z1 + b.a2 * z1 * z1)) * 180.0 / PI;
}

int main() {
  constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
  constexpr double INF = std::numeric_limits<double>::infinity();
  long checked = 0;
  for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
    for (const double mm : {3.0, 10.0, 20.0, 36.0, 60.0}) {
      const double t = mm / 343000.0;
      // DC: tan(pi fc / Fs) Fs T = 1
      const double dc = all_pass_frequency_from_delay(fs, t);
      expect(dc > 0.0 && std::fabs(std::tan(PI * dc / fs) * fs * t - 1.0) < 1e-9, "DC match", dc, t);
      expect(dc == all_pass_frequency_from_delay(fs, t, 0.0), "default is DC", dc, 0.0);
      for (double f = 50.0; f < 0.45 * fs; f *= 1.37) {
        const double fc = all_pass_frequency_from_delay(fs, t, f);
        checked++;
        if (f * t >= 0.5) {
          expect(fc == 0.0, "half a period or more refused", f, t);
          continue;
        }
        expect(fc > 0.0 && fc < 0.5 * fs, "corner in range", fc, f);
        // the phase equals the delay's phase at f (and is -2 pi f T, within 1e-6 degrees)
        expect(std::fabs(phase_deg(fs, fc, f) + 360.0 * f * t) < 1e-6, "phase at f", phase_deg(fs, fc, f),
               -360.0 * f * t);
      }
    }
  // the docs example: 48 kHz, 20 mm, 2.5 kHz gives 4,938 Hz, where fx / tan(pi fx T) gives 5,072 Hz
  const double example = all_pass_frequency_from_delay(48000.0, 0.02 / 343.0, 2500.0);
  expect(std::fabs(example - 4938.2) < 0.1 && std::fabs(2500.0 / std::tan(PI * 2500.0 * 0.02 / 343.0) - 5071.9) < 0.1,
         "docs example at 48 kHz", example, 4938.2);
  // impossible inputs
  for (const double bad : {0.0, -1.0, NaN, INF, -INF}) {
    expect(all_pass_frequency_from_delay(96000.0, bad) == 0.0, "delay refused", bad, 0);
    expect(all_pass_frequency_from_delay(bad, 0.0001) == 0.0, "sample rate refused", bad, 0);
    expect(all_pass_frequency_from_delay(96000.0, 0.0001, bad) == 0.0 || bad == 0.0, "frequency refused", bad, 0);
  }
  expect(all_pass_frequency_from_delay(96000.0, 0.0001, 48000.0) == 0.0, "Nyquist refused", 0, 0);
  expect(all_pass_frequency_from_delay(96000.0, 0.0001, 5000.0) == 0.0, "half a period refused", 0, 0);

  // tables: delay kept (phase delay / true delay, %) at 10 Hz, 1 kHz, 2.5 kHz with the corner 1 / (pi T)
  std::printf("delay kept, corner 1 / (pi T), 96 kHz: mm, samples, 10 Hz, 1 kHz, 2.5 kHz\n");
  for (const double mm : {21.0, 36.0, 107.0}) {
    const double t = mm / 343000.0, fc = 1.0 / (PI * t);
    std::printf("%5.0f mm %5.1f", mm, t * 96000.0);
    for (const double f : {10.0, 1000.0, 2500.0})
      std::printf(" %6.1f %%", -phase_deg(96000.0, fc, f) / (360.0 * f * t) * 100.0);
    std::printf("\n");
  }
  std::printf("phase at 2.5 kHz in degrees: mm, true, corner 1 / (pi T), phase matched, corner Hz\n");
  for (const double mm : {20.0, 40.0, 60.0}) {
    const double t = mm / 343000.0, fc = all_pass_frequency_from_delay(96000.0, t, 2500.0);
    std::printf("%5.0f mm %7.1f %7.1f %7.1f %8.0f\n", mm, -360.0 * 2500.0 * t,
                phase_deg(96000.0, 1.0 / (PI * t), 2500.0), phase_deg(96000.0, fc, 2500.0), fc);
  }
  std::printf("all pass delay: checked %ld, failures %d\n", checked, failures);
  return failures == 0 ? 0 : 1;
}
