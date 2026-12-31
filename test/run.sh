#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
#
# Builds the library on the host and runs the tests. First the version: MICRO_DSP_VERSION in include/micro_dsp_version.h
# must equal the version in idf_component.yml and library.json. Then:
#   1. parity (test/parity.cpp): the design code of every formula (internal::design_formula(), which design_biquad()
#      reaches) against a plain double precision reference written from the published formulas
#      (test/reference_design.cpp), over a grid of every formula; pack_biquad()'s 5.27 words
#      within half a step of the design's values and sums; the written filter's response no further from the exact
#      filter than rounding each word of the exact filter on its own; to_fixed_word(), impossible inputs, overflow
#   2. range tests (test/range_tests.cpp): every type over its range, its defining property, rounding to 5.27 and 1.23
#   3. ASign, format constants, pack_biquad() against a plain double precision pack (test/pack_reference.h), the peak
#      search against an independent search and a dense scan, constants, edge inputs, NaN and infinity under
#      -ffast-math, q_from_octaves, the analog-matched peak, all_pass_frequency_from_delay, response and Linkwitz
#      transform, DAC profiles (design_biquad() against the formula and Q each profile names), the settings rules, the C
#      interface against the C++ functions it wraps
#   4. tools/find_conventions on its sample export; the library's own sin and cos (src/trig.h) against the host's
#   5. the build options of src/selected_types.h: every filter type built on its own, none, the profile selections, and the
#      formats of pack_biquad() (test/format_option.cpp)
#   6. the headers after platform macros (termios.h, Arduino.h, SDKs); invalid formats and unused results do not compile;
#      clang-format and clang-tidy with ESPHome's configuration on src/ and include/ (test/lint.sh; skipped when not
#      installed)
# usage: test/run.sh
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$(mktemp -d)"
FLAGS="-std=c++20 -O2 -Wall -Wextra -Werror -I$HERE/../include -I$HERE/../src -I$HERE"
LIBRARY="$HERE/../src/micro_dsp.cpp $HERE/../src/micro_dsp_response.cpp $HERE/../src/micro_dsp_formats.cpp"
# the version in the header must be the version in the manifest
header_version=$(grep '^#define MICRO_DSP_VERSION ' "$HERE/../include/micro_dsp_version.h" | cut -d'"' -f2)
manifest_version=$(grep '^version:' "$HERE/../idf_component.yml" | cut -d'"' -f2)
platformio_version=$header_version
[ -f "$HERE/../library.json" ] && platformio_version=$(grep '"version":' "$HERE/../library.json" | cut -d'"' -f4)
[ -n "$header_version" ] && [ "$header_version" = "$manifest_version" ] &&
  [ "$header_version" = "$platformio_version" ] || {
  echo "version mismatch: micro_dsp_version.h '$header_version', idf_component.yml '$manifest_version'," \
    "library.json '$platformio_version'"
  exit 1
}
g++ $FLAGS "$HERE/parity.cpp" "$HERE/reference_design.cpp" $LIBRARY -o "$OUT/parity"
g++ $FLAGS "$HERE/range_tests.cpp" $LIBRARY -o "$OUT/range_tests"
g++ $FLAGS "$HERE/a_sign.cpp" $LIBRARY -o "$OUT/a_sign"
g++ $FLAGS "$HERE/format_constants.cpp" $LIBRARY -o "$OUT/format_constants"
g++ $FLAGS "$HERE/pack_reference.cpp" $LIBRARY -o "$OUT/pack_reference"
g++ $FLAGS "$HERE/peak_search.cpp" $LIBRARY -o "$OUT/peak_search"
g++ $FLAGS "$HERE/constants.cpp" -o "$OUT/constants"
g++ $FLAGS "$HERE/edge_inputs.cpp" $LIBRARY -o "$OUT/edge_inputs"
g++ $FLAGS -ffast-math -ffinite-math-only "$HERE/fast_math.cpp" $LIBRARY -o "$OUT/fast_math"
g++ $FLAGS "$HERE/octaves.cpp" $LIBRARY -o "$OUT/octaves"
g++ $FLAGS "$HERE/analog_match.cpp" $LIBRARY -o "$OUT/analog_match"
g++ $FLAGS "$HERE/all_pass_delay.cpp" $LIBRARY -o "$OUT/all_pass_delay"
g++ $FLAGS "$HERE/response.cpp" "$HERE/reference_design.cpp" $LIBRARY "$HERE/../src/micro_dsp_c.cpp" \
  -o "$OUT/response"
