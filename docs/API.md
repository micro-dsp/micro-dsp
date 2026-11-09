# API

Every public type, constant, function and build option. How each filter and conversion is calculated is in
[FILTERS.md](FILTERS.md).

| Header | Contents |
|---|---|
| `include/micro_dsp.h` | the core: filter design, fixed point, response, transforms (C++17, namespace `micro_dsp`) |
| `include/micro_dsp_formats.h` | the DSP layer: storing a biquad as a DSP's bytes |
| `include/micro_dsp_c.h` | the C interface to both |

Sources to compile: `src/micro_dsp.cpp` and `src/micro_dsp_response.cpp` for the core, `src/micro_dsp_formats.cpp`
for the DSP layer, `src/micro_dsp_c.cpp` for the C interface; `include/` on the include path. ESP-IDF builds use the
component files (`idf_component.yml`, `CMakeLists.txt`). No function allocates memory, and none keeps state between
calls.

## Contents

- [Version](#version)
- [Types](#types): [DacFilter](#dacfilter), [DacProfile](#dacprofile), [FilterFormula](#filterformula),
  [Biquad](#biquad), [ASign](#asign), [FixedCoefficients](#fixedcoefficients), [Scale](#scale), [Overflow](#overflow),
  [FixedBiquad](#fixedbiquad), [ChainPeak](#chainpeak)
- [Design](#design): [design_dac_biquad](#design_dac_biquad), [design_formula_biquad](#design_formula_biquad),
  [q_from_prewarped_bandwidth](#q_from_prewarped_bandwidth), [bandwidth_hz_from_octaves](#bandwidth_hz_from_octaves),
  [q_from_octaves](#q_from_octaves),
  [db_to_linear](#db_to_linear), [gain_biquad](#gain_biquad),
  [all_pass_frequency_for_delay](#all_pass_frequency_for_delay), [linkwitz_transform](#linkwitz_transform)
- [Fixed point](#fixed-point): [to_fixed_biquad](#to_fixed_biquad), [to_fixed_value](#to_fixed_value)
- [Response](#response): [magnitude_db](#magnitude_db), [chain_magnitude_db](#chain_magnitude_db),
  [chain_peak_db](#chain_peak_db)
- [DSP layer](#dsp-layer): [BiquadFormat](#biquadformat), [PackResult](#packresult),
  [packed_biquad_bytes](#packed_biquad_bytes), [pack_biquad](#pack_biquad), [formats](#formats)
- [C interface](#c-interface)
- [Build options](#build-options)

## Version

| Name | Value |
|---|---|
| `MICRO_DSP_VERSION` | macro, the version as a string, for example `"0.1.0"`; the same as `version` in `idf_component.yml` |
| `micro_dsp::VERSION` | `MICRO_DSP_VERSION` as a `const char *` constant |

## Types

There are two levels. A caller names what it wants as a [DacFilter](#dacfilter), and a [DacProfile](#dacprofile) decides
how that DAC calculates it, so the same call gives each DAC its manufacturer's coefficients. Underneath,
[FilterFormula](#filterformula) names one exact published formula, for callers that want that formula on any DAC.

### DacFilter

`enum class DacFilter : uint8_t`: the filters a DAC's tuning tool offers, what a caller asks for. The profile
([DacProfile](#dacprofile)) picks the formula and, where the filter has a fixed alignment, the Q. Inputs of
`design_dac_biquad()`:

| DacFilter | Gain | `q` is | Ripple | Formula: `STANDARD` / `TI_TAS58XX` / `TI_TAS57XX` |
|---|---|---|---|---|
| `FLAT` | | | | b0 = 1, the rest 0 |
| `EQ_Q` | yes | Q | | the profile's `eq_q`: `PEAKING` / `EQUALIZER` / `PEAKING_3DB_FROM_PEAK` |
| `EQ_BANDWIDTH_HZ` | yes | the bandwidth in Hz | | the profile's `eq_bandwidth` and `bandwidth_to_q`: `PEAKING`, Q = f / BW (`STANDARD`); `EQUALIZER`, Q = f / BW (`TI_TAS58XX`); `EQUALIZER`, [prewarped](#q_from_prewarped_bandwidth) (`TI_TAS57XX`) |
| `PEAKING_EQ` | yes | Q | | `PEAKING` on every DAC |
| `LOW_SHELF`, `HIGH_SHELF` | yes | Q | | `LOW_SHELF`, `HIGH_SHELF` on every DAC |
| `BASS_SHELF`, `TREBLE_SHELF` | yes | | | `BASS_SHELF`, `TREBLE_SHELF` with the profile's `shelf_rule`: half gain point (`STANDARD`), beyond 6 dB (`TI_TAS58XX`), from 6 dB (`TI_TAS57XX`) |
| `LOW_PASS`, `HIGH_PASS` | pass band level | Q | | `LOW_PASS`, `HIGH_PASS` |
| `BUTTERWORTH_LOW_PASS_1`, `BUTTERWORTH_HIGH_PASS_1` | pass band level | | | `LOW_PASS_FIRST_ORDER`, `HIGH_PASS_FIRST_ORDER` |
| `BUTTERWORTH_LOW_PASS_2`, `BUTTERWORTH_HIGH_PASS_2` | pass band level | | | `LOW_PASS`, `HIGH_PASS` at the profile's `q_butterworth`: Q = 1/sqrt(2) (`STANDARD`, `TI_TAS58XX`), 0.707 (`TI_TAS57XX`) |
| `LINKWITZ_RILEY_LOW_PASS_2`, `LINKWITZ_RILEY_HIGH_PASS_2` | pass band level | | | `LOW_PASS`, `HIGH_PASS` at `q_linkwitz_riley`: Q = 0.5 |
| `BESSEL_LOW_PASS_2`, `BESSEL_HIGH_PASS_2` | pass band level | | | `LOW_PASS`, `HIGH_PASS` at `q_bessel`: Q = 1/sqrt(3) (`STANDARD`, `TI_TAS58XX`), 0.58 (`TI_TAS57XX`) |
| `CHEBYSHEV_LOW_PASS_2`, `CHEBYSHEV_HIGH_PASS_2` | pass band level | | yes | `LOW_PASS_CHEBYSHEV`, `HIGH_PASS_CHEBYSHEV` |
| `NOTCH`, `BAND_PASS`, `PHASE_SHIFT_2` | | Q | | the profile's `band`: RBJ (`NOTCH_RBJ`, `BAND_PASS_RBJ`, `PHASE_SHIFT_RBJ`) for `STANDARD`; Mitra (`NOTCH`, `BAND_PASS`, `PHASE_SHIFT`) for `TI_TAS58XX` and `TI_TAS57XX` |
| `PHASE_SHIFT_1` | | | | `ALL_PASS_FIRST_ORDER` |

For a notch, band pass or phase shift set by a bandwidth in Hz, pass Q = frequency / bandwidth: that is the Mitra
formulas' own definition and `STANDARD`'s. For a bandwidth in octaves, convert with
[bandwidth_hz_from_octaves](#bandwidth_hz_from_octaves). The values are in this order from 0 (`FLAT` = 0,
`PHASE_SHIFT_1` = 23); new filters are added at the end.

### DacProfile

```cpp
struct DacProfile {
  const char *name;
  PeakFormula eq_q;             // RBJ, ZOLZER or ORFANIDIS: DacFilter::EQ_Q
  PeakFormula eq_bandwidth;     // DacFilter::EQ_BANDWIDTH_HZ
  BandwidthToQ bandwidth_to_q;  // F_OVER_BW or PREWARPED: DacFilter::EQ_BANDWIDTH_HZ
  BandFormula band;             // RBJ or MITRA: DacFilter::NOTCH, BAND_PASS, PHASE_SHIFT_2
  ShelfRule shelf_rule;         // HALF_GAIN, BEYOND_6DB or FROM_6DB: DacFilter::BASS_SHELF, TREBLE_SHELF
  double q_butterworth;
  double q_bessel;
  double q_linkwitz_riley;
};
```

How one DAC family calculates each [DacFilter](#dacfilter): the few ways DACs are known to differ. The other filters are
the same on every DAC. A profile is plain constant data (about 40 bytes, in flash), so a caller can define its own.

| Profile | DACs | Sources |
|---|---|---|
| `STANDARD` | none: the industry conventions (RBJ cookbook), the default | [FILTERS.md](FILTERS.md#how-a-dacs-filters-are-chosen) |
| `TI_TAS58XX` | TAS5805M, TAS5825M | [ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tas58xx-tas5805m-tas5825m) |
| `TI_TAS57XX` | TAS5754M, TAS5756M | [ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tas57xx-tas5754m-tas5756m) |

Each filter of a profile is calculated from the manufacturer's coefficients where they are known, else a reference
implementation's or `STANDARD`'s calculation; ADDING_A_DAC.md gives each filter's source. Those of the last two kinds
can change when the manufacturer's coefficients arrive. The coefficient format a DAC stores is separate: see
[formats](#formats).

### FilterFormula

`enum class FilterFormula : uint8_t`: one exact published formula each, the same on every DAC. Which inputs of
`design_formula_biquad()` each formula uses:

| Formula | Gain | Q | Ripple | Frequency is |
|---|---|---|---|---|
| `ALL_PASS` | | | | not used: always the flat biquad |
| `EQUALIZER` | yes | yes | | the centre; bandwidth f / Q, not prewarped ([details](FILTERS.md#equalizer)) |
| `PEAKING` | yes | yes | | the centre; RBJ cookbook peakingEQ |
| `LOW_SHELF`, `HIGH_SHELF` | yes | yes | | the RBJ cookbook shelf midpoint |
| `LOW_PASS`, `HIGH_PASS` | pass band level | yes | | the corner; Q 1/sqrt(2) Butterworth, 0.5 Linkwitz-Riley |
| `NOTCH`, `BAND_PASS` | | yes | | the centre; bandwidth f / Q; the band pass centred between its band edges |
| `LOW_PASS_CHEBYSHEV`, `HIGH_PASS_CHEBYSHEV` | pass band level | | yes | the ripple band edge |
| `BASS_SHELF`, `TREBLE_SHELF` | yes | | | the half gain point up to +-6 dB, the point 3 dB short of the full gain beyond |
| `LOW_PASS_FIRST_ORDER`, `HIGH_PASS_FIRST_ORDER` | pass band level | | | the -3 dB point |
| `PHASE_SHIFT` | | yes | | -180 degrees; bandwidth f / Q |
| `PEAKING_3DB_FROM_PEAK` | yes | yes | | the centre; Q measured 3 dB back from the peak |
| `NOTCH_RBJ`, `PHASE_SHIFT_RBJ`, `BAND_PASS_RBJ` | | yes | | the centre; Q as the RBJ cookbook defines it |
| `ALL_PASS_FIRST_ORDER` | | | | -90 degrees |

The values are in this order from 0 (`ALL_PASS` = 0, `ALL_PASS_FIRST_ORDER` = 20); new formulas are added at the end.
Sources and conventions: [FILTERS.md](FILTERS.md#conventions).

### Biquad

```cpp
struct Biquad { double b0, b1, b2, a1, a2; };
```

The coefficients of H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2), normalised so a0 = 1. Raw coefficients
from elsewhere can be filled in directly and passed to `to_fixed_biquad()` or `pack_biquad()`.

`ALL_PASS_BIQUAD` is the flat biquad, `{1, 0, 0, 0, 0}`.

### ASign

`enum class ASign : uint8_t { STANDARD, NEGATED }`: the sign a1 and a2 are held in. `STANDARD` is the form above;
`NEGATED` holds -a1 and -a2, the form of the difference equation y = b0 x + b1 x1 + b2 x2 + a1 y1 + a2 y2 that many
libraries use. `design_formula_biquad()` returns, and `to_fixed_biquad()` and `pack_biquad()` take, the form named; the
bytes are the same either way.

### FixedCoefficients

```cpp
struct FixedCoefficients { int32_t b0, b1, b2, a1, a2; };
```

The coefficients in fixed point.

### Scale

`enum class Scale : uint8_t`: the unit `to_fixed_biquad()` and `to_fixed_value()` multiply by before rounding.

| Value | 1.0 is |
|---|---|
| `POWER_OF_TWO` | 2^fraction_bits, the exact fixed point value |
| `FULL_SCALE` | (2^31 - 1) / 2^(31 - fraction_bits), so full scale is exactly `INT32_MAX`; the TAS58xx tool's scaling |

### Overflow

`enum class Overflow : uint8_t`: what `to_fixed_biquad()` does when a coefficient does not fit. Nothing is ever clipped.

| Value | b0, b1 or b2 does not fit | a1 or a2 does not fit |
|---|---|---|
| `SCALE_NUMERATOR` (default) | b0, b1, b2 scaled down together so the largest fits: the shape is kept, the level drops by `numerator_scale` | fails |
| `STRICT` | fails | fails |

### FixedBiquad

```cpp
struct FixedBiquad {
  FixedCoefficients coefficients;  // all 0 when ok is false
  bool ok;  // false: see to_fixed_biquad()
  double numerator_scale;  // the factor b0, b1, b2 were multiplied by to fit; 1.0 when nothing was scaled
};
```

A biquad in fixed point, the result of [to_fixed_biquad](#to_fixed_biquad).

### ChainPeak

```cpp
struct ChainPeak {
  double gain_db;    // the highest gain found
  double frequency;  // where, in Hz
};
```

## Design

### design_dac_biquad

```cpp
Biquad design_dac_biquad(DacFilter filter, double sample_rate, double frequency, double gain_db, double q,
                         const DacProfile &dac = STANDARD, double ripple_db = 0.5);
```

The coefficients of one [DacFilter](#dacfilter) as the DAC calculates it. `q` is a Q, except for `EQ_BANDWIDTH_HZ`,
where it is the bandwidth in Hz; filters with a fixed Q ignore it. The profile turns the filter into a
[FilterFormula](#filterformula) and Q, and the result is that of `design_formula_biquad()` below, with the same
impossible inputs, the same flat biquad for a formula the build leaves out, and the standard form (a1 and a2 not
negated; `pack_biquad()` applies a DSP's signs).

```cpp
// The same request for two DACs: each gets its manufacturer's coefficients
const Biquad eq58 = design_dac_biquad(DacFilter::EQ_Q, 96000.0, 1000.0, 3.0, 1.4, TI_TAS58XX);
const Biquad eq57 = design_dac_biquad(DacFilter::EQ_Q, 48000.0, 1000.0, 3.0, 1.4, TI_TAS57XX);
// Q 0.707, the TAS57xx tool's Butterworth Q
const Biquad hp = design_dac_biquad(DacFilter::BUTTERWORTH_HIGH_PASS_2, 48000.0, 80.0, 0.0, 0.0, TI_TAS57XX);
```

### design_formula_biquad

```cpp
Biquad design_formula_biquad(FilterFormula formula, double sample_rate, double frequency, double gain_db, double q,
                             double ripple_db = 0.5, ASign form = ASign::STANDARD);
```

The coefficients of one biquad by the formula named, with the caller's Q. `sample_rate` and `frequency` in Hz. Inputs a
formula does not use (see
[FilterFormula](#filterformula)) are ignored. `ripple_db`: > 0 puts the ripple peaks at 0 dB, < 0 puts 0 dB at DC (low
pass) or Nyquist (high pass) with the peaks at +|ripple_db|, 0 gives the flat biquad.

Returns the flat biquad for a formula the build leaves out ([build options](#build-options)) and for an impossible
input: a sample rate that is not a finite positive number; a frequency not above 0 and below sample_rate / 2; a gain or
ripple that is not finite; a Q (where used) that is not a finite positive number; for the notch, band pass, phase shift
and `PEAKING_3DB_FROM_PEAK` formulas a half bandwidth w0 / (2 Q) of 90 degrees or more; for `BAND_PASS` a band reaching
below 0 Hz or above sample_rate / 2 (always so below Q 0.5). Narrower limits, such as those a manufacturer's tuning tool
accepts, are the caller's.

```cpp
// 1 kHz, +3 dB, Q 1.4 at 96 kHz
const Biquad b = design_formula_biquad(FilterFormula::PEAKING, 96000.0, 1000.0, 3.0, 1.4);
```

### q_from_prewarped_bandwidth

```cpp
double q_from_prewarped_bandwidth(double bandwidth_hz, double sample_rate, double frequency);
```

The Q for an equalizer bandwidth in Hz measured on the prewarped frequency axis, pi f / (Fs tan(pi BW / Fs)): with it
`FilterFormula::EQUALIZER` has the published, prewarped bandwidth term t = tan(pi BW / Fs)
([equalizer](FILTERS.md#equalizer)). The TAS57xx profile uses it for `EQ_BANDWIDTH_HZ`. 0 for a bandwidth not above 0
or not below sample_rate / 2, or a frequency not above 0.

### bandwidth_hz_from_octaves

```cpp
double bandwidth_hz_from_octaves(double frequency, double octaves);
```

The bandwidth in Hz of a band `octaves` wide centred geometrically on `frequency`: f (2^(N/2) - 2^(-N/2)); 1 octave
about 1 kHz is 707.1 Hz. Q = frequency / that bandwidth is the analog relation 1 / Q = 2 sinh(ln(2) / 2 N), which
most hardware equalizers mean by octaves; for the RBJ cookbook's digital relation use
[q_from_octaves](#q_from_octaves). 0 for a frequency or octaves not above 0.

### q_from_octaves

```cpp
double q_from_octaves(double octaves, double sample_rate, double frequency);
```

The Q for a bandwidth in octaves, for tools that set a filter by octaves ([relation](FILTERS.md#q-from-octaves)). 0 for
octaves not above 0 or a frequency not above 0 and below sample_rate / 2, which `design_formula_biquad()` treats as
impossible too.

### db_to_linear

```cpp
double db_to_linear(double gain_db);
```

10^(gain_db / 20).

### gain_biquad

```cpp
Biquad gain_biquad(double gain_db, bool invert = false);  // inline
```

A biquad that only scales: b0 = 10^(gain_db / 20), negated when `invert`, the rest 0. For a level trim or a polarity
inversion inside a chain of biquads, for example one driver of a crossover against the other.

### all_pass_frequency_for_delay

```cpp
double all_pass_frequency_for_delay(double delay_seconds);  // inline
```

The frequency for `FilterFormula::ALL_PASS_FIRST_ORDER` that delays low frequencies by about `delay_seconds`: 1 / (pi
T). Within 1 % for delays of 6 samples or more, shorter for shorter delays; the delay falls off above about this
frequency ([details](FILTERS.md#gain-and-delay)). The caller checks the result is below sample_rate / 2. 0 for a delay
not above 0, which `design_formula_biquad()` treats as impossible.

### linkwitz_transform

```cpp
Biquad linkwitz_transform(double f0, double q0, double fp, double qp, double sample_rate);
```

The biquad that moves a sealed box's low frequency response from its resonance `f0`, `q0` to a target `fp`, `qp`
([details](FILTERS.md#linkwitz-transform)). The low frequency gain is (f0 / fp)^2; high frequencies are unchanged.
Frequencies in Hz, above 0 and below sample_rate / 2, Qs above 0; anything else gives the flat biquad.

## Fixed point

### to_fixed_biquad

```cpp
FixedBiquad to_fixed_biquad(const Biquad &biquad, uint8_t fraction_bits, bool negate_a = false,
                            Scale scale = Scale::POWER_OF_TWO, Overflow overflow = Overflow::SCALE_NUMERATOR,
                            ASign form = ASign::STANDARD);
```

Every coefficient in signed 32 bit fixed point with `fraction_bits` fraction bits (27 for 5.27), rounded to nearest,
half away from zero. `negate_a` negates a1 and a2 in the result, for DSPs that expect
y = b0 x + b1 x1 + b2 x2 + a1 y1 + a2 y2 (the TAS58xx). `form` says which form `biquad` is in.

Fails (`ok` false, coefficients all 0) when a coefficient is not a number, when a coefficient does not fit under
`overflow`, for more than 31 fraction bits, and when the rounded a1 and a2 give an unstable filter, which rounding can
cause at very low frequencies relative to the sample rate ([details](FILTERS.md#fixed-point)).

```cpp
// TAS58xx: 5.27, a1 and a2 negated, the tool's scaling
const FixedBiquad r = to_fixed_biquad(b, 27, true, Scale::FULL_SCALE);
if (r.ok) {
  // write r.coefficients; r.numerator_scale is below 1.0 when b0, b1, b2 were scaled down to fit
}
```

### to_fixed_value

```cpp
int32_t to_fixed_value(double value, uint8_t fraction_bits, Scale scale = Scale::POWER_OF_TWO);
```

One value in fixed point, rounded to nearest (half away from zero) and saturated to the 32 bit range; NaN gives 0. One
value has no way to report a problem, so this one saturates and treats more than 31 fraction bits as 31.

## Response

These are separate functions and are linked only when called; they use the maths library's `log`.

### magnitude_db

```cpp
double magnitude_db(const Biquad &biquad, double frequency, double sample_rate);
```

The gain of a biquad at a frequency from 0 to sample_rate / 2, in dB, down to -200 dB (at a zero of the response). NaN
for a frequency or sample rate out of range. Accurate at low frequencies ([details](FILTERS.md#magnitude)).

### chain_magnitude_db

```cpp
double chain_magnitude_db(const Biquad *biquads, size_t count, double frequency, double sample_rate);
```

The gain of `count` biquads in series at a frequency, in dB; 0 dB for none. Otherwise as `magnitude_db()`.

### chain_peak_db

```cpp
ChainPeak chain_peak_db(const Biquad *biquads, size_t count, double sample_rate, double f_start, double f_stop,
                        unsigned steps_per_octave = 24);
```

The highest gain of biquads in series from `f_start` to `f_stop` (limited to sample_rate / 2) and where it is: for
example whether a chain of boosts can clip the DSP. A sweep `steps_per_octave` to an octave apart, refined around each
local maximum, finds sharp peaks within about 0.01 dB ([details](FILTERS.md#peak-search)). A chain of up to 16 biquads
that are not flat (b0 = 1, b1 = a1, b2 = a2, which are left out) is swept in single precision (the result still comes
from double precision rescans), a longer one in double. NaN in both for f_start not above 0 or above f_stop, a sample
rate that is not a finite positive number, no steps, or `biquads` null with a `count` above 0.

## DSP layer

`#include "micro_dsp_formats.h"` (it includes `micro_dsp.h`).

### BiquadFormat

How one processing block of a DAC stores a biquad. One constant per block, named `VENDOR_FAMILY_BLOCK`, defined
with the fields below in this order:

```cpp
inline constexpr BiquadFormat EXAMPLE_DAC_EQ{
    "Example DAC", "EQ", 8, 24, Scale::POWER_OF_TWO, 4, Padding::NONE, Endian::LITTLE, Overflow::SCALE_NUMERATOR,
    Biquad{1.0, 1.0, 1.0, -1.0, -1.0},
    {Coefficient::COEFF_B0, Coefficient::COEFF_B1, Coefficient::COEFF_B2, Coefficient::COEFF_A1, Coefficient::COEFF_A2}};
```

| Member (all `const`) | Meaning |
|---|---|
| `const char *chip_family` | for example `"TI TAS58xx (TAS5805M, TAS5825M)"` |
| `const char *processing_block` | the block as the datasheet names it: `"EQ"`, `"bass enhancer"` |
| `uint8_t integer_bits` | including the sign bit: 5 for 5.27, 1 for 1.23 |
| `uint8_t fraction_bits` | 27 for 5.27, 23 for 1.23 |
| `Scale scale` | as [Scale](#scale) |
| `uint8_t coefficient_length_bytes` | bytes per coefficient (up to 8); one biquad is 5 times this |
| `Padding padding` | `NONE`, `BEFORE` or `AFTER`: where the spare bytes (0) go when the number is shorter |
| `Endian endian` | `BIG` or `LITTLE`: each coefficient's byte order |
| `Overflow overflow` | as [Overflow](#overflow), applied to the stored values, after `multiply_by` |
| `Biquad multiply_by` | each coefficient's sign and scaling: 1, -1 (negated), 0.5 (halved) ... |
| `Coefficient write_order[5]` | the order the DAC reads them: `COEFF_B0`, `COEFF_B1`, `COEFF_B2`, `COEFF_A1`, `COEFF_A2` |
| `FormatConstants constants` | what `pack_biquad()` works out from the fields above; the constructor fills it, not the author |

The constructor works out `constants` from the fields: at compile time for a `constexpr` format (the byte layout,
the largest integer and the value of 1.0, and for each factor whether it is a power of two, which `pack_biquad()`
applies to the exponent instead of multiplying). The fields are read only, so the constants always describe them; for
another layout, define another format. A format is valid when its number has 2 to 32 bits with at least 1 integer bit
and fits `coefficient_length_bytes` (up to 8; equal to it with no padding), `write_order` names each of the five
coefficients once, and every factor in `multiply_by` is a finite number other than 0. A `constexpr` format that is not
valid does not compile. A format built at run time (from configuration, say) works the same: its constructor works
the constants out once, and `pack_biquad()` fails every call if it is not valid.

`pack_biquad()` rounds in integer arithmetic on the bits of each scaled value, so a coefficient costs one software
multiplication on a chip without double precision hardware (the FULL_SCALE unit; none for a POWER_OF_TWO format
whose factors are powers of two); the rounded filter's stability test is in integers for factors of 1, -1, 0.5 and
-0.5.

Adding a DAC: [ADDING_A_DAC.md](ADDING_A_DAC.md).

### PackResult

```cpp
struct PackResult {
  bool ok;                 // false: nothing is written
  double numerator_scale;  // the factor b0, b1, b2 were multiplied by to fit; 1.0 otherwise
  uint8_t bytes;           // bytes written: 5 x coefficient_length_bytes
};
```

### packed_biquad_bytes

```cpp
constexpr uint8_t packed_biquad_bytes(const BiquadFormat &format);
```

The bytes one biquad takes in the format. `MAX_PACKED_BIQUAD_BYTES` (40) is the largest any format can need.

### pack_biquad

```cpp
PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, uint8_t *out, ASign form = ASign::STANDARD);
```

Stores a biquad in the format: `multiply_by`, fixed point, `write_order`, padding and byte order. `out` holds
`packed_biquad_bytes(format)` bytes. Fails as [to_fixed_biquad](#to_fixed_biquad-for-a-biquad) does, writing nothing.

```cpp
// 1 kHz, +3 dB, Q 1.4, as the TAS58xx tool's Equalizer
const Biquad b = design_formula_biquad(FilterFormula::EQUALIZER, 96000.0, 1000.0, 3.0, 1.4);
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult r = pack_biquad(TI_TAS58XX_EQ, b, bytes);  // 20 bytes
```

### Formats

| Constant | DAC, block | Stored |
|---|---|---|
| `TI_TAS58XX_EQ` | TI TAS5805M, TAS5825M: the EQ biquads | 5.27, full scale (2^31 - 1) / 16; b0 b1 b2 -a1 -a2; 4 bytes, big endian |
| `TI_TAS57XX_EQ` | TI TAS5754M, TAS5756M: the EQ biquads | 1.23 in the top 3 bytes of 4, big endian; b0, b1 / 2, b2, -a1 / 2, -a2 |
| `TI_TAS57XX_BASS_ENHANCER` | TI TAS5754M, TAS5756M: the bass enhancer's biquads | as the EQ; order -a1 / 2, -a2, b0 / 2, b1 / 4, b2 / 2 |

Sources: [FILTERS.md](FILTERS.md#formats).

## C interface

`#include "micro_dsp_c.h"` and compile `src/micro_dsp_c.cpp`. Each C++ function has a C function of the same name with a
`micro_dsp_` prefix, the same arguments and results, and no default arguments; the structs pass by pointer.

| C++ | C |
|---|---|
| `FilterFormula::EQUALIZER` ... | `MICRO_DSP_FILTER_FORMULA_EQUALIZER` ... (`micro_dsp_filter_formula`, the same values) |
| `DacFilter::EQ_Q` ... | `MICRO_DSP_DAC_FILTER_EQ_Q` ... (`micro_dsp_dac_filter`, the same values) |
| `STANDARD`, `TI_TAS58XX`, `TI_TAS57XX` | `micro_dsp_standard`, `micro_dsp_ti_tas58xx`, `micro_dsp_ti_tas57xx` (`const micro_dsp_dac_profile *` handles; profiles are defined in C++) |
| `design_dac_biquad()` | `micro_dsp_design_dac_biquad()` (a NULL profile is `STANDARD`) |
| `q_from_prewarped_bandwidth()`, `bandwidth_hz_from_octaves()` | `micro_dsp_q_from_prewarped_bandwidth()`, `micro_dsp_bandwidth_hz_from_octaves()` |
| `Biquad`, `FixedCoefficients`, `FixedBiquad` | `micro_dsp_biquad`, `micro_dsp_fixed_coefficients`, `micro_dsp_fixed_biquad` |
| `ChainPeak`, `PackResult` | `micro_dsp_chain_peak`, `micro_dsp_pack_result` |
| `Scale::POWER_OF_TWO`, `FULL_SCALE` | `MICRO_DSP_POWER_OF_TWO`, `MICRO_DSP_FULL_SCALE` |
| `Overflow::SCALE_NUMERATOR`, `STRICT` | `MICRO_DSP_SCALE_NUMERATOR`, `MICRO_DSP_STRICT` |
| `ASign::STANDARD`, `NEGATED` | `MICRO_DSP_A_STANDARD`, `MICRO_DSP_A_NEGATED` |
| `VERSION` | `micro_dsp_version()` |
| `design_formula_biquad()` | `micro_dsp_design_formula_biquad()` |
| `to_fixed_biquad()` | `micro_dsp_to_fixed_biquad()` |
| `to_fixed_value()` | `micro_dsp_to_fixed_value()` |
| `db_to_linear()`, `q_from_octaves()` | `micro_dsp_db_to_linear()`, `micro_dsp_q_from_octaves()` |
| `gain_biquad()`, `all_pass_frequency_for_delay()` | `micro_dsp_gain_biquad()`, `micro_dsp_all_pass_frequency_for_delay()` |
| `linkwitz_transform()` | `micro_dsp_linkwitz_transform()` |
| `magnitude_db()`, `chain_magnitude_db()`, `chain_peak_db()` | `micro_dsp_magnitude_db()`, `micro_dsp_chain_magnitude_db()`, `micro_dsp_chain_peak_db()` |
| `TI_TAS58XX_EQ`, `TI_TAS57XX_EQ`, `TI_TAS57XX_BASS_ENHANCER` | `micro_dsp_ti_tas58xx_eq`, `micro_dsp_ti_tas57xx_eq`, `micro_dsp_ti_tas57xx_bass_enhancer` (`const micro_dsp_format *` handles; formats are defined in C++) |
| `MAX_PACKED_BIQUAD_BYTES` | `MICRO_DSP_MAX_PACKED_BIQUAD_BYTES` (an enum, so a constant in C) |
| `packed_biquad_bytes()`, `pack_biquad()` | `micro_dsp_packed_biquad_bytes()`, `micro_dsp_pack_biquad()` |

```c
#include "micro_dsp_c.h"

micro_dsp_biquad b = micro_dsp_design_formula_biquad(MICRO_DSP_FILTER_FORMULA_EQUALIZER, 96000.0, 1000.0, 3.0, 1.4,
                                                     0.5, MICRO_DSP_A_STANDARD);
uint8_t bytes[MICRO_DSP_MAX_PACKED_BIQUAD_BYTES];
micro_dsp_pack_result r = micro_dsp_pack_biquad(micro_dsp_ti_tas58xx_eq, &b, bytes, MICRO_DSP_A_STANDARD);
```

## Build options

| Define | Effect |
|---|---|
| `MICRO_DSP_SELECTED_FORMULAS` | build only the filter formulas selected below; the others give the flat biquad, also through a [DacFilter](#dacfilter) that maps to them |
| `MICRO_DSP_WITH_<NAME>` | with `MICRO_DSP_SELECTED_FORMULAS`: build this formula (`<NAME>` as in `FilterFormula`, for example `MICRO_DSP_WITH_EQUALIZER`) |

Without `MICRO_DSP_SELECTED_FORMULAS` every formula is built. Pass them as build flags, for example from ESPHome code
generation `cg.add_build_flag("-DMICRO_DSP_WITH_EQUALIZER")` (`cg.add_define()` writes ESPHome's `defines.h`, which the
library does not include). On an ESP32 the library is about 9.0 KB with every type, 5.2 KB with the equalizer, low and
high shelf and low and high pass, 4.2 KB with the equalizer alone ([details](FILTERS.md#build-options)).
