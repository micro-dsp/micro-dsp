// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// Finds which formula and Q rule reproduce each filter of a DSP's tuning tool, from coefficients the tool
// produced: the mapping table of docs/ADDING_A_DAC.md. For each filter name in the file it tries every formula of the
// library (the private FilterFormula of src/design_internal.h) with every Q rule (Q as given, frequency / bandwidth in Hz, bandwidth in octaves, and the fixed alignment values;
// for the Chebyshev filters the ripple as given, above 0) and reports those that reproduce every filter of that name.
//
// Input: a CSV file, one filter per line (lines starting with # are comments):
//   sample_rate, filter, frequency, gain_db, q, bandwidth, ripple_db, b0, b1, b2, a1, a2
// filter is the tool's name for it (any text without a comma). The coefficients are the tool's, converted to the plain
// form: a0 = 1 and H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2) (undo the DAC's negation, halving and
// order first).
//
// Build (one command):
//   g++ -std=c++20 -O2 -Iinclude -Isrc tools/find_conventions.cpp src/micro_dsp.cpp -o find_conventions
// Run:    ./find_conventions export.csv [fraction_bits, default 23] [allowed difference in LSB, default 1]
// The coefficients are compared after rounding both to fraction_bits fraction bits (use the DAC's). A tool's coefficients can
// be 1 LSB from the library's at 23 bits or more (docs/FILTERS.md#accuracy): hence the default of 1.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "design_internal.h"
#include "micro_dsp.h"

using namespace micro_dsp;
using micro_dsp::internal::FilterFormula;

struct Row {
  double sample_rate, frequency, gain_db, q, bandwidth, ripple_db;
  Biquad tool;
};

struct Type {
  FilterFormula type;
  const char *name;
  bool uses_q;
  bool uses_ripple;
};

static const Type TYPES[] = {
    {FilterFormula::FILTER_FORMULA_ALL_PASS, "ALL_PASS", false, false},
    {FilterFormula::FILTER_FORMULA_EQUALIZER, "EQUALIZER", true, false},
    {FilterFormula::FILTER_FORMULA_PEAKING, "PEAKING", true, false},
    {FilterFormula::FILTER_FORMULA_PEAKING_3DB_FROM_PEAK, "PEAKING_3DB_FROM_PEAK", true, false},
    {FilterFormula::FILTER_FORMULA_LOW_SHELF, "LOW_SHELF", true, false},
    {FilterFormula::FILTER_FORMULA_HIGH_SHELF, "HIGH_SHELF", true, false},
    {FilterFormula::FILTER_FORMULA_BASS_SHELF, "BASS_SHELF", false, false},
    {FilterFormula::FILTER_FORMULA_TREBLE_SHELF, "TREBLE_SHELF", false, false},
    {FilterFormula::FILTER_FORMULA_LOW_PASS, "LOW_PASS", true, false},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS, "HIGH_PASS", true, false},
    {FilterFormula::FILTER_FORMULA_LOW_PASS_CHEBYSHEV, "LOW_PASS_CHEBYSHEV", false, true},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS_CHEBYSHEV, "HIGH_PASS_CHEBYSHEV", false, true},
    {FilterFormula::FILTER_FORMULA_LOW_PASS_FIRST_ORDER, "LOW_PASS_FIRST_ORDER", false, false},
    {FilterFormula::FILTER_FORMULA_HIGH_PASS_FIRST_ORDER, "HIGH_PASS_FIRST_ORDER", false, false},
    {FilterFormula::FILTER_FORMULA_NOTCH, "NOTCH", true, false},
    {FilterFormula::FILTER_FORMULA_NOTCH_RBJ, "NOTCH_RBJ", true, false},
    {FilterFormula::FILTER_FORMULA_BAND_PASS, "BAND_PASS", true, false},
    {FilterFormula::FILTER_FORMULA_BAND_PASS_RBJ, "BAND_PASS_RBJ", true, false},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER, "ALL_PASS_SECOND_ORDER", true, false},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_SECOND_ORDER_RBJ, "ALL_PASS_SECOND_ORDER_RBJ", true, false},
    {FilterFormula::FILTER_FORMULA_ALL_PASS_FIRST_ORDER, "ALL_PASS_FIRST_ORDER", false, false},
};

// How the Q passed to design_formula() comes from the tool's settings
enum class QRule { Q, BANDWIDTH_HZ, BANDWIDTH_OCTAVES, FIXED };
struct Rule {
  QRule rule;
  double fixed;
  const char *name;
};
static const Rule RULES[] = {
    {QRule::Q, 0.0, "Q as given"},
    {QRule::BANDWIDTH_HZ, 0.0, "Q = frequency / bandwidth (Hz)"},
    {QRule::BANDWIDTH_OCTAVES, 0.0, "Q = q_from_octaves(bandwidth)"},
    {QRule::FIXED, 0.70710678118654752440, "Q 1/sqrt(2) (Butterworth)"},
    {QRule::FIXED, 0.707, "Q 0.707 (Butterworth, rounded)"},
    {QRule::FIXED, 0.57735026918962576451, "Q 1/sqrt(3) (Bessel)"},
    {QRule::FIXED, 0.58, "Q 0.58 (Bessel, rounded)"},
    {QRule::FIXED, 0.5, "Q 0.5 (Linkwitz-Riley)"},
};