g++ $FLAGS "$HERE/dac_profiles.cpp" $LIBRARY "$HERE/../src/micro_dsp_c.cpp" -o "$OUT/dac_profiles"
g++ $FLAGS "$HERE/filter_settings.cpp" $LIBRARY -o "$OUT/filter_settings"
gcc -std=c99 -pedantic -O2 -Wall -Wextra -Werror -I"$HERE/../include" -c "$HERE/c_interface_calls.c" \
  -o "$OUT/c_interface_calls.o"
g++ $FLAGS "$HERE/c_interface.cpp" "$OUT/c_interface_calls.o" $LIBRARY "$HERE/../src/micro_dsp_c.cpp" \
  -o "$OUT/c_interface"
status=0
echo "== parity"
"$OUT/parity" || status=1
echo "== range tests"
"$OUT/range_tests" || status=1
echo "== ASign: negated form against standard"
"$OUT/a_sign" || status=1
echo "== format constants: worked out at compile time against at run time; formats that are not valid"
"$OUT/format_constants" || status=1
echo "== pack_biquad against a double precision reference (rounding ties, range edges, stability boundary)"
"$OUT/pack_reference" || status=1
echo "== peak search: single precision sweep against an independent double precision search and a dense scan"
"$OUT/peak_search" || status=1
echo "== constants: std::numbers against the literal values, bit for bit"
"$OUT/constants" > "$OUT/constants.txt" && tail -2 "$OUT/constants.txt" || { cat "$OUT/constants.txt"; status=1; }
echo "== edge inputs: refused searches, helpers, absurd designs, short buffers, random bit patterns"
"$OUT/edge_inputs" || status=1
echo "== NaN and infinity with -ffast-math -ffinite-math-only (library built that way too): still refused"
timeout 60 "$OUT/fast_math" || status=1
echo "== q_from_octaves: the -3 dB width of the band pass it gives, narrow bands within 0.5 %"
"$OUT/octaves" > "$OUT/octaves.txt" && tail -1 "$OUT/octaves.txt" || { cat "$OUT/octaves.txt"; status=1; }
echo "== PEAKING_ANALOG_MATCHED against the analog peak, boost and cut, and RBJ"
"$OUT/analog_match" > "$OUT/analog_match.txt" && tail -1 "$OUT/analog_match.txt" || { cat "$OUT/analog_match.txt"; status=1; }
echo "== all_pass_frequency_from_delay: the 1st order all pass against the true delay's phase"
"$OUT/all_pass_delay" > "$OUT/all_pass_delay.txt" && tail -1 "$OUT/all_pass_delay.txt" || { cat "$OUT/all_pass_delay.txt"; status=1; }
echo "== response and Linkwitz transform"
"$OUT/response" || status=1
echo "== DAC profiles (test/dac_profiles.cpp)"
"$OUT/dac_profiles" || status=1
echo "== filter settings (test/filter_settings.cpp)"
"$OUT/filter_settings" || status=1
echo "== C interface"
"$OUT/c_interface" || status=1
echo "== tools/find_conventions on tools/sample_export.csv"
g++ $FLAGS "$HERE/../tools/find_conventions.cpp" $LIBRARY -o "$OUT/find_conventions"
"$OUT/find_conventions" "$HERE/../tools/sample_export.csv" 23 > "$OUT/find_conventions.txt" || status=1
grep -q "| Peak EQ (Q) | PEAKING_3DB_FROM_PEAK, Q as given |" "$OUT/find_conventions.txt" || status=1
grep -A12 "mapping table" "$OUT/find_conventions.txt"
echo "== sin and cos (src/trig.h)"
g++ $FLAGS -I"$HERE/../src" "$HERE/trig_accuracy.cpp" -o "$OUT/trig_accuracy"
"$OUT/trig_accuracy" || status=1
echo "== build options (src/selected_types.h)"
# FilterType names in enum order, without FILTER_TYPE_: index = bit
TYPES=(EQUALIZER_BY_Q EQUALIZER_BY_BANDWIDTH PEAKING_EQ PEAKING_EQ_ANALOG_MATCHED BASS_SHELF TREBLE_SHELF LOW_SHELF
  HIGH_SHELF BUTTERWORTH_LOW_PASS_1 BUTTERWORTH_HIGH_PASS_1 VARIABLE_Q_LOW_PASS_2 VARIABLE_Q_HIGH_PASS_2
  BUTTERWORTH_LOW_PASS_2 BUTTERWORTH_HIGH_PASS_2 LINKWITZ_RILEY_LOW_PASS_2 LINKWITZ_RILEY_HIGH_PASS_2 BESSEL_LOW_PASS_2
  BESSEL_HIGH_PASS_2 CHEBYSHEV_LOW_PASS_2 CHEBYSHEV_HIGH_PASS_2 NOTCH BAND_PASS ALL_PASS_1 ALL_PASS_2)
