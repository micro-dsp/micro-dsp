// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// PEAKING_ANALOG_MATCHED (docs/FILTERS.md#peaking-matched-to-its-analog-response) against the RBJ analog peak it follows
// H(s) = (s^2 + s A / Q + 1) / (s^2 + s / (A Q) + 1), A = 10^(dB / 40): the gain at the centre and 0 dB at DC, the
// analog gain at Nyquist, a boost and the cut of the same dB cancelling, a stable filter, and a response never further
// from the analog one than the RBJ peak's at the same Q. Prints the table of FILTERS.md (the largest difference from
// the analog response, 20 Hz to Nyquist, at 48 kHz).
#include <cmath>
#include <cstdio>

#include "formula_design.h"
#include "micro_dsp.h"

using namespace micro_dsp;

static constexpr double TOLERANCE_DB = 1e-8;

static double analog_db(double gain_db, double q, double f0, double f) {
  const double a2 = std::pow(10.0, gain_db / 20.0);  // A^2
  const double x = (f / f0) * (f / f0);
  const double num = (1.0 - x) * (1.0 - x) + x * a2 / (q * q), den = (1.0 - x) * (1.0 - x) + x / (a2 * q * q);
  return 10.0 * std::log10(num / den);
}

// The largest difference in dB from the analog response, 20 Hz to Nyquist
static double largest_difference(const Biquad &b, double fs, double gain_db, double q, double f0) {
  double worst = 0.0;
  for (double f = 20.0; f < 0.4999 * fs; f *= 1.03)
    worst = std::fmax(worst, std::fabs(calculate_gain_db(fs, b, f) - analog_db(gain_db, q, f0, f)));
  return worst;
}

static Biquad design(FilterFormula type, double fs, double f0, double g, double q) {
  return design_formula_biquad(fs, type, f0, g, q).biquad;
}

int main() {
  int failures = 0;
  long settings = 0, closer = 0;
  const FilterFormula matched = FilterFormula::FILTER_FORMULA_PEAKING_ANALOG_MATCHED;
  for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
    for (const double fraction : {0.002, 0.01, 0.05, 0.1, 0.2, 0.3, 0.4, 0.45})
      for (const double g : {-24.0, -12.0, -6.0, -1.0, 1.0, 6.0, 12.0, 24.0})
        for (const double q : {0.3, 0.5, 1.0, 1.414, 4.0, 10.0}) {
          const double f0 = fraction * fs;
          const DesignResult r = design_formula_biquad(fs, matched, f0, g, q);
          const DesignResult cut = design_formula_biquad(fs, matched, f0, -g, q);
          if (!r.ok || !cut.ok) {
            failures++;
            std::printf("FAIL: refused %g Hz, %g dB, Q %g, %g Hz sample rate\n", f0, g, q, fs);
            continue;
          }
          settings++;
          const Biquad &b = r.biquad;
          const double nyquist = calculate_gain_db(fs, b, 0.5 * fs * (1.0 - 1e-9));
          const bool stable = std::fabs(b.a2) < 1.0 && std::fabs(b.a1) < 1.0 + b.a2;
          double sum = 0.0;  // the boost and the cut together: flat
          for (double f = 20.0; f < 0.4999 * fs; f *= 1.1)
            sum = std::fmax(sum, std::fabs(calculate_gain_db(fs, b, f) + calculate_gain_db(fs, cut.biquad, f)));
          const double rbj = largest_difference(design(FilterFormula::FILTER_FORMULA_PEAKING, fs, f0, g, q), fs, g, q, f0);
          const double ours = largest_difference(b, fs, g, q, f0);
          if (ours <= rbj + TOLERANCE_DB)
            closer++;
          const bool ok = stable && std::fabs(calculate_gain_db(fs, b, f0) - g) < TOLERANCE_DB &&
                          std::fabs(calculate_gain_db(fs, b, 1e-6)) < TOLERANCE_DB && sum < TOLERANCE_DB &&
                          std::fabs(nyquist - analog_db(g, q, f0, 0.5 * fs * (1.0 - 1e-9))) < 1e-6;
          if (!ok) {
            failures++;
            std::printf("FAIL: %g Hz, %g dB, Q %g, %g Hz sample rate: stable %d, boost and cut differ by %g dB\n", f0, g,
                        q, fs, stable, sum);
          }
        }
  if (closer != settings) {
    failures++;
    std::printf("FAIL: the matched peak was further from the analog response than RBJ's in %ld of %ld settings\n",
                settings - closer, settings);
  }
  std::printf("0 dB is flat: %s\n", design(matched, 48000, 1000, 0.0, 1.0).b0 == 1.0 ? "yes" : "NO");
  if (design(matched, 48000, 1000, 0.0, 1.0).b0 != 1.0)
    failures++;

  std::printf("largest difference in dB from the analog response (20 Hz to Nyquist), 48 kHz, Q 1.414\n\n");
  std::printf("| Centre | +6 dB RBJ | +6 dB matched | +12 dB RBJ | +12 dB matched |\n|---|---|---|---|---|\n");
  for (const double f0 : {2000.0, 4000.0, 8000.0, 12000.0, 16000.0}) {
    std::printf("| %.0f Hz |", f0);
    for (const double g : {6.0, 12.0})
      for (const FilterFormula type : {FilterFormula::FILTER_FORMULA_PEAKING, matched})
        std::printf(" %.2f |", largest_difference(design(type, 48000, f0, g, 1.414), 48000, g, 1.414, f0));
    std::printf("\n");
  }
  std::printf("\nanalog match: %d failures (%ld settings, never further from the analog response than RBJ)\n", failures,
              settings);
  return failures == 0 ? 0 : 1;
}
