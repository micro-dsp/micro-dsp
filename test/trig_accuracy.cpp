// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The library's own sin and cos (src/trig.h) against the host's std::sin and std::cos, over 0 < x <= pi: the share
// that is bit for bit the same and the largest difference in units in the last place. On the ESP32 the library's are
// those of its newlib bit for bit (the same fdlibm code); the host's maths library (glibc) is a different
// implementation that can differ in the last bit, so up to 1 ulp is allowed here. Fails above 1 ulp.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "trig.h"

static int64_t ulps(double a, double b) {
  int64_t ia, ib;
  std::memcpy(&ia, &a, sizeof ia);
  std::memcpy(&ib, &b, sizeof ib);
  if (ia < 0)
    ia = INT64_MIN - ia;  // order negative numbers the same way as positive ones
  if (ib < 0)
    ib = INT64_MIN - ib;
  return ia > ib ? ia - ib : ib - ia;
}

int main() {
  const double pi = 3.14159265358979323846;
  long compared = 0, same = 0;
  int64_t worst = 0;
  double worst_x = 0.0;
  const auto check = [&](double x) {
    double s, c;
    micro_dsp::internal::sin_cos(x, s, c);
    for (const int64_t d : {ulps(s, std::sin(x)), ulps(c, std::cos(x))}) {
      compared++;
      if (d == 0)
        same++;
      if (d > worst) {
        worst = d;
        worst_x = x;
      }
    }
  };
  // an even grid, the boundaries of each reduction path, and every w0 = 2 pi f / Fs of whole Hz at the usual rates
  for (long i = 1; i <= 4000000; i++)
    check(pi * static_cast<double>(i) / 4000000.0);
  for (const double edge : {pi / 4, pi / 2, 3 * pi / 4, pi, 0.3, 0.78125, 1.4901161193847656e-08})
    for (int k = -64; k <= 64; k++)
      check(std::nextafter(edge, k < 0 ? 0.0 : 4.0) + k * 1e-17 * edge);
  for (const double fs : {32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
    for (double f = 1.0; f < fs / 2; f += 1.0) {
      check(2 * pi * f / fs);
      check(2 * pi * f / fs / 2.0);  // half bandwidths at Q 1
    }
  std::printf("sin and cos against the host's: %ld values, %ld the same bit for bit (%.4f%%), largest difference %lld "
              "ulp (at x = %.17g)\n",
              compared, same, 100.0 * same / compared, static_cast<long long>(worst), worst_x);
  return worst <= 1 ? 0 : 1;
}