PROFILES=(STANDARD TI_TAS58XX TI_TAS57XX TI_AIC3XXX)
ALL_TYPES=$(( (1 << 24) - 1 ))
options=0
# one build of build_options.cpp: compiler flags, then the types mask and the profiles mask the build must give
build_options() {
  local flags=$1 types_mask=$2 profiles_mask=$3
  # -Werror: no unused code left behind in any selection
  g++ $FLAGS $flags "$HERE/build_options.cpp" $LIBRARY -o "$OUT/build_options" &&
    "$OUT/build_options" "$types_mask" "$profiles_mask" || { echo "  build failed or wrong with: $flags"; options=1; }
}
# no types selected, then each type on its own (every profile)
build_options "-DMICRO_DSP_SELECTED_FILTER_TYPES" 0 16
for t in $(seq 0 23); do
  build_options "-DMICRO_DSP_SELECTED_FILTER_TYPES -DMICRO_DSP_WITH_${TYPES[$t]}" $((1 << t)) 16
done
# every type, with no profile selected, then each profile on its own, two together, and none
build_options "-DMICRO_DSP_SELECTED_PROFILES" $ALL_TYPES 0
for p in 0 1 2 3; do
  build_options "-DMICRO_DSP_SELECTED_PROFILES -DMICRO_DSP_WITH_PROFILE_${PROFILES[$p]}" $ALL_TYPES $((1 << p))
done
build_options "-DMICRO_DSP_SELECTED_PROFILES -DMICRO_DSP_WITH_PROFILE_TI_TAS58XX -DMICRO_DSP_WITH_PROFILE_TI_TAS57XX" \
  $ALL_TYPES 6
# both selections together: the equalizers and the notch on the TAS57xx; the equalizer by Q and the low pass on the TAS58xx
build_options "-DMICRO_DSP_SELECTED_FILTER_TYPES -DMICRO_DSP_WITH_EQUALIZER_BY_Q -DMICRO_DSP_WITH_EQUALIZER_BY_BANDWIDTH \
-DMICRO_DSP_WITH_NOTCH -DMICRO_DSP_SELECTED_PROFILES -DMICRO_DSP_WITH_PROFILE_TI_TAS57XX" $(( 3 | (1 << 20) )) 4
build_options "-DMICRO_DSP_SELECTED_FILTER_TYPES -DMICRO_DSP_WITH_EQUALIZER_BY_Q -DMICRO_DSP_WITH_VARIABLE_Q_LOW_PASS_2 \
-DMICRO_DSP_SELECTED_PROFILES -DMICRO_DSP_WITH_PROFILE_TI_TAS58XX" $(( 1 | (1 << 10) )) 2
# the equalizer by Q on the AIC3xxx alone, as a component for it builds the library
build_options "-DMICRO_DSP_SELECTED_FILTER_TYPES -DMICRO_DSP_WITH_EQUALIZER_BY_Q \
-DMICRO_DSP_SELECTED_PROFILES -DMICRO_DSP_WITH_PROFILE_TI_AIC3XXX" 1 8
# the formats: only the TAS58xx EQ format alone leaves the others out
FORMAT_58XX="-DMICRO_DSP_WITH_FORMAT_TI_TAS58XX_EQ" FORMAT_57XX="-DMICRO_DSP_WITH_FORMAT_TI_TAS57XX_EQ"
FORMAT_32X4="-DMICRO_DSP_WITH_FORMAT_TI_AIC32X4_EQ"
format_option() {
  g++ $FLAGS $1 "$HERE/format_option.cpp" $LIBRARY "$HERE/../src/micro_dsp_c.cpp" -o "$OUT/format_option" &&
    "$OUT/format_option" "$2" || { echo "  build failed or wrong with: $1"; options=1; }
}
format_option "" 1
format_option "$FORMAT_58XX" 0
format_option "$FORMAT_57XX" 1
format_option "$FORMAT_58XX $FORMAT_57XX" 1
format_option "$FORMAT_32X4" 1
format_option "$FORMAT_58XX $FORMAT_32X4" 1
[ $options -eq 0 ] && echo "every selection builds and gives the selected filter types, profiles and formats only" || status=1
# Platform headers define common names as macros: ESP-IDF's sys/termios.h B0 (with CONFIG_VFS_SUPPORT_TERMIOS, which
# ESPHome sets for the logger on USB Serial JTAG), Arduino.h PI, HALF_PI, TWO_PI, the Realtek SDKs SUCCESS, ON, OFF.
# The headers must still compile after them: host stand-ins for those macros, and a few more common names
echo "== headers after platform macros (termios.h, Arduino.h, SDKs)"
printf '#define B0 0
#define B50 1
#define PI 3.14159
#define HALF_PI 1.5708
#define TWO_PI 6.28319
#define DEG_TO_RAD 0.0174533
#define SUCCESS 0
#define ON 1
#define OFF 0
#define STRICT 1
#define NONE 0
#define FLAT 0
#define BIG 0
#include "micro_dsp.h"
#include "micro_dsp_formats.h"
#include "micro_dsp_c.h"
int main() { return micro_dsp::TI_TAS58XX_EQ_FORMAT.write_order[0] == micro_dsp::Coefficient::COEFFICIENT_B0 ? 0 : 1; }
' > "$OUT/termios_macros.cpp"
g++ $FLAGS "$OUT/termios_macros.cpp" -o "$OUT/termios_macros" && "$OUT/termios_macros" && echo "compiles" || status=1

