# Tests

This document describes the tests that ship with micro-dsp: what each one checks, broadly how it checks it, and what
makes it fail. The tests are in `test/`, and `test/run.sh` builds and runs them all. The Python validation, a second check of the
designs, is described in [VALIDATION.md](VALIDATION.md).

## Running the tests

`test/run.sh` builds the library on the host with g++ (C++20, every warning an error) and runs each test in turn. It
needs bash and a g++ with C++20 support (checked with g++ 13.3), for example on Linux or in WSL on Windows. The lint
step needs clang-format and clang-tidy, and is skipped when they are not installed.

```sh
test/run.sh
```

The run prints a line for each step, and its exit status is 0 only when every step passes.

The tests are of three kinds:

- **Against a plain version written separately.** The design, the pack, the peak search and the C interface are each
  compared with a plain version written for the test, in double precision throughout, sharing no code with the
  library.
- **Against the maths of each filter.** Each filter type is checked for the property that defines it, for stability,
  and, where it follows an analog filter, against that analog filter.
- **Failing safely.** Impossible inputs, invalid formats and builds that leave types out must give `ok` false, the flat
  biquad or a compile error, never a crash or a wrong result.

Before each release, the library is also checked against biquads exported from the manufacturer's tuning software
([FILTERS.md](FILTERS.md#accuracy)); that check is run from the exports themselves.

## The steps

The steps are described below in the order `test/run.sh` runs them.

### Version

The version in `include/micro_dsp_version.h` must equal the version in `idf_component.yml` and in `library.json`. The
run stops when they differ.

### Parity: the optimised design against the published formulas

`test/parity.cpp` compares the design code of every formula (`internal::design_formula()`, which `design_biquad()` calls once the profile and the filter type have picked the formula and the Q) with `test/reference_design.cpp`, the first, unoptimised version
of the design, written directly from the published formulas with `std::pow`, `std::sin`, `std::cos` and `std::tan`.
Both are run over a grid of every filter type: 48 frequencies from 20 Hz to 16 kHz, gains from -24 to +24 dB, 11 Q
values, Chebyshev ripples from 0.1 to 3 dB, at 32, 44.1, 48, 88.2, 96 and 192 kHz.

The test fails when any of the following does not hold:

- each coefficient is within about 1e-13 of the reference's;
- the sums b0 + b1 + b2 and 1 + a1 + a2, which set a low filter's response, are as close;
- after packing to 5.27 and to 1.23, the response is no further from the exact filter formula result than rounding
  each coefficient on its own would give: within 0.25 dB of it for each setting, and within 0.01 dB of its worst for
  each filter type. In 5.27 the library keeps the response at 0 Hz rather than rounding b1 on its own; in 1.23, which
  stores b1 and a1 halved, it rounds each coefficient on its own, so the two are the same.
- the comparison covers the settings the format holds: above the frequency where `test/range_tests.cpp` finds every
  setting of the type within 0.1 dB of its design at that sample rate and in that format (the lowest frequency limits
  of [FILTERS.md](FILTERS.md#lowest-frequency-limits), for every rate in `test/format_limits.h`), and where rounding
  each coefficient on its own is within 1 dB of the exact filter. Below that frequency both roundings are more than
  0.1 dB from the design, so neither is a measure of the other: at 192 kHz a 20 Hz low shelf, Q 20, is 1.6 dB from
  its design in the library's 5.27 and 0.8 dB in plain rounding. Each type's line gives the settings compared and
  left out.

This is the test that shows the optimisations ([OPTIMIZATIONS.md](OPTIMIZATIONS.md)) change no result.

### Range tests: every filter type over its whole range

`test/range_tests.cpp` designs every filter type over the range it is meant for: 6 sample rates, 60 frequencies from
5 Hz to the lower of 20 kHz and 0.49 times the sample rate, gains from -24 to +24 dB, Q from 0.1 to 20, and Chebyshev
ripples from 0.1 to 3 dB. Each design must have finite coefficients, be stable (its poles inside the unit circle), and
have the property that defines its type. For example:

- a peak's level at its centre frequency equals its gain;
- a notch is deeper than -100 dB at its centre frequency;
- an all pass has a level of 1 at every frequency.

The same designs are then rounded to 5.27 and 1.23. A rounded filter that would be unstable must give `ok` false from
`pack_biquad()`. How far rounding moves the response is printed, to show where each format stops being accurate.
`range_tests --table` also prints `test/format_limits.h`, the lowest frequency limits at every rate, and
`range_tests --format I.F` measures the same for another format ([ADDING_A_DAC.md](ADDING_A_DAC.md#rounding-limits)).

### One test for each feature

Each of the following tests checks one feature against a plain calculation of its own:

| Test | What it checks |
|---|---|
| `test/a_sign.cpp` | A biquad held with a1 and a2 negated (`ASign::A_SIGN_NEGATED`) gives exactly the bytes of the standard form, for every format and filter type. |
| `test/format_constants.cpp` | The constants a `BiquadFormat` works out when it is compiled equal those it works out at run time, for the built-in formats and formats of other layouts. |
| `test/pack_reference.cpp` | `pack_biquad()` gives the same bytes as a plain pack written for the test (`test/pack_reference.h`), in double precision with `std::round`, including rounding ties, the edges of the number range and the stability boundary. |
| `test/peak_search.cpp` | `search_peak_gain_db()` finds the same peak as a separately written search in double precision (`test/double_peak_search.h`), within 3e-5 dB, and is never more than 0.01 dB below a dense scan of 4096 steps per octave. The chains include ten narrow boosts and bands up to Q 50. The same checks run on the highest level along the chain (`along` true), against the reference along the chain and a dense scan of the level after each biquad, and on a chain too large for single precision, which the search sweeps in double precision. A refused search gives NaN for both the gain and the frequency. |
| `test/constants.cpp` | The library's mathematical constants are the same doubles as `std::numbers`, bit for bit. |
| `test/edge_inputs.cpp` | About two million impossible or extreme inputs (infinity, NaN, absurd gains, Q and ripple, short buffers, random bit patterns) give `ok` false, 0 or the flat biquad, and never a crash, a hang or a coefficient that is not finite. |
| `test/fast_math.cpp` | Built with `-ffast-math -ffinite-math-only`, library included, NaN and infinity still give `ok` false, because the library reads the bits of the double ([FILTERS.md](FILTERS.md#nan)). |
| `test/octaves.cpp` | The band pass made with `q_from_octaves()` has its -3 dB edges the given number of octaves apart, within 0.5 % for bands up to 1 octave. |
| `test/analog_match.cpp` | The peaking matched to its analog response (`FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED`) has the gain of the analog peak at its centre and at Nyquist, a boost and the cut of the same size cancel, and it is never further from the analog response than the RBJ peak. |
| `test/all_pass_delay.cpp` | The 1st order all pass at the frequency `all_pass_frequency_from_delay()` returns has the phase of the true delay at the chosen frequency, and impossible inputs give 0. |
| `test/response.cpp` | `calculate_gain_db()` equals the transfer function calculated directly in long double complex arithmetic; the Linkwitz transform, the gain biquad and the delay helper match their targets. |
| `test/dac_profiles.cpp` | `design_biquad()` gives, for each filter type on each DAC profile, exactly the formula and Q that [ADDING_A_DAC.md](ADDING_A_DAC.md) lists, with the width converted as [API.md](API.md#design_biquad) says. |
| `test/filter_settings.cpp` | The rules of `FilterSettings`: both `q` and `bandwidth_hz` given is refused for every filter type, the width a filter type takes must be a finite number above 0, a width it does not take is ignored when 0, the gain and the ripple must be finite on every call, and the Chebyshev ripple must be above 0. |
| `test/c_interface.cpp` | The C interface gives the same doubles and bytes as the C++ functions for every filter type. Its calls are made from `test/c_interface_calls.c`, compiled as C99, which also shows the header is valid C. |

### The conventions tool and the library's sine and cosine

`tools/find_conventions` is run on its sample export (`tools/sample_export.csv`) and must find the expected convention
for each filter ([ADDING_A_DAC.md](ADDING_A_DAC.md)).

`test/trig_accuracy.cpp` compares the library's own sin and cos (`src/trig.h`) with the host's over 0 < x <= pi. They
must be within 1 ulp, the smallest step of a double ([FILTERS.md](FILTERS.md#sine-and-cosine)).

### Build options

`test/build_options.cpp` is built with `-DMICRO_DSP_SELECTED_FILTER_TYPES` and no type, then with each filter type on its
own, then with `-DMICRO_DSP_SELECTED_PROFILES` and no profile, each profile on its own, two together, and three
combinations of both selections ([API.md](API.md#build-options)). The test holds its own model of which formula each
filter type gives on each profile, and which formulas a build holds: those of a selected filter type on a selected
profile, and those of a selected filter type that is the same formula on every profile. Every filter type on every
profile must give `ok` true when its formula is built, and `ok` false with the flat biquad when it is not, and a profile of
the caller's own must work for the formulas that are built.

`test/format_option.cpp` is built without a format define, with each of `-DMICRO_DSP_WITH_FORMAT_TI_TAS58XX_EQ`,
`-DMICRO_DSP_WITH_FORMAT_TI_TAS57XX_EQ` and `-DMICRO_DSP_WITH_FORMAT_TI_AIC32X4_EQ`, and with the first and either of
the others. It packs 200,000 random biquads in each of the four built-in
formats and a copy of the TAS58xx EQ format. A format that is built must give the result and bytes of the reference
(`test/pack_reference.h`), and one that is not must give `ok` false and write nothing.

### Compile checks and lint

The following must hold when the library is compiled:

- the headers compile after platform headers that define common names as macros, such as `BIG_ENDIAN` and `PI`;
- a format that is not valid, such as one that names a coefficient twice or has a factor of 3, does not compile;
- a call that leaves its result unused does not compile with `-Werror`.

`test/lint.sh` then runs clang-format and clang-tidy on `src/` and `include/` with ESPHome's configuration. Both
must report nothing.

## Cross-check in Python

`validation/run.sh` checks the designs a second time, in Python and by another route. It is described in
[VALIDATION.md](VALIDATION.md).

## Judging the results

`test/run.sh` prints a heading for each step (`== parity`) and then the step's figures. Its exit status is 0 only when
every step passes, and a step that fails does not stop the run, so one run shows every failure.

- **A passing step** ends with a count of zero failures, for example `range tests: 0 failures`, `parity: 2413152 designs,
  0 beyond the limits`, `pack_biquad against the double precision reference: ... 0 differ`, or `DAC profiles: all checks
  passed`. The run ends with the lint lines, `clang-format: checked` and `clang-tidy: checked`.
- **A failing step** prints one indented line for each failing case, and its count is not zero. The line names the
  inputs and what is wrong, for example `peaking fs 48000 f 20 g -18 q 5 ripple 0.5: the design 0.327 dB from the exact
  filter`. A fault in the library fails many cases (a 5 % error in the peaking filter's Q failed 491,679 checks), so read
  the first lines and the final count. The exit status is then 1. A fault tried this way is the quickest check that the
  tests still detect one.
- **Figures that are not judged.** The timing table and the `kept as literals` line of the constants step are reports.
  They change with the host and the library's version and do not make a step fail.
- **A step that is skipped** says so. The lint step prints `not installed, skipped` when clang-format or clang-tidy is
  missing. A release needs it to have run, so install them and run again.
- **A build error** stops the run at once with the compiler's message, because every warning is an error.