static double q_of(const Rule &r, const Row &row) {
  switch (r.rule) {
    case QRule::Q:
      return row.q;
    case QRule::BANDWIDTH_HZ:
      return row.bandwidth > 0.0 ? row.frequency / row.bandwidth : 0.0;
    case QRule::BANDWIDTH_OCTAVES:
      return q_from_octaves(row.sample_rate, row.bandwidth, row.frequency);
    case QRule::FIXED:
    default:
      return r.fixed;
  }
}

static std::string trim(const std::string &s) {
  const size_t a = s.find_first_not_of(" \t\r");
  const size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// The largest difference in LSB between the tool's coefficients and the library's, both rounded to fraction_bits
static long difference(const Biquad &tool, const Biquad &ours, double unit) {
  const double t[5] = {tool.b0, tool.b1, tool.b2, tool.a1, tool.a2};
  const double o[5] = {ours.b0, ours.b1, ours.b2, ours.a1, ours.a2};
  long worst = 0;
  for (int k = 0; k < 5; k++)
    worst = std::max(worst, std::labs(std::lround(t[k] * unit) - std::lround(o[k] * unit)));
  return worst;
}

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s export.csv [fraction_bits, default 23] [allowed LSB, default 1]\n", argv[0]);
    return 2;
  }
  const int fraction_bits = argc > 2 ? std::atoi(argv[2]) : 23;
  const long allowed = argc > 3 ? std::atol(argv[3]) : 1;
  if (fraction_bits < 1 || fraction_bits > 30) {
    std::fprintf(stderr, "fraction_bits must be 1 to 30\n");
    return 2;
  }
  std::ifstream in(argv[1]);
  if (!in) {
    std::fprintf(stderr, "cannot open %s\n", argv[1]);
    return 2;
  }
  std::vector<std::string> order;  // filter names in the order they first appear
  std::map<std::string, std::vector<Row>> groups;
  std::string line;
  int number = 0;
  while (std::getline(in, line)) {
    number++;
    line = trim(line);
    if (line.empty() || line[0] == '#')
      continue;
    std::vector<std::string> f;
    std::stringstream ss(line);
    std::string field;
    while (std::getline(ss, field, ','))
      f.push_back(trim(field));
    if (f.size() != 12) {
      std::fprintf(stderr, "line %d: expected 12 fields, found %zu\n", number, f.size());
      return 2;
    }
    double v[12];
    for (int k = 0; k < 12; k++)
      v[k] = k == 1 ? 0.0 : std::atof(f[k].c_str());
    if (groups.find(f[1]) == groups.end())
      order.push_back(f[1]);
    groups[f[1]].push_back({v[0], v[2], v[3], v[4], v[5], v[6], {v[7], v[8], v[9], v[10], v[11]}});
  }

  const double unit = std::ldexp(1.0, fraction_bits);
  std::vector<std::string> table;
  bool all_found = true;
  for (const std::string &name : order) {
    const std::vector<Row> &group = groups[name];
    std::printf("== %s: %zu filters\n", name.c_str(), group.size());
    std::string first;
    long best = -1;
    std::string best_name;
    for (const Type &type : TYPES)
      for (const Rule &rule : RULES) {
        if (!type.uses_q && &rule != &RULES[0])
          continue;  // the Q rule does not matter: try once
        long worst = 0;
        for (const Row &row : group) {
          const Biquad ours = internal::design_formula(row.sample_rate, type.type, row.frequency, row.gain_db,
                                                       q_of(rule, row), row.ripple_db, ShelfRule::SHELF_RULE_BEYOND_6DB)
                                  .biquad;
          worst = std::max(worst, difference(row.tool, ours, unit));
        }
        std::string candidate = type.name;
        if (type.uses_q)
          candidate += std::string(", ") + rule.name;
        if (type.uses_ripple)
          candidate += ", ripple_db as given";
        if (worst <= allowed) {
          std::printf("   %-60s reproduces every filter (largest difference %ld LSB)\n", candidate.c_str(), worst);
          if (first.empty())
            first = candidate;
        }
        if (best < 0 || worst < best) {
          best = worst;
          best_name = candidate;
        }
      }
    if (first.empty()) {
      all_found = false;
      std::printf("   nothing reproduces every filter; closest: %s, %ld LSB. Check the conversion to the plain form, "
                  "or this filter needs a new formula\n",
                  best_name.c_str(), best);
    } else {
      table.push_back("| " + name + " | " + first + " |");
    }
  }
  std::printf("\nmapping table (the first match of each; see docs/ADDING_A_DAC.md):\n| Tool filter | Formula and Q |\n"
              "|---|---|\n");
  for (const std::string &row : table)
    std::printf("%s\n", row.c_str());
  return all_found ? 0 : 1;
}
