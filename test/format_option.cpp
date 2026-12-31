// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The build options for the formats: test/run.sh builds this with the MICRO_DSP_WITH_FORMAT_<FORMAT> flags. A format that
// is built gives the result and bytes of the reference (test/pack_reference.h), one that is not gives ok false and
// writes nothing.
// usage: format_option <every format: 1, the TAS58xx EQ format only: 0>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include "micro_dsp_c.h"
#include "pack_reference.h"

using namespace micro_dsp;

static constexpr uint8_t UNTOUCHED = 0xA5;

int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  const bool every_format = std::atoi(argv[1]) != 0;
  const BiquadFormat copy = TI_TAS58XX_EQ_FORMAT;
  const BiquadFormat *const formats[] = {&TI_TAS58XX_EQ_FORMAT, &TI_TAS57XX_EQ_FORMAT, &TI_TAS57XX_BASS_ENHANCER_FORMAT,
                                         &TI_AIC32X4_EQ_FORMAT, &copy};
  std::mt19937 random(1);
  std::uniform_real_distribution<double> value(-18.0, 18.0), pole(-1.05, 1.05);  // some do not fit, some are unstable
  int wrong = 0, packed = 0, scaled = 0, refused = 0;
  for (int n = 0; n < 200000; n++) {
    const double p1 = pole(random), p2 = pole(random);
    const Biquad b{value(random), value(random), value(random), -(p1 + p2), p1 * p2};
    const ASign form = (n & 1) != 0 ? ASign::A_SIGN_NEGATED : ASign::A_SIGN_STANDARD;
    for (const BiquadFormat *format : formats) {
      uint8_t bytes[MAX_PACKED_BIQUAD_BYTES], want[MAX_PACKED_BIQUAD_BYTES];
      std::memset(bytes, UNTOUCHED, sizeof(bytes));
      std::memset(want, UNTOUCHED, sizeof(want));
      PackResult expected{1.0, 0, false};
      if (every_format || format == &TI_TAS58XX_EQ_FORMAT)
        expected = pack_reference::reference_keep_sums(*format, b, want, form);
      const PackResult r = pack_biquad(*format, b, form, bytes);
      if (r.ok != expected.ok || r.bytes_written != expected.bytes_written ||
          (r.ok && r.numerator_scale != expected.numerator_scale) || std::memcmp(bytes, want, sizeof(bytes)) != 0)
        wrong++;
      packed += r.ok;
      scaled += r.ok && r.numerator_scale != 1.0;
      refused += !r.ok;
    }
  }
  // the C interface passes the constant itself, so it packs in every build
  const Biquad flat = FLAT_BIQUAD;
  uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
  if (!micro_dsp_pack_biquad(micro_dsp_ti_tas58xx_eq_format, &flat, MICRO_DSP_A_SIGN_STANDARD, bytes, sizeof(bytes)).ok)
    wrong++;
  // a buffer that is too short
  if (pack_biquad(TI_TAS58XX_EQ_FORMAT, flat, std::span<uint8_t>(bytes, 19)).ok)
    wrong++;
  if (wrong != 0 || packed == 0 || scaled == 0 || refused == 0) {
    std::printf("format option: %d wrong (%d packed, %d of them scaled, %d refused)\n", wrong, packed, scaled, refused);
    return 1;
  }
  return 0;
}
