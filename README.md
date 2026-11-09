# micro-dsp

**Status: preview, open for review** before it is published to the ESP Component Registry; feedback is welcome as
an issue.

Designs EQ biquad filter coefficients for DACs and DSPs: from a filter type, frequency, gain and Q to the five
coefficients of a biquad, in double precision, with conversion to fixed point. It does not process audio.

Its conventions match the manufacturer's tuning software for TAS58xx coefficient for coefficient (checked against
reference coefficients), so it suits TI amplifiers such as the TAS5805M and TAS5825M, and it is kept generic for other
devices.

Every type, function and build option is in [docs/API.md](docs/API.md); the formulas, sources and conventions
behind them in [docs/FILTERS.md](docs/FILTERS.md).

## Filter types

| Type | Gain | Q | Notes |
|---|---|---|---|
| `EQUALIZER` | yes | yes | "Equalizer (Q Factor)" in the manufacturer's tuning software for TAS58xx |
| `PEAKING` | yes | yes | RBJ cookbook peakingEQ |
| `LOW_SHELF`, `HIGH_SHELF` | yes | yes | RBJ cookbook |
| `BASS_SHELF`, `TREBLE_SHELF` | yes | no | RBJ cookbook shelf at Q 1/sqrt(2); the frequency is the half gain point up to +-6 dB and the point 3 dB short of the full gain beyond ("Bass Shelf" / "Treble Shelf" in the manufacturer's tuning software for TAS58xx) |
| `LOW_PASS`, `HIGH_PASS` | yes, pass band level | yes | Q 0.707 is Butterworth, Q 0.5 is Linkwitz-Riley (LR2); two in series at Q 0.707 give LR4 |
| `LOW_PASS_CHEBYSHEV`, `HIGH_PASS_CHEBYSHEV` | yes, pass band level | no (`ripple_db` instead, default 0.5 dB) | 2nd order Chebyshev type I; the frequency is the ripple band edge |
| `LOW_PASS_FIRST_ORDER`, `HIGH_PASS_FIRST_ORDER` | yes, pass band level | no | 1st order Butterworth (6 dB per octave), -3 dB at the frequency |
| `NOTCH`, `BAND_PASS` | no | yes | bandwidth = frequency / Q |
| `PHASE_SHIFT` | no | yes | 2nd order all pass, -180 degrees at the frequency; bandwidth = frequency / Q |
| `PEAKING_3DB_FROM_PEAK` | yes | yes | Orfanidis peaking filter with Q measured 3 dB back from the peak (half power below 3 dB of gain), as the TI TAS57xx tool |
| `NOTCH_RBJ`, `PHASE_SHIFT_RBJ`, `BAND_PASS_RBJ` | no | yes | RBJ cookbook notch, APF and BPF (0 dB peak, not centred) |
| `ALL_PASS_FIRST_ORDER` | no | no | 1st order all pass, -90 degrees at the frequency |
| `ALL_PASS` | no | no | flat |

Every type above up to Phase Shift equals the output of the manufacturer's tuning software for TAS58xx byte for byte;
`PEAKING_3DB_FROM_PEAK` equals the manufacturer's tuning software for TAS57xx (its logs for TAS5754M); the RBJ notch,
all pass and band pass and the 1st order all pass follow their published formulas. For the notch, band pass, phase shift
and `PEAKING_3DB_FROM_PEAK`, a half bandwidth w0 / (2 Q) of 90 degrees or more (a band wider than everything up to
Nyquist) is an impossible input and gives the flat biquad.

## Example

```cpp
#include "micro_dsp.h"

using namespace micro_dsp;

// 1 kHz, +3 dB, Q 1.4 at 96 kHz
const Biquad biquad = design_formula_biquad(FilterFormula::PEAKING, 96000.0, 1000.0, 3.0, 1.4);

// TAS58xx: 5.27 fixed point, a1 and a2 negated, scaled as the manufacturer's tuning software does
const FixedBiquad result = to_fixed_biquad(biquad, 27, true, Scale::FULL_SCALE);
if (result.ok) {
  // write result.coefficients; result.numerator_scale is below 1.0 when b0, b1, b2 were scaled down to fit
}
```

## Ranges

Every type is stable and correct from 5 Hz to 20 kHz at 32 to 192 kHz, gains +-24 dB and Q 0.1 to 20. An impossible
input gives the flat biquad: a rate, gain, ripple or Q that is not a finite number, a frequency not between 0 and
Nyquist, a band wider than everything up to Nyquist (notch, band pass, phase shift, 3 dB peaking), or a centred band
pass reaching below 0 Hz or above Nyquist. Fixed point rounding limits the low end: at low frequencies relative to the
sample rate a coarse format can no longer place the poles accurately; see [docs/FILTERS.md](docs/FILTERS.md#ranges) for
how low each type stays within 0.1 dB in 5.27 and 1.23.

## Straight to a DSP's bytes

`micro_dsp_formats.h` stores a biquad as the bytes a DSP holds: its number format, signs, scaling, order and byte
order.

```cpp
#include "micro_dsp_formats.h"

// 1 kHz, +3 dB, Q 1.4, as the TAS58xx's manufacturer calculates its equalizer
const Biquad b = design_dac_biquad(DacFilter::EQ_Q, 96000.0, 1000.0, 3.0, 1.4, TI_TAS58XX);
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult r = pack_biquad(TI_TAS58XX_EQ, b, bytes);  // 20 bytes for the TAS58xx
```

| Format | DSP |
|---|---|
| `TI_TAS58XX_EQ` | TI TAS5805M, TAS5825M: the EQ biquads |
| `TI_TAS57XX_EQ` | TI TAS5754M, TAS5756M: the EQ biquads |
| `TI_TAS57XX_BASS_ENHANCER` | TI TAS5754M, TAS5756M: the bass enhancer's biquads |

## Filters by DAC

A caller can also ask for a `DacFilter` (an equalizer by Q or by bandwidth, a Butterworth, Bessel or Linkwitz-Riley
low pass, a bass shelf, ...) and pass a DAC profile, which calculates it the way that DAC's manufacturer does:

| Profile | DACs |
|---|---|
| `STANDARD` (the default) | industry conventions (RBJ cookbook) |
| `TI_TAS58XX` | TI TAS5805M, TAS5825M |
| `TI_TAS57XX` | TI TAS5754M, TAS5756M |

Each profile's filters, their sources and the limits each tool accepts are in
[docs/ADDING_A_DAC.md](docs/ADDING_A_DAC.md); applying the limits is the caller's. `bandwidth_hz_from_octaves()` and
`q_from_octaves()` convert a bandwidth in octaves. Adding a DAC is adding a format constant and a profile, which
`tools/find_conventions` works out from the tool's own coefficients.

## When a coefficient does not fit

| `Overflow` | b0, b1 or b2 does not fit | a1 or a2 does not fit |
|---|---|---|
| `SCALE_NUMERATOR` (default) | b0, b1, b2 scaled down together so the largest fits: the shape is kept, the level drops by `numerator_scale` (make it up elsewhere, for example with a later gain stage, or log it) | fails |
| `STRICT` | fails | fails |

Failing sets `ok` to false and gives no words. Nothing is ever clipped: clipping one coefficient changes the filter's
shape or makes it unstable. A coefficient that is not a number also fails, and so does a filter whose rounded a1 and
a2 would be unstable (rounding can do that at very low frequencies relative to the sample rate), so an unstable filter
never reaches the DSP.

## Other storage conventions

`design_formula_biquad()` returns the textbook form, normalised so a0 = 1: H(z) = (b0 + b1 z^-1 + b2 z^-2) /
(1 + a1 z^-1 + a2 z^-2). How a DSP stores the coefficients (signs, scaling, order, number format) is its storage
convention; every one is a constant multiple of this form, applied before packing. For example:

- a1 and a2 negated (y = b0 x + b1 x1 + b2 x2 + a1 y1 + a2 y2): `to_fixed_biquad(..., negate_a = true)`
- b1 and a1 stored halved (to keep every value within plus or minus 1): halve them in the `Biquad`, then pack
- a different unit of 1: `Scale`, or multiply the `Biquad` before packing

## Left to the caller

- Polarity inversion: negate b0, b1 and b2 of the `Biquad` before packing (exact in double precision).
- Raw coefficients from elsewhere: fill a `Biquad` (a0 = 1) and pass it to `to_fixed_biquad()` or `pack_biquad()`; no
  `design_formula_biquad()` call is needed.
- Bypass: `FilterFormula::ALL_PASS`, or `ALL_PASS_BIQUAD` directly.

## Code that holds a1 and a2 negated

Many libraries hold a biquad as b0, b1, b2, -a1, -a2, the form the DSP's difference equation y = b0 x + b1 x1 + b2 x2 +
a1 y1 + a2 y2 uses. `ASign::NEGATED` lets such code keep its form: `design_formula_biquad(..., ASign::NEGATED)` returns
it, and `pack_biquad(..., ASign::NEGATED)` and `to_fixed_biquad(..., ASign::NEGATED)` take it, giving exactly the bytes
of the standard form (the stability check is made on the standard form either way). In C: `MICRO_DSP_A_NEGATED`. The
default, `ASign::STANDARD`, is the form above.

## Response, headroom, the Linkwitz transform and crossover helpers

- `magnitude_db(biquad, frequency, sample_rate)`: a biquad's gain at a frequency, in dB (the RBJ cookbook's form in
  sin^2(w / 2), accurate at low frequencies).
- `chain_magnitude_db(biquads, count, frequency, sample_rate)`: the gain of biquads in series, for a response curve or
  a comparison with a measurement.
- `chain_peak_db(biquads, count, sample_rate, f_start, f_stop, steps_per_octave = 24)`: the highest gain of a chain
  over a range and where it is, for example whether boosts can clip the DSP. A sweep finds each local maximum and
  scans around it with finer steps, so sharp peaks (high Q, or near Nyquist) are found within about 0.01 dB, not
  read several dB low as a plain sweep reads them.
- `linkwitz_transform(f0, q0, fp, qp, sample_rate)`: the biquad that moves a sealed box's resonance f0, q0 to fp, qp
  (S. Linkwitz); the low frequency gain is (f0 / fp)^2.

- `gain_biquad(gain_db, invert = false)`: a biquad that only scales (b0 = 10^(gain_db / 20), negated for polarity),
  for a driver's level trim and polarity in a chain.
- `all_pass_frequency_for_delay(seconds)`: the frequency for `ALL_PASS_FIRST_ORDER` that delays low frequencies by
  about that time (1 / (pi T); within 1 % for delays of 6 samples or more), for a driver's time alignment. An all pass
  is not a true delay: the delay falls off above about that frequency.

These are separate functions, not filter types, and are linked only when called. The response functions use the
maths library's `log` as well (10 log10(x) is worked out as (10 / ln 10) ln(x)).

## Using it

- ESP-IDF: add it as a component (`idf_component.yml`, `CMakeLists.txt`).
- Other builds: compile `src/micro_dsp.cpp` and `src/micro_dsp_response.cpp` with `include/` on the include path
  (C++17).
- The DSP layer: also compile `src/micro_dsp_formats.cpp`.
- From C: include `micro_dsp_c.h` and also compile `src/micro_dsp_c.cpp` (and the DSP layer). Each C++ function has a C
  function of the same name with a `micro_dsp_` prefix (`micro_dsp_design_formula_biquad()`,
  `micro_dsp_to_fixed_biquad()`), with the same arguments and results. C++ callers link it only if they call it.

- Smaller builds: every filter type is built by default. A build whose filter types are known when it is compiled (set
  in a configuration file, not chosen at run time) can build only those: define `MICRO_DSP_SELECTED_FORMULAS` and one
  `MICRO_DSP_WITH_<NAME>` per type, with the `FilterFormula` name (`MICRO_DSP_WITH_EQUALIZER`,
  `MICRO_DSP_WITH_LOW_SHELF` ...). Types not selected are left out of the code and give the flat biquad. Pass them as
  build flags, for example from ESPHome code generation `cg.add_build_flag("-DMICRO_DSP_WITH_EQUALIZER")` (the library
  takes its options from the compiler's flags; `cg.add_define()` writes ESPHome's `defines.h`). On an ESP32 the library
  is about 9.0 KB with every type, 5.2 KB with the equalizer, low and high shelf and low and high pass (using only exp
  from the maths library), 4.2 KB with the equalizer alone.

Double precision is used throughout; float cannot hold 27 fraction bits. The library has its own sin and cos for
its range of angles (fdlibm's, in `src/trig.h`), so from the maths library it uses only exp and sqrt (and log in the
response functions).

## Sources

Written from published formulas: R. Bristow-Johnson's Audio EQ Cookbook, U. Zolzer's *DAFX*, S. K. Mitra's *Digital
Signal Processing*, S. J. Orfanidis's *Introduction to Signal Processing* (the 3 dB peaking filter and the Chebyshev
filters) and A. G. Constantinides (1970); the bass and treble shelves are derived from the cookbook shelf (see
[docs/FILTERS.md](docs/FILTERS.md)). The exports of the manufacturer's tuning software are used only as test
references.

## Licence

MIT, see [LICENSE](LICENSE). `src/trig.h` contains code from fdlibm, Copyright (C) 1993 by Sun Microsystems, Inc.,
used under its notice (kept in that file), which permits use, copying, modification and distribution.

## Trademarks

Texas Instruments and TI are trademarks of Texas Instruments Incorporated; TAS5805M, TAS5825M, TAS5754M and TAS5756M
are its products. They are named only to describe compatibility. This project is not affiliated with or endorsed by
Texas Instruments.
