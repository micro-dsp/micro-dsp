# Optimizations

The library targets microcontrollers such as the ESP32 and ESP32-S3, which have no double precision hardware: double
arithmetic runs as software routines (in ROM, so they cost no flash), and each maths library function linked costs
flash. The optimizations below make the library faster and smaller, and every one keeps the output the same as the
plain formulas: every fixed point coefficient and packed byte the same, and the peak gain within 3e-5 dB.

## Result

Measured with 0.3.0 on an ESP32 (rev 3.1, 240 MHz, `-Os`, 96 kHz) on a Louder Rover board, by a speed test firmware
that is not part of the release (1000 calls per formula), against the plain version. The plain version is the
published formulas in double precision with `std::pow`, `std::sin`, `std::cos`, `std::tan`, `std::round` and
`std::ldexp`, and a peak search in double precision throughout.

| | Plain version | Library |
|---|---|---|
| Design, average per biquad (the 21 formulas) | 86.2 us | 43.8 us (49% less) |
| Design and pack (TAS58xx) | 137.8 us | 79.6 us (42% less) |
| Flash, design and pack, maths library functions included | about 15.8 KB | about 11.9 KB (25% less) |
| Peak search, 15 biquads, 20 Hz to 20 kHz | 31.1 ms | 8.0 ms (74% less) |
| RAM, heap | none | none |

The library's flash is `design_biquad()` (9,061 bytes) and `pack_biquad()` (1,727 bytes), each linked alone with
`--gc-sections` from the speed test firmware's build (xtensa GCC 15.2), and the `exp` and `sqrt` they call (1,092 bytes,
picolibc). The plain version's flash was measured with ESP-IDF 5.5. A firmware links only the functions it calls, so one
that never searches for a peak carries none of the search's code. For scale, writing one biquad to a TAS58xx over I2C at
800 kHz takes about 450 us, about six times the calculation.

## Applied

Speed:

- **O1** gains as exp(g x ln(10) / N) instead of pow(10, g / N). Faster, and about 2.6 KB less flash: the maths
  library's `pow` is much larger than `exp`.
- **O2** the shelves square sqrt(A) instead of calling sqrt.
- **O3** 1 / a0 is calculated once and multiplied, instead of dividing every coefficient.
- **O4** terms used more than once are calculated once.
- **S8** the equalizer and the notch, band pass, phase shift and 3 dB peaking types need only cos(w0), so the sine
  kernel is skipped for them (14 to 15% faster for those types).
- **S9** `pack_biquad()` works out the format's rounding limits once a pack, applies each coefficient's power of two
  factor from its exponent bits, and skips the numerator's scaling when it is 1.
- **finite()** reads the exponent bits of a double (a few instructions on the ESP32, against `std::isfinite`'s 24 and
  a call). Decided from the bits, NaN and infinity also give `ok` false in a build with `-ffast-math`.
- **Inlining** `MICRO_DSP_ALWAYS_INLINE` keeps the few small functions on hot paths inline even at `-Os`;
  `MICRO_DSP_NOINLINE` keeps a function as a call where the compiler would otherwise copy its software floating point
  arithmetic into each caller (`src/double_bits.h`).
- **Peak search** the sweep is in single precision, which the ESP32 has in hardware; each peak it finds is then refined
  in double precision by a golden-section search ([FILTERS.md](FILTERS.md#peak-search)).

Size:

- **S1 to S3** the fixed point conversion uses plain arithmetic instead of `ldexp`, `round` and `fmax` (about 680
  bytes of maths library functions).
- **S4** w0, cos(w0) and sin(w0) are calculated once for every type, so each maths call appears once in the code
  (about 890 bytes).
- **S5** the designs use no trig function but sin and cos; tan is made from them (about 1,270 bytes). Only
  `all_pass_frequency_from_delay()` calls the maths library's atan.
- **S6** sin and cos are the library's own (`src/trig.h`): fdlibm's kernels with only the reduction that angles from 0
  to pi need. The maths library's sin and cos take about 5.7 KB on the ESP32, about 3.4 KB of it the reduction of large
  arguments. One call gives both. The kernels and constants are those of the ESP32's newlib; on a PC the results are
  within 1 ulp of `std::sin` and `std::cos`, and on an ESP32 every filter type gave the same fixed point coefficients as the
  plain formulas ([FILTERS.md](FILTERS.md#sine-and-cosine)).
- **S7** `power_of_ten()` is a call, so its exp and 0 dB test appear once in the code.
- **Bits** a double's bits are read with `std::bit_cast`, and each function builds its result struct in place: ESP-IDF
  builds with `-fno-builtin-memcpy`, where a copy would be a call.
- **Build options** a build whose filter types are known when it compiles can leave the others out
  ([API.md](API.md#build-options)).

## The test behind each

Each optimization is checked by `test/run.sh` against a plain version that shares no code with it
([TESTS.md](TESTS.md)):

| Optimization | Test | Compared with |
|---|---|---|
| O1 to O4, S4, S5, S7, S8 | `test/parity.cpp` | every filter type written from the published formulas with `std::pow`, `std::sin`, `std::cos` and `std::tan` (`test/reference_design.cpp`), coefficients within 1e-13 of their size |
| S6, the library's sin and cos | `test/trig_accuracy.cpp` | `std::sin` and `std::cos` over 0 < x <= pi, within 1 ulp |
| S1 to S3, S9 | `test/pack_reference.cpp`, `test/parity.cpp` | a pack in double precision throughout with `std::round` and `std::ldexp` (`test/pack_reference.h`) |
| `finite()` and the NaN test from the bits | `test/fast_math.cpp` | built with `-ffast-math -ffinite-math-only`: NaN and infinity give `ok` false as in the normal build |
| The peak search's single precision sweep | `test/peak_search.cpp` | a search in double precision throughout (`test/double_peak_search.h`), within 3e-5 dB, and a scan of 4096 steps per octave |
| Build options | `test/build_options.cpp` | every type built on its own, and none |
