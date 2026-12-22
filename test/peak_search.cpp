// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// search_peak_gain_db(): the single precision sweep (chains of up to 16 biquads) against
//  - a peak search in double precision throughout that shares no code with the library (test/double_peak_search.h;
//    tolerance 3e-5 dB: the sweep may choose another point near a flat top, and the ESP32 does single precision
//    arithmetic of its own),
//  - the same chain made longer than 16 biquads that are not flat, which it refuses (ok false, NaN, and
//    peak_search_fits() false), and padded with flat biquads to 40, which changes nothing,
//  - a dense scan of 4096 steps per octave (the peak is never below it by more than 0.01 dB),
//  - the gain at the frequency it reports, which is the gain it reports,
// and the same four with along (the highest level along the chain: at its input, 0 dB, or after any biquad; a refused
// search gives NaN for the frequency as well), and along on a chain too large for single precision (swept in double),
// over random driver chains, chains of one or two sharp bands (Q up to 50, up to 24 dB, from 20 Hz) and chains of ten
// narrow boosts (Q 5 to 20, +3 to +9 dB, at 44.1 and 48 kHz).
// Limit, found while writing this: Q 100 bands, or bands below 20 Hz, can be narrower than a sweep step and make no
// local maximum of the sweep; the double precision sweep misses those as well (up to 1.3 dB at 27 Hz, Q 100), and two
// such bands side by side can be refined to different tops by the two precisions. See
// docs/FILTERS.md#peak-search.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "double_peak_search.h"
#include "formula_design.h"
#include "micro_dsp.h"

using namespace micro_dsp;

static constexpr double TWO_PI = 6.283185307179586476925;
// SAME_DB: measured up to 2.2e-5 dB over 45,000 chains (narrow tops near Nyquist, where both refinements stop short)
static constexpr double SAME_DB = 3e-5, DENSE_DB = 0.01;

static double dense_peak_db(const std::vector<Biquad> &b, double fs) {
  const double stop = std::min(20000.0, 0.5 * fs), step = std::exp(0.69314718055994530942 / 4096.0);
  double best = -1e300;
  for (double f = 5.0; f < stop; f *= step)
    best = std::max(best, calculate_gain_db(fs, b, f));
  return std::max(best, calculate_gain_db(fs, b, stop));
}

// the level along the chain at f in dB: the highest of the input (0 dB) and the level after each biquad
static double level_db_at(const std::vector<Biquad> &b, double fs, double f) {
  double sum = 0.0, top = 0.0;
  for (const Biquad &biquad : b) {
    sum += calculate_gain_db(fs, biquad, f);
    top = std::max(top, sum);
  }
  return top;
}

static double dense_level_db(const std::vector<Biquad> &b, double fs) {
  const double stop = std::min(20000.0, 0.5 * fs), step = std::exp(0.69314718055994530942 / 4096.0);
  double best = -1e300;
  for (double f = 5.0; f < stop; f *= step)
    best = std::max(best, level_db_at(b, fs, f));
  return std::max(best, level_db_at(b, fs, stop));
}

