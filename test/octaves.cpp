// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// q_from_octaves() follows the RBJ cookbook's relation, so the -3 dB edges of the band pass made with it are the asked
// octaves apart for a narrow band and move away from that for a wide one near Nyquist (docs/FILTERS.md#q-from-octaves).
// This prints the measured width (the table of FILTERS.md, at 48 kHz) and fails when a band of up to 1 octave centred
// at or below 1 kHz is more than 0.5 % off its octaves, at 44.1, 48 and 96 kHz.
#include <cmath>
#include <cstdio>

#include "formula_design.h"
#include "micro_dsp.h"

using namespace micro_dsp;

static constexpr double EDGE_DB = 3.0103;  // 10 log10(2): the band pass's -3 dB points
static constexpr double NARROW_TOLERANCE = 0.005;

// The -3 dB width in octaves of the band pass at f0, found by bisection on each side of the peak; -1 when an edge is
// not below Nyquist
static double width_in_octaves(const Biquad &b, double fs, double f0) {
  const double peak = calculate_gain_db(fs, b, f0);
  const double top = 0.4999 * fs;
  if (calculate_gain_db(fs, b, top) > peak - EDGE_DB)
    return -1.0;
  double edges[2];
  for (int side = 0; side < 2; side++) {
    double low = side == 0 ? 1.0 : f0, high = side == 0 ? f0 : top;
    for (int i = 0; i < 100; i++) {
      const double middle = 0.5 * (low + high);
      const bool outside = calculate_gain_db(fs, b, middle) < peak - EDGE_DB;
      // below the peak the edge is where the response comes up to -3 dB, above it where it goes down to it
      if (side == 0 ? outside : !outside)
        low = middle;
      else
        high = middle;
    }
    edges[side] = 0.5 * (low + high);
  }
  return std::log2(edges[1] / edges[0]);
}

static double measured(double octaves, double fs, double centre) {
  const double q = q_from_octaves(fs, octaves, centre);
  const DesignResult d = design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ, centre, 0.0, q, 0.0);
  return q > 0.0 && d.ok ? width_in_octaves(d.biquad, fs, centre) : -1.0;
}

int main() {
  int failures = 0;
  const double asked[] = {0.33, 1.0, 2.0, 3.0};
  std::printf("-3 dB width in octaves of BAND_PASS_RBJ made with q_from_octaves(), 48 kHz\n\n");
  std::printf("| Centre | 0.33 octave | 1 octave | 2 octaves | 3 octaves |\n|---|---|---|---|---|\n");
  for (const double centre : {100.0, 1000.0, 4000.0, 8000.0, 12000.0, 16000.0}) {
    std::printf("| %.0f Hz |", centre);
    for (const double octaves : asked) {
      const double width = measured(octaves, 48000.0, centre);
      if (width < 0.0)
        std::printf(" n/a |");
      else
        std::printf(" %.3f |", width);
    }
    std::printf("\n");
  }
  for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
    for (const double centre : {50.0, 100.0, 250.0, 500.0, 1000.0})
      for (const double octaves : {0.1, 0.33, 0.5, 1.0}) {
        const double width = measured(octaves, fs, centre);
        if (!(std::fabs(width - octaves) <= NARROW_TOLERANCE * octaves)) {
          failures++;
          std::printf("FAIL: %g octaves at %g Hz, %g Hz sample rate: measured %g\n", octaves, centre, fs, width);
        }
      }
  std::printf("\noctaves: %d failures (narrow bands within %g %%)\n", failures, 100.0 * NARROW_TOLERANCE);
  return failures == 0 ? 0 : 1;
}
