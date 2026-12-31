// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Edge inputs:
// - a peak search from below 1 Hz returns at once with ok false (it must not hang, even from about 5e-323 Hz)
// - infinite and "not a number" inputs to every helper give 0
// - absurd gains, Q and ripple give ok false and the flat biquad, never a coefficient that is not finite
// - a gain biquad of a nonsense gain keeps its polarity, with ok false
// - a buffer shorter than the format's biquad is refused and left untouched
// - random bit patterns through pack_biquad: what is written is the format's size, a failure writes nothing
// - a DAC profile choice out of range is refused
// - a coefficient that is not finite gives NaN from calculate_gain_db, and the peak search refuses it and an unstable
//   biquad
// - the peak search takes 16 biquads that are not flat and refuses 17 (peak_search_fits() says the same); flat ones
//   do not count
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>
#include <random>

#include "design_internal.h"
#include "formula_design.h"
#include "micro_dsp.h"
#include "micro_dsp_formats.h"

using namespace micro_dsp;
using micro_dsp::internal::q_from_bandwidth_hz;
using micro_dsp::internal::q_from_prewarped_bandwidth;

static int failures = 0;
static long checks = 0;

static void expect(bool ok, const char *what) {
  checks++;
  if (!ok) {
    failures++;
    if (failures <= 20)
      std::printf("FAIL: %s\n", what);
  }
}

static bool flat(const Biquad &b) { return b.b0 == 1.0 && b.b1 == 0.0 && b.b2 == 0.0 && b.a1 == 0.0 && b.a2 == 0.0; }
static bool finite_biquad(const Biquad &b) {
  return std::isfinite(b.b0) && std::isfinite(b.b1) && std::isfinite(b.b2) && std::isfinite(b.a1) &&
         std::isfinite(b.a2);
}

// a result is either ok with five finite coefficients, or not ok with the flat biquad
static bool sound(const DesignResult &r) { return r.ok ? finite_biquad(r.biquad) : flat(r.biquad); }