# a constexpr format that is not valid (here a2 missing, b0 twice, or a factor that is not a power of two) must not
# compile; the same format with b0 once and a2 must
echo "== a format that is not valid does not compile"
for last in COEFFICIENT_B0 COEFFICIENT_A2; do
  printf '#include "micro_dsp_formats.h"
using namespace micro_dsp;
inline constexpr BiquadFormat F{"x", "y", 5, 27, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_NONE,
    Endian::ENDIAN_BIG,
    Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, -1, -1}, {Coefficient::COEFFICIENT_B0,
    Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1, Coefficient::%s}};
int main() { return F.constants.valid ? 0 : 1; }
' "$last" > "$OUT/format_$last.cpp"
done
# and one with a factor that is not a power of two (b1 times 3)
sed 's/Biquad{1, 1, 1, -1, -1}, {Coefficient::COEFFICIENT_B0/Biquad{1, 3, 1, -1, -1}, {Coefficient::COEFFICIENT_B0/' \
  "$OUT/format_COEFFICIENT_A2.cpp" > "$OUT/format_factor.cpp"
if g++ $FLAGS "$OUT/format_COEFFICIENT_B0.cpp" -o "$OUT/format_COEFFICIENT_B0" 2> /dev/null; then
  echo "a format with b0 twice and no a2 compiled"; status=1
elif g++ $FLAGS "$OUT/format_factor.cpp" -o "$OUT/format_factor" 2> /dev/null; then
  echo "a format with a factor of 3 compiled"; status=1
elif g++ $FLAGS "$OUT/format_COEFFICIENT_A2.cpp" -o "$OUT/format_COEFFICIENT_A2" && "$OUT/format_COEFFICIENT_A2"; then
  echo "refused at compile time; the valid one compiles"
else
  status=1
fi

# a call that ignores a [[nodiscard]] result must not compile with -Werror; the same call that uses it must
echo "== a result left unused does not compile"
for use in "" "(void)"; do
  printf '#include "micro_dsp_formats.h"
int main() {
  uint8_t out[micro_dsp::MAX_PACKED_BIQUAD_BYTES];
  %s micro_dsp::design_biquad(48000, micro_dsp::STANDARD_PROFILE, micro_dsp::FilterType::FILTER_TYPE_PEAKING_EQ, 1000,
                              {.gain_db = 6, .q = 1});
  %s micro_dsp::pack_biquad(micro_dsp::TI_TAS58XX_EQ_FORMAT, micro_dsp::FLAT_BIQUAD, out);
  %s micro_dsp::search_peak_gain_db(48000, micro_dsp::FLAT_BIQUAD, 20, 20000);
  return 0;
}
' "$use" "$use" "$use" > "$OUT/nodiscard_${use:+used}.cpp"
done
if g++ $FLAGS -c "$OUT/nodiscard_.cpp" -o "$OUT/nodiscard.o" 2> /dev/null; then
  echo "a result left unused compiled"; status=1
elif g++ $FLAGS -c "$OUT/nodiscard_used.cpp" -o "$OUT/nodiscard.o"; then
  echo "refused at compile time; the call that uses it compiles"
else
  status=1
fi
echo "== clang-format and clang-tidy (ESPHome's configuration; test/lint.sh)"
bash "$HERE/lint.sh" || status=1
exit $status