int main() {
  std::mt19937_64 rng(2026);
  auto uni = [&](double a, double c) { return std::uniform_real_distribution<double>(a, c)(rng); };
  auto logu = [&](double a, double c) { return std::exp(uni(std::log(a), std::log(c))); };
  long n = 0, bad_same = 0, bad_long = 0, bad_flat = 0, bad_dense = 0, longer_ok = 0;
  double worst_same = 0.0, worst_dense = -1e300;
  long level_bad_same = 0, level_bad_flat = 0, level_bad_dense = 0, level_at_ok = 0;
  double level_worst_same = 0.0, level_worst_dense = -1e300;
  for (int sharp = 0; sharp < 3; sharp++)
    for (int k = 0; k < 1500; k++) {
      static constexpr double RATES[] = {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0};
      const double fs = RATES[k % 6], top = std::fmin(20000.0, 0.49 * fs);  // bands below Nyquist
      std::vector<Biquad> b;
      if (sharp == 2) {  // ten narrow boosts: side by side, the sweep alone misses some
        for (int j = 0; j < 10; j++)
          b.push_back(
              design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_PEAKING, logu(20, top), uni(3, 9), uni(5, 20))
                  .biquad);
      } else if (sharp) {
        const double f0 = logu(20, std::fmin(18000.0, top));
        b.push_back(
            design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_EQUALIZER, f0, uni(-24, 24), logu(0.3, 50)).biquad);
        if (k % 3 == 0)
          b.push_back(design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_EQUALIZER,
                                            std::fmin(f0 * uni(0.8, 1.25), top), uni(-24, 24), logu(0.3, 50))
                          .biquad);
      } else {
        const double fx = logu(200, 5000);
        const FilterFormula xt =
            (k % 2) ? FilterFormula::FILTER_FORMULA_HIGH_PASS : FilterFormula::FILTER_FORMULA_LOW_PASS;
        b.push_back(design_formula_biquad(fs, xt, fx, 0.0, 0.7071067811865476).biquad);
        b.push_back(design_formula_biquad(fs, xt, fx, 0.0, 0.7071067811865476).biquad);
        if (uni(0, 1) < 0.5)
          b.push_back(design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_LOW_SHELF, logu(60, 400), uni(-8, 8), 0.7)
                          .biquad);
        if (uni(0, 1) < 0.5)
          b.push_back(
              design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_HIGH_SHELF, logu(2000, 12000), uni(-8, 8), 0.7)
                  .biquad);
        const int bands = static_cast<int>(uni(2, 9));
        for (int j = 0; j < bands; j++)
          b.push_back(design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_EQUALIZER,
                                            logu(30, std::fmin(16000.0, top)), uni(-12, 15),
                                            logu(0.4, k % 10 == 0 ? 20.0 : 8.0))
                          .biquad);
        b.push_back(design_gain_biquad(uni(-12, 0)).biquad);
      }
      const PeakResult found = search_peak_gain_db(fs, b, 5.0, 20000.0);
      const peak_reference::Peak reference =
          peak_reference::double_peak_search(b.data(), b.size(), fs, 5.0, 20000.0, 24);
      std::vector<Biquad> longer = b;  // 17 or more biquads that are not flat: refused
      const Biquad boost = design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_EQUALIZER, 1000.0, 6.0, 1.0).biquad;
      while (longer.size() < 17)
        longer.push_back(boost);
      const PeakResult refused = search_peak_gain_db(fs, longer, 5.0, 20000.0);
      const PeakResult refused_level = search_peak_gain_db(fs, longer, 5.0, 20000.0, true);
      if (refused.ok || !std::isnan(refused.gain_db) || !std::isnan(refused.frequency) || peak_search_fits(longer) ||
          !peak_search_fits(b) || refused_level.ok || !std::isnan(refused_level.gain_db) ||
          !std::isnan(refused_level.frequency))
        bad_long++;
      // flat biquads are left out of the search: putting them in changes nothing, not even the last bit
      std::vector<Biquad> with_flats;
      for (size_t j = 0; j < b.size(); j++) {
        if (j % 2 == 0)
          with_flats.push_back(Biquad{1.0, 0.0, 0.0, 0.0, 0.0});
        with_flats.push_back(b[j]);
        if (j % 3 == 0)
          with_flats.push_back(design_formula_biquad(fs, FilterFormula::FILTER_FORMULA_EQUALIZER, 1000.0, 0.0, 1.4)
                                   .biquad);  // 0 dB: b equals a
      }
      while (with_flats.size() < 40)  // more than 16 in all: flat ones do not count toward the limit
        with_flats.push_back(Biquad{1.0, 0.0, 0.0, 0.0, 0.0});
      const PeakResult flats_in = search_peak_gain_db(fs, with_flats, 5.0, 20000.0);
      if (!peak_search_fits(with_flats) || flats_in.gain_db != found.gain_db || flats_in.frequency != found.frequency)
        bad_flat++;
      const double dense = dense_peak_db(b, fs);
      n++;
      const double same = std::fabs(found.gain_db - reference.gain_db);
      worst_same = std::max(worst_same, same);
      if (!(same <= SAME_DB))
        bad_same++;
      worst_dense = std::max(worst_dense, dense - found.gain_db);
      if (!(dense - found.gain_db <= DENSE_DB))
        bad_dense++;
      // the gain at the frequency it reports is the gain it reports
      if (std::fabs(calculate_gain_db(fs, b, found.frequency) - found.gain_db) <= 1e-6)
        longer_ok++;
      // along the chain: the same checks on the level along it
      const PeakResult level = search_peak_gain_db(fs, b, 5.0, 20000.0, true);
      const peak_reference::Peak level_reference =
          peak_reference::double_peak_search(b.data(), b.size(), fs, 5.0, 20000.0, 24, true);
      const double level_same = std::fabs(level.gain_db - level_reference.gain_db);
      level_worst_same = std::max(level_worst_same, level_same);
      if (!(level_same <= SAME_DB))
        level_bad_same++;
      const PeakResult level_flats_in = search_peak_gain_db(fs, with_flats, 5.0, 20000.0, true);
      if (level_flats_in.gain_db != level.gain_db || level_flats_in.frequency != level.frequency)
        level_bad_flat++;
      const double level_dense = dense_level_db(b, fs);
      level_worst_dense = std::max(level_worst_dense, level_dense - level.gain_db);
      if (!(level_dense - level.gain_db <= DENSE_DB))
        level_bad_dense++;
      if (std::fabs(level_db_at(b, fs, level.frequency) - level.gain_db) <= 1e-6)
        level_at_ok++;
    }
  // along on a chain whose terms do not fit single precision (a gain of 1e21 after three of 1e-7, each above the
  // reference's 1e-20 floor of |H|^2): the sweep runs in double precision; the highest level is the band's 6 dB at
  // 1 kHz
  {
    const Biquad small{1e-7, 0.0, 0.0, 0.0, 0.0};
    const std::vector<Biquad> b = {
        design_formula_biquad(48000.0, FilterFormula::FILTER_FORMULA_EQUALIZER, 1000.0, 6.0, 2.0).biquad, small, small,
        small, Biquad{1e21, 0.0, 0.0, 0.0, 0.0}};
    const PeakResult level = search_peak_gain_db(48000.0, b, 5.0, 20000.0, true);
    const peak_reference::Peak reference =
        peak_reference::double_peak_search(b.data(), b.size(), 48000.0, 5.0, 20000.0, 24, true);
    const double level_same = std::fabs(level.gain_db - reference.gain_db);
    level_worst_same = std::max(level_worst_same, level_same);
    if (!level.ok || !(level_same <= SAME_DB))
      level_bad_same++;
  }
  std::printf(
      "search_peak_gain_db, %ld chains: largest difference from the double precision reference %.2g dB (limit %g), "
      "largest shortfall from the dense scan %.2g dB (limit %g)\n",
      n, worst_same, SAME_DB, worst_dense, DENSE_DB);
  std::printf(
      "search_peak_gain_db along, %ld chains: largest difference from the double precision reference %.2g dB (limit "
      "%g), largest shortfall from the dense scan %.2g dB (limit %g); %ld over the reference limit, %ld changed by flat "
      "biquads, %ld over the dense limit, %ld frequencies not at their level\n",
      n, level_worst_same, SAME_DB, level_worst_dense, DENSE_DB, level_bad_same, level_bad_flat, level_bad_dense,
      n - level_at_ok);
  const bool ok = bad_same == 0 && bad_long == 0 && bad_flat == 0 && bad_dense == 0 && longer_ok == n &&
                  level_bad_same == 0 && level_bad_flat == 0 && level_bad_dense == 0 && level_at_ok == n;
  std::printf("peak search: %s (%ld over the reference limit, %ld longer chains not refused, %ld changed by flat "
              "biquads, %ld over the dense limit, %ld "
              "frequencies not at their gain)\n",
              ok ? "all pass" : "FAILED", bad_same, bad_long, bad_flat, bad_dense, n - longer_ok);
  return ok ? 0 : 1;
}