int main() {
  constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
  constexpr double INF = std::numeric_limits<double>::infinity();
  const double specials[] = {NaN, INF, -INF, 0.0, -0.0, -1.0, 5e-324, 1e-300, 1e300, -1e300};

  // the peak search below 1 Hz: refused at once
  const Biquad eq = design_formula_biquad(48000.0, FilterFormula::FILTER_FORMULA_EQUALIZER, 1000.0, 6.0, 1.0).biquad;
  const auto start = std::chrono::steady_clock::now();
  for (const double f : {5e-323, 1e-300, 1e-9, 0.5, 0.999999, 0.0, -1.0, NaN}) {
    const PeakResult p = search_peak_gain_db(48000.0, eq, f, 20000.0);
    expect(!p.ok && std::isnan(p.gain_db) && std::isnan(p.frequency), "search_peak_gain_db below 1 Hz refused");
  }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  expect(seconds < 0.1, "the refused searches return at once");
  expect(search_peak_gain_db(48000.0, eq, 1.0, 20000.0).ok, "search_peak_gain_db from 1 Hz");
  for (const double fs : {NaN, INF, 0.0, -48000.0})
    expect(!search_peak_gain_db(fs, eq, 20.0, 20000.0).ok, "search_peak_gain_db with an impossible sample rate");

  // the helpers: 0 for infinite or "not a number" inputs, and for results that are not finite or not above 0
  for (const double x : specials) {
    expect(q_from_octaves(48000.0, x, 1000.0) == 0.0 || (x > 0.0 && std::isfinite(x)), "q_from_octaves(octaves)");
    expect(q_from_octaves(x, 1.0, 1000.0) == 0.0 || (x > 2000.0 && std::isfinite(x)), "q_from_octaves(sample_rate)");
    expect(q_from_octaves(48000.0, 1.0, x) == 0.0 || (x > 0.0 && x < 24000.0), "q_from_octaves(frequency)");
    expect(bandwidth_hz_from_octaves(1.0, x) == 0.0 || (x > 0.0 && std::isfinite(x)),
           "bandwidth_hz_from_octaves(frequency)");
    expect(bandwidth_hz_from_octaves(x, 1000.0) == 0.0 || (x > 0.0 && x < 2000.0),
           "bandwidth_hz_from_octaves(octaves)");
    expect(q_from_prewarped_bandwidth(x, 48000.0, 1000.0) == 0.0 || (x > 0.0 && x < 24000.0),
           "q_from_prewarped_bandwidth(bandwidth)");
    expect(q_from_prewarped_bandwidth(100.0, x, 1000.0) == 0.0 || (x > 2000.0 && std::isfinite(x)),
           "q_from_prewarped_bandwidth(sample_rate)");
    expect(q_from_prewarped_bandwidth(100.0, 48000.0, x) == 0.0 || (x > 0.0 && x < 24000.0),
           "q_from_prewarped_bandwidth(frequency)");
    expect(q_from_bandwidth_hz(48000.0, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, x, 1000.0) == 0.0 || (x > 0.0 && std::isfinite(x)),
           "q_from_bandwidth_hz(bandwidth)");
    expect(q_from_bandwidth_hz(x, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, 100.0, 1000.0) == 0.0 || (x > 2000.0 && std::isfinite(x)),
           "q_from_bandwidth_hz(sample_rate)");
    expect(q_from_bandwidth_hz(48000.0, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, 100.0, x) == 0.0 || (x > 0.0 && x < 24000.0),
           "q_from_bandwidth_hz(frequency)");
    for (const double y : {0.0, 1000.0, x}) {
      const double ap = all_pass_frequency_from_delay(48000.0, x, y);
      const double aq = all_pass_frequency_from_delay(x, 0.001, y);
      expect(ap == 0.0 || (ap > 0.0 && ap < 24000.0), "all_pass_frequency_from_delay(delay)");
      expect(aq == 0.0 || (aq > 0.0 && std::isfinite(aq)), "all_pass_frequency_from_delay(sample_rate)");
    }
    for (const double y : specials) {
      for (const double h : {q_from_octaves(y, x, 1000.0), q_from_octaves(x, 1.0, y), bandwidth_hz_from_octaves(y, x),
                             q_from_prewarped_bandwidth(x, y, 1000.0), q_from_prewarped_bandwidth(100.0, x, y),
                             q_from_bandwidth_hz(y, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, x, 1000.0), q_from_bandwidth_hz(x, BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW, 100.0, y)})
        expect(h == 0.0 || (h > 0.0 && std::isfinite(h)), "a helper's result is finite and above 0, or 0");
    }
  }

  // absurd designs: every formula and DAC filter with absurd gains, Q and ripple
  const double gains[] = {NaN, INF, -INF, 3000.0, -3000.0, 1e300, 400.0, -400.0, 0.0, 6.0};
  const double qs[] = {NaN, INF, 0.0, -1.0, 5e-324, 1e-300, 1e300, 1e-6, 1e6, 0.7};
  const double ripples[] = {NaN, INF, 0.0, 1e-15, 1e-30, 1e300, -0.5, 0.5, 100.0};
  const double frequencies[] = {NaN, INF, 0.0, 5e-324, 1e-6, 1.0, 1000.0, 23999.0, 24000.0, 1e9};
  long designs = 0, refused = 0;
  for (int t = 0; t <= static_cast<int>(FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ) + 2; t++)
    for (const double f : frequencies)
      for (const double g : gains)
        for (const double q : qs)
          for (const double r : ripples) {
            const DesignResult d = design_formula_biquad(48000.0, static_cast<FilterFormula>(t), f, g, q, r);
            designs++;
            refused += d.ok ? 0 : 1;
            expect(sound(d), "a design is ok and finite, or refused and flat");
          }
  for (const DacProfile *p : {&STANDARD_PROFILE, &TI_TAS58XX_PROFILE, &TI_TAS57XX_PROFILE, &TI_AIC3XXX_PROFILE})
    for (int t = 0; t <= static_cast<int>(FilterType::FILTER_TYPE_ALL_PASS_2) + 2; t++)
      for (const double g : gains)
        for (const double q : qs) {
          expect(sound(design_biquad(48000.0, *p, static_cast<FilterType>(t), 1000.0, {.gain_db = g, .q = q})),
                 "a design by Q is ok and finite, or refused and flat");
          expect(sound(design_biquad(48000.0, *p, static_cast<FilterType>(t), 1000.0, {.gain_db = g, .bandwidth_hz = q})),
                 "a design by bandwidth is ok and finite, or refused and flat");
        }
  expect(design_formula_biquad(48000.0, FilterFormula::FILTER_FORMULA_ALL_PASS, 1000.0, 0.0, 1.0).ok,
         "the flat filter asked for");
  expect(!design_biquad(48000.0, STANDARD_PROFILE, static_cast<FilterType>(200), 1000.0, {.gain_db = 6.0, .q = 1.0}).ok,
         "a filter type out of range");
  for (const double a : specials)
    for (const double b : specials)
      expect(sound(design_linkwitz_transform(48000.0, a, 0.7, b, 0.5)) &&
                 sound(design_linkwitz_transform(48000.0, 80.0, a, 50.0, b)) &&
                 sound(design_linkwitz_transform(a, 80.0, 0.7, 50.0, 0.5)),
             "a Linkwitz transform is ok and finite, or refused and flat");

  // a nonsense gain keeps its polarity
  for (const double g : {NaN, INF, 1e300, 7000.0}) {  // 7000 dB: 10^350, beyond a double
    const DesignResult up = design_gain_biquad(g, false), down = design_gain_biquad(g, true);
    expect(!up.ok && up.biquad.b0 == 1.0 && !down.ok && down.biquad.b0 == -1.0, "a nonsense gain keeps its polarity");
  }
  expect(design_gain_biquad(-INF, false).ok && design_gain_biquad(-INF, false).biquad.b0 == 0.0,
         "minus infinity dB is a gain of 0");
  expect(design_gain_biquad(6.0, true).ok && design_gain_biquad(6.0, true).biquad.b0 < -1.99, "6 dB inverted");

  // a profile choice out of range is refused, each field in turn (a C caller's own profile can hold any value)
  for (int field = 0; field < 5; field++) {
    DacProfile bad = TI_TAS58XX_PROFILE;
    switch (field) {
      case 0:
        bad.equalizer_by_q = static_cast<EqualizerFormula>(7);
        break;
      case 1:
        bad.equalizer_by_bandwidth = static_cast<EqualizerFormula>(3);
        break;
      case 2:
        bad.bandwidth_to_q = static_cast<BandwidthToQ>(2);
        break;
      case 3:
        bad.band_formula = static_cast<BandFormula>(2);
        break;
      default:
        bad.shelf_rule = static_cast<ShelfRule>(3);
        break;
    }
    const DesignResult d =
        design_biquad(48000.0, bad, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0, {.gain_db = 6.0, .q = 1.0});
    expect(!d.ok && flat(d.biquad), "a profile choice out of range is refused");
  }

  // the response: a coefficient that is not finite gives NaN (not the -200 dB floor), and the peak search refuses it
  // and an unstable biquad; the floor is the chain's, so two notches stop at it as one does
  for (const double x : {NaN, INF, -INF})
    for (int c = 0; c < 5; c++) {
      double v[5] = {1.0, 0.0, 0.0, 0.0, 0.0};
      v[c] = x;
      const Biquad b{v[0], v[1], v[2], v[3], v[4]};
      const Biquad chain[2] = {eq, b};
      expect(std::isnan(calculate_gain_db(48000.0, chain, 1000.0)),
             "calculate_gain_db of a coefficient not finite is NaN");
      const PeakResult p = search_peak_gain_db(48000.0, chain, 20.0, 20000.0);
      expect(!p.ok && std::isnan(p.gain_db) && std::isnan(p.frequency), "search_peak_gain_db refuses a coefficient");
    }
  for (const Biquad &b :
       {Biquad{1.0, 0.0, 0.0, 0.0, 1.5}, Biquad{1.0, 0.0, 0.0, 0.0, 1.0}, Biquad{1.0, 0.0, 0.0, 0.0, -1.0},
        Biquad{1.0, 0.0, 0.0, 1.5, 0.4}, Biquad{1.0, 0.0, 0.0, -1.0, 0.0}}) {
    const PeakResult p = search_peak_gain_db(48000.0, b, 20.0, 20000.0);
    expect(!p.ok && std::isnan(p.gain_db), "search_peak_gain_db refuses an unstable biquad");
  }
  // 16 biquads that are not flat are searched, 17 refused; flat ones (and an empty list) do not count
  {
    const Biquad boost =
        design_formula_biquad(48000.0, FilterFormula::FILTER_FORMULA_EQUALIZER, 1000.0, 1.0, 1.0).biquad;
    std::vector<Biquad> list(16, boost);
    expect(peak_search_fits(list) && search_peak_gain_db(48000.0, list, 20.0, 20000.0).ok, "16 biquads searched");
    list.insert(list.end(), 30, FLAT_BIQUAD);
    expect(peak_search_fits(list) && search_peak_gain_db(48000.0, list, 20.0, 20000.0).ok,
           "16 biquads and 30 flat searched");
    list.push_back(boost);
    const PeakResult p = search_peak_gain_db(48000.0, list, 20.0, 20000.0);
    expect(!peak_search_fits(list) && !p.ok && std::isnan(p.gain_db) && std::isnan(p.frequency), "17 biquads refused");
    expect(peak_search_fits(std::span<const Biquad>()), "an empty list fits");
  }
  const Biquad notch = design_formula_biquad(48000.0, FilterFormula::FILTER_FORMULA_NOTCH, 1000.0, 0.0, 5.0).biquad;
  const Biquad two_notches[2] = {notch, notch};
  expect(
      calculate_gain_db(48000.0, notch, 1000.0) >= -200.0 && calculate_gain_db(48000.0, two_notches, 1000.0) >= -200.0,
      "the -200 dB floor is the chain's");
  // random stable biquads: a search that is ok gives a finite gain
  std::mt19937_64 response_rng(70);
  std::uniform_real_distribution<double> coefficient(-2.0, 2.0);
  for (int trial = 0; trial < 2000; trial++) {
    const Biquad b{coefficient(response_rng), coefficient(response_rng), coefficient(response_rng),
                   coefficient(response_rng), coefficient(response_rng)};
    const bool stable = std::fabs(b.a2) < 1.0 && std::fabs(b.a1) < 1.0 + b.a2;
    const PeakResult p = search_peak_gain_db(48000.0, b, 20.0, 20000.0);
    expect(p.ok == stable && (!p.ok || std::isfinite(p.gain_db)), "a random biquad: searched when stable, finite");
  }

  // a short buffer is refused and untouched
  for (const BiquadFormat *format : {&TI_TAS58XX_EQ_FORMAT, &TI_TAS57XX_EQ_FORMAT, &TI_TAS57XX_BASS_ENHANCER_FORMAT,
                                     &TI_AIC32X4_EQ_FORMAT}) {
    uint8_t buffer[MAX_PACKED_BIQUAD_BYTES];
    const size_t need = internal::packed_biquad_bytes(*format);
    for (size_t size = 0; size < need; size++) {
      std::memset(buffer, 0xA5, sizeof buffer);
      const PackResult r = pack_biquad(*format, eq, std::span<uint8_t>(buffer, size));
      bool untouched = true;
      for (const uint8_t byte : buffer)
        untouched = untouched && byte == 0xA5;
      expect(!r.ok && r.bytes_written == 0 && untouched, "a short buffer is refused and untouched");
    }
    std::memset(buffer, 0xA5, sizeof buffer);
    expect(pack_biquad(*format, eq, std::span<uint8_t>(buffer, need)).bytes_written == need, "an exact buffer");
  }

  // random bit patterns
  std::mt19937_64 rng(2026);
  long packs = 0, stored = 0;
  for (int trial = 0; trial < 300000; trial++) {
    double c[5];
    for (double &x : c)
      x = std::bit_cast<double>(rng());
    const Biquad b{c[0], c[1], c[2], c[3], c[4]};
    for (const BiquadFormat *format : {&TI_TAS58XX_EQ_FORMAT, &TI_TAS57XX_EQ_FORMAT, &TI_TAS57XX_BASS_ENHANCER_FORMAT,
                                     &TI_AIC32X4_EQ_FORMAT})
      for (const ASign form : {ASign::A_SIGN_STANDARD, ASign::A_SIGN_NEGATED}) {
        uint8_t buffer[MAX_PACKED_BIQUAD_BYTES];
        std::memset(buffer, 0xA5, sizeof buffer);
        const PackResult r = pack_biquad(*format, b, form, buffer);
        packs++;
        stored += r.ok ? 1 : 0;
        bool untouched = true;
        for (const uint8_t byte : buffer)
          untouched = untouched && byte == 0xA5;
        expect(r.ok ? r.bytes_written == internal::packed_biquad_bytes(*format) : (r.bytes_written == 0 && untouched),
               "a random pack writes the format's size, or nothing");
      }
  }

  std::printf("edge inputs: %ld checks, %d failures (%ld absurd designs, %ld refused; %ld random packs, %ld stored)\n",
              checks, failures, designs, refused, packs, stored);
  return failures == 0 ? 0 : 1;
}
