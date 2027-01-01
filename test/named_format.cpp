// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// pack_biquad() with the format named in the call, pack_biquad<FORMAT>(): the same result and bytes as the plain
// reference (test/pack_reference.h) and as the general pack_biquad(), for each built-in format, both signs and a buffer
// that is too short.
#include <cstdio>
#include <cstring>
#include <random>

#include "pack_reference.h"

using namespace micro_dsp;

static constexpr uint8_t UNTOUCHED = 0xA5;
static int wrong = 0, packed = 0, scaled = 0, refused = 0;

struct Packed {
  PackResult result;
  uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
};

template<typename Pack> static Packed run(const Pack &pack) {
  Packed p{{1.0, 0, false}, {}};
  std::memset(p.bytes, UNTOUCHED, sizeof(p.bytes));
  p.result = pack(p.bytes);
  return p;
}

static bool same(const Packed &x, const Packed &y) {
  return x.result.ok == y.result.ok && x.result.bytes_written == y.result.bytes_written &&
         (!x.result.ok || x.result.numerator_scale == y.result.numerator_scale) &&
         std::memcmp(x.bytes, y.bytes, sizeof(x.bytes)) == 0;
}

template<const BiquadFormat &FORMAT> static void check(const Biquad &b, ASign form) {
  const Packed named = run([&](uint8_t (&out)[MAX_PACKED_BIQUAD_BYTES]) { return pack_biquad<FORMAT>(b, form, out); });
  const Packed general = run([&](uint8_t (&out)[MAX_PACKED_BIQUAD_BYTES]) { return pack_biquad(FORMAT, b, form, out); });
  const Packed want = run([&](uint8_t (&out)[MAX_PACKED_BIQUAD_BYTES]) {
    return pack_reference::reference_keep_sums(FORMAT, b, out, form);
  });
  wrong += !same(named, want) || !same(named, general);
  if (form == ASign::A_SIGN_STANDARD) {
    const Packed standard = run([&](uint8_t (&out)[MAX_PACKED_BIQUAD_BYTES]) { return pack_biquad<FORMAT>(b, out); });
    wrong += !same(standard, named);
  }
  packed += named.result.ok;
  scaled += named.result.ok && named.result.numerator_scale != 1.0;
  refused += !named.result.ok;
}

template<const BiquadFormat &FORMAT> static void check_short() {
  uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
  wrong += pack_biquad<FORMAT>(FLAT_BIQUAD, std::span<uint8_t>(bytes, 19)).ok;
  wrong += !pack_biquad<FORMAT>(FLAT_BIQUAD, std::span<uint8_t>(bytes, 20)).ok;
}

int main() {
  std::mt19937 random(1);
  std::uniform_real_distribution<double> value(-18.0, 18.0), pole(-1.05, 1.05);  // some do not fit, some are unstable
  for (int n = 0; n < 200000; n++) {
    const double p1 = pole(random), p2 = pole(random);
    const Biquad b{value(random), value(random), value(random), -(p1 + p2), p1 * p2};
    const ASign form = (n & 1) != 0 ? ASign::A_SIGN_NEGATED : ASign::A_SIGN_STANDARD;
    check<TI_TAS58XX_EQ_FORMAT>(b, form);
    check<TI_TAS57XX_EQ_FORMAT>(b, form);
    check<TI_TAS57XX_BASS_ENHANCER_FORMAT>(b, form);
    check<TI_AIC32X4_EQ_FORMAT>(b, form);
  }
  check_short<TI_TAS58XX_EQ_FORMAT>();
  check_short<TI_TAS57XX_EQ_FORMAT>();
  check_short<TI_TAS57XX_BASS_ENHANCER_FORMAT>();
  check_short<TI_AIC32X4_EQ_FORMAT>();
  std::printf("the format named in the call: %d packed (%d scaled), %d refused, %d differ\n", packed, scaled, refused,
              wrong);
  return wrong != 0 || packed == 0 || scaled == 0 || refused == 0;
}
