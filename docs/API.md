# API

This document describes every public type, constant, function and build option of micro-dsp. How each filter and
conversion is calculated is described in [FILTERS.md](FILTERS.md).

The docs use these terms:

- **DAC**: the chip, named by its part number, for example the TAS5805M. Some of these chips are amplifiers with a DAC
  and a built in DSP. The docs call the whole chip the DAC. For example, a DAC's conventions are held in its DAC
  profile, which `design_biquad()` uses.
- **DSP**: the processor that processes the audio with the biquads, usually built into the DAC. For example, a DSP's
  biquad format says how it holds a biquad, and `pack_biquad()` uses the biquad format to pack the biquads correctly for
  the DSP.
- The **DAC's DSP**: the DSP of a particular DAC. The docs use it where the two meet: the biquad bytes are written to
  the DAC, for example over I2C, and go into its DSP's coefficient memory.

The table lists the headers and what each one holds:

| Header | Contents |
|---|---|
| `include/micro_dsp.h` | the core: filter design, fixed point, response and transforms (C++20, namespace `micro_dsp`) |
| `include/micro_dsp_formats.h` | the DSP layer: storing a biquad as the bytes a DSP holds |
| `include/micro_dsp_c.h` | the C interface to both |
| `include/micro_dsp_biquad.h` | the `Biquad` and `FilterSettings` types, shared by C and C++ (included by the others) |
| `include/micro_dsp_version.h` | `MICRO_DSP_VERSION` (included by the others) |

The core is compiled from `src/micro_dsp.cpp` and `src/micro_dsp_response.cpp`. The DSP layer also needs
`src/micro_dsp_formats.cpp`, and the C interface also needs `src/micro_dsp_c.cpp`. `include/` goes on the include path.
ESP-IDF builds use the component files (`idf_component.yml`, `CMakeLists.txt`).

No function allocates memory, no function keeps state between calls, and no function throws (`noexcept`). Every result
type is `[[nodiscard]]`, so a call that ignores its result draws a compiler warning.

Every function takes its arguments in the same order:

1. the sample rate, in every function that takes one;
2. the target: the DAC profile or the biquad format;
3. what is designed, converted, measured or packed, then its values;
4. inputs that are rarely needed, which have default values;
5. the output buffer, in `pack_biquad()`, the only function that writes into an argument.

## Contents

- [Version](#version)
- [Types](#types): [FilterType](#filtertype), [FilterSettings](#filtersettings), [DacProfile](#dacprofile),
  [Biquad](#biquad), [ASign](#asign), [Scale](#scale), [Overflow](#overflow), [DesignResult](#designresult),
  [PeakResult](#peakresult)
- [Design](#design): [design_biquad](#design_biquad), [design_gain_biquad](#design_gain_biquad),
  [design_linkwitz_transform](#design_linkwitz_transform)
- [Helpers](#helpers): [bandwidth_hz_from_octaves](#bandwidth_hz_from_octaves), [q_from_octaves](#q_from_octaves),
  [all_pass_frequency_from_delay](#all_pass_frequency_from_delay)
- [Single values](#single-values): [db_to_linear](#db_to_linear), [to_fixed_word](#to_fixed_word)
- [Response](#response): [calculate_gain_db](#calculate_gain_db), [search_peak_gain_db](#search_peak_gain_db),
  [peak_search_fits](#peak_search_fits)
- [DSP layer](#dsp-layer): [BiquadFormat](#biquadformat), [PackResult](#packresult),
  [pack_biquad](#pack_biquad), [biquad formats](#biquad-formats)
- [C interface](#c-interface)
- [Build options](#build-options)
- [Tasks, interrupts and stack](#tasks-interrupts-and-stack)

## Version

The table describes the version macro:

| Name | Value |
|---|---|
| `MICRO_DSP_VERSION` | a macro in `include/micro_dsp_version.h` (valid as C and C++) that holds the version as a string, for example `"0.5.0"`; it is the same as `version` in `idf_component.yml` |

## Types

A caller names the filter it wants as a [FilterType](#filtertype) and gives its values in
[FilterSettings](#filtersettings). A [DacProfile](#dacprofile) says how each filter applies its bandwidth or frequency
on one DAC family, so that the biquads match the output of the manufacturer's tuning software for that DAC.
`STANDARD_PROFILE` holds the industry conventions (RBJ cookbook) for callers that design for no particular DAC.

Every enumeration value starts with its enumeration's name, as ESPHome requires: platform headers define common names
such as `NONE` or `SUCCESS` as macros. Examples are `FilterType::FILTER_TYPE_EQUALIZER_BY_Q`,
`EqualizerFormula::EQUALIZER_FORMULA_RBJ` and `Padding::PADDING_NONE`. Tables and comments that name the enumeration
leave the prefix out.

### FilterType

`enum class FilterType : uint8_t` names a filter as a DAC's tuning software offers it. It is what a caller passes to
`design_biquad()`. The profile ([DacProfile](#dacprofile)) picks the formula and, where the filter has a fixed
alignment, the Q.

Each filter takes one kind of width input: a Q (`q`), a bandwidth in Hz (`bandwidth_hz`), or neither. The table lists
each `FilterType`, which of the settings it uses, what its frequency is, and the formula each profile gives. In the last
column a single formula applies to every profile, and three formulas apply to `STANDARD_PROFILE`, `TI_TAS58XX_PROFILE`
and `TI_TAS57XX_PROFILE` in that order. `TI_AIC3XXX_PROFILE` gives the same as `TI_TAS57XX_PROFILE`, except
`EQUALIZER_BY_Q`, which is RBJ peakingEQ, and `TI_PCM512X_PROFILE` gives the same as `TI_AIC3XXX_PROFILE`. The formulas
and their sources are in [FILTERS.md](FILTERS.md#conventions).

| `FilterType::FILTER_TYPE_` | `gain_db` | Width | `ripple_db` | Frequency is | Formula: `STANDARD_PROFILE` / `TI_TAS58XX_PROFILE` / `TI_TAS57XX_PROFILE` |
|---|---|---|---|---|---|
| `EQUALIZER_BY_Q` | gain at the centre | `q` | | the centre | the profile's `equalizer_by_q`: RBJ peakingEQ / Zolzer / Orfanidis |
| `EQUALIZER_BY_BANDWIDTH` | gain at the centre | `bandwidth_hz` | | the centre | the profile's `equalizer_by_bandwidth`, with the Q from its `bandwidth_to_q`: RBJ peakingEQ, Q = f / BW / Zolzer, Q = f / BW / Zolzer, Q from the prewarped bandwidth |
| `PEAKING_EQ` | gain at the centre | `q` | | the centre | RBJ peakingEQ on every profile |
| `BASS_SHELF`, `TREBLE_SHELF` | gain on the shelf | | | placed by the profile's `shelf_rule` | RBJ shelf at Q 1/sqrt(2) with the frequency at: the half gain point / beyond 6 dB / from 6 dB ([details](FILTERS.md#bass-and-treble-shelf)) |
| `LOW_SHELF`, `HIGH_SHELF` | gain on the shelf | `q` | | the RBJ cookbook shelf midpoint | RBJ cookbook shelf on every profile |
| `BUTTERWORTH_LOW_PASS_1`, `BUTTERWORTH_HIGH_PASS_1` | gain in the pass band | | | the -3 dB point | 1st order Butterworth on every profile |
| `VARIABLE_Q_LOW_PASS_2`, `VARIABLE_Q_HIGH_PASS_2` | gain in the pass band | `q` | | the corner | RBJ cookbook LPF / HPF on every profile |
| `BUTTERWORTH_LOW_PASS_2`, `BUTTERWORTH_HIGH_PASS_2` | gain in the pass band | | | the corner | RBJ cookbook LPF / HPF at the profile's `q_butterworth`: Q = 1/sqrt(2) / 1/sqrt(2) / 0.707 |
| `LINKWITZ_RILEY_LOW_PASS_2`, `LINKWITZ_RILEY_HIGH_PASS_2` | gain in the pass band | | | the corner | RBJ cookbook LPF / HPF at Q = 0.5 on every profile |
| `BESSEL_LOW_PASS_2`, `BESSEL_HIGH_PASS_2` | gain in the pass band | | | the corner | RBJ cookbook LPF / HPF at `q_bessel`: Q = 1/sqrt(3) / 1/sqrt(3) / 0.58 |
| `CHEBYSHEV_LOW_PASS_2`, `CHEBYSHEV_HIGH_PASS_2` | gain in the pass band | | yes | the ripple band edge | 2nd order Chebyshev type I on every profile ([the Chebyshev pass band](#the-chebyshev-pass-band)) |
| `NOTCH`, `BAND_PASS` | | `bandwidth_hz` | | the centre | Q = f / BW on every profile; the profile's `band_formula`: RBJ / Mitra / Mitra |
| `ALL_PASS_1` | | | | the -90 degree point | 1st order all pass on every profile |
| `ALL_PASS_2` | | `bandwidth_hz` | | the -180 degree point | Q = f / BW on every profile; the profile's `band_formula`: RBJ / Mitra / Mitra |

For a bandwidth in octaves, convert it with [bandwidth_hz_from_octaves](#bandwidth_hz_from_octaves) first.

The flat biquad and a gain are not filter types: they are the constant `FLAT_BIQUAD` ([Biquad](#biquad)) and
[design_gain_biquad](#design_gain_biquad).

The values are numbered in the order of the table from 0 (`FILTER_TYPE_EQUALIZER_BY_Q` = 0,
`FILTER_TYPE_ALL_PASS_2` = 22). The order groups the filters by what they do: a new filter goes in its group, so
while the version is 0.x the numbers can change. A value outside that range gives `ok` false.

### FilterSettings

```cpp
struct FilterSettings {       // micro_dsp::FilterSettings, the same struct as C's micro_dsp_filter_settings
  double gain_db = 0.0;       // the gain the filter applies (where: the FilterType table)
  double q = 0.0;             // a Q; 0 is not given
  double bandwidth_hz = 0.0;  // a bandwidth in Hz; 0 is not given
  double ripple_db = 0.5;     // the Chebyshev ripple
};
```

`FilterSettings` holds a filter's values other than its frequency. Each field means one thing: `q` is always a Q,
`bandwidth_hz` always a bandwidth in Hz, and `ripple_db` always the Chebyshev ripple. The [FilterType](#filtertype)
table says which fields each filter uses. A caller writes only the fields it gives, in the order above, with designated
initializers:

```cpp
const FilterSettings eq{.gain_db = 3.0, .q = 1.4};
const FilterSettings notch{.bandwidth_hz = 200.0};
```

The rules for the fields are as follows:

- **`gain_db`** is the gain the filter applies: at the centre for an equalizer, on the shelf for a shelf, and in the
  pass band (the frequencies it lets through) for a low or high pass. It is not used by the notch, the band pass and
  the all passes. It must be a finite number on every call, so the same
  settings can pass one gain for every filter.
- **`q` and `bandwidth_hz`** are the two kinds of width. A filter uses one of them or neither. The one it uses must be a
  finite number above 0: 0, the default, means not given, and gives `ok` false. Giving both (both not 0) gives `ok`
  false for every filter, even one that uses neither, so a caller learns that the settings conflict. A width the filter
  does not use is otherwise not checked.
- **`ripple_db`** is used only by the Chebyshev pair, where it must be above 0 (default 0.5 dB). It must be a finite
  number on every call.

### DacProfile

```cpp
struct DacProfile {  // micro_dsp::DacProfile, the same struct as C's micro_dsp_dac_profile
  EqualizerFormula equalizer_by_q;          // RBJ, ZOLZER or ORFANIDIS, for EQUALIZER_BY_Q
  EqualizerFormula equalizer_by_bandwidth;  // RBJ, ZOLZER or ORFANIDIS, for EQUALIZER_BY_BANDWIDTH
  BandwidthToQ bandwidth_to_q;              // F_OVER_BW or PREWARPED, for EQUALIZER_BY_BANDWIDTH
  BandFormula band_formula;                 // RBJ or MITRA, for NOTCH, BAND_PASS, ALL_PASS_2
  ShelfRule shelf_rule;                     // HALF_GAIN, BEYOND_6DB or FROM_6DB, for BASS_SHELF, TREBLE_SHELF
  double q_butterworth;
  double q_bessel;
  uint32_t validated_types = 0;             // the filter types confirmed on this DAC, as filter_type_mask() makes them
};
```

A profile holds the conventions used for one DAC family, for each [FilterType](#filtertype) where DAC families are
known to differ. The other filters are the same on every DAC. Its five choices are enumerations:

```cpp
enum class EqualizerFormula : uint8_t {
  EQUALIZER_FORMULA_RBJ,             // RBJ cookbook peakingEQ: band edges at half the gain in dB
  EQUALIZER_FORMULA_ZOLZER,          // Zolzer: band edges at the mean of the powers at 0 dB and the peak
  EQUALIZER_FORMULA_ORFANIDIS,       // Orfanidis: band edges 3 dB below the peak
};
enum class BandwidthToQ : uint8_t {
  BANDWIDTH_TO_Q_F_OVER_BW,  // Q = frequency / bandwidth
  BANDWIDTH_TO_Q_PREWARPED,  // the bandwidth measured on the prewarped frequency axis
};
enum class BandFormula : uint8_t {
  BAND_FORMULA_RBJ,    // RBJ cookbook notch, BPF and APF
  BAND_FORMULA_MITRA,  // Mitra: bandwidth f / Q, the band pass centred between its band edges
};
enum class ShelfRule : uint8_t {
  SHELF_RULE_HALF_GAIN,   // always the half gain point
  SHELF_RULE_BEYOND_6DB,  // the half gain point up to +-6 dB, beyond that the point 3 dB short of the full gain
  SHELF_RULE_FROM_6DB,    // as SHELF_RULE_BEYOND_6DB, the second point from +-6 dB itself
};
```

`bandwidth_to_q` sets how an equalizer's bandwidth becomes a Q, because the TAS57xx and the
TLV320AIC3xxx measure it on the prewarped axis.
The notch, band pass and all pass always use Q = f / BW: that is the Mitra formulas' own definition, and the
TAS57xx exports match it.

A profile is plain constant data, held in flash: 32 bytes on the ESP32 and on a 64-bit host. A caller
can define its own profile with designated initializers, as the built-in profiles are defined:

```cpp
inline constexpr DacProfile MY_DAC{
    .equalizer_by_q = EqualizerFormula::EQUALIZER_FORMULA_RBJ,
    .equalizer_by_bandwidth = EqualizerFormula::EQUALIZER_FORMULA_RBJ,
    .bandwidth_to_q = BandwidthToQ::BANDWIDTH_TO_Q_F_OVER_BW,
    .band_formula = BandFormula::BAND_FORMULA_RBJ,
    .shelf_rule = ShelfRule::SHELF_RULE_HALF_GAIN,
    .q_butterworth = 0.707,
    .q_bessel = 0.58,
    .validated_types = filter_type_mask({FilterType::FILTER_TYPE_NOTCH}),
};
```

`validated_types` names the filter types whose designs the profile's author has compared with the DAC's tuning software
([validated](#validated)). `filter_type_mask()` makes the value from a list of filter types, and
`all_filter_types_except()` from the list of the others. Left out, it is 0: none.

A caller that wants one formula on any DAC copies a profile and changes one field. For example, the Orfanidis
equalizer with the other filters as the RBJ cookbook has them:

```cpp
constexpr DacProfile ORFANIDIS_EQ = [] {
  DacProfile p = STANDARD_PROFILE;
  p.equalizer_by_q = EqualizerFormula::EQUALIZER_FORMULA_ORFANIDIS;
  p.validated_types = 0;  // the copy's list describes the original
  return p;
}();
```

Each profile is named `VENDOR_FAMILY_PROFILE`, for example `TI_TAS58XX_PROFILE`. The table lists the built-in profiles,
their choices, the DACs each one is for, and where its conventions are described. For each filter, a profile uses the
conventions that match the exports of the manufacturer's tuning software where such exports are available. Where they
are not, it uses the conventions of a reference implementation or of `STANDARD_PROFILE`, and ADDING_A_DAC.md names
which for each filter. Those filters can change once exports become available. The biquad format, how the DAC's DSP
stores its coefficients, is separate from its profile: see [biquad formats](#biquad-formats).

| Profile | DACs | `equalizer_by_q` | `equalizer_by_bandwidth` | `bandwidth_to_q` | `band_formula` | `shelf_rule` | Q Butterworth / Bessel | Sources |
|---|---|---|---|---|---|---|---|---|
| `STANDARD_PROFILE` | none: the industry conventions (RBJ cookbook) | `RBJ` | `RBJ` | `F_OVER_BW` | `RBJ` | `HALF_GAIN` | 1/sqrt(2) / 1/sqrt(3) | [FILTERS.md](FILTERS.md#how-a-dacs-filters-are-chosen) |
| `TI_TAS58XX_PROFILE` | TAS5805M, TAS5825M | `ZOLZER` | `ZOLZER` | `F_OVER_BW` | `MITRA` | `BEYOND_6DB` | 1/sqrt(2) / 1/sqrt(3) | [ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tas58xx-tas5805m-tas5825m) |
| `TI_TAS57XX_PROFILE` | TAS5754M, TAS5756M | `ORFANIDIS` | `ZOLZER` | `PREWARPED` | `MITRA` | `FROM_6DB` | 0.707 / 0.58 | [ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tas57xx-tas5754m-tas5756m) |
| `TI_AIC3XXX_PROFILE` | TLV320AIC3204 | `RBJ` | `ZOLZER` | `PREWARPED` | `MITRA` | `FROM_6DB` | 0.707 / 0.58 | [ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tlv320aic3xxx-tlv320aic3204) |
| `TI_PCM512X_PROFILE` | PCM5121, PCM5122 | `RBJ` | `ZOLZER` | `PREWARPED` | `MITRA` | `FROM_6DB` | 0.707 / 0.58 | [ADDING_A_DAC.md](ADDING_A_DAC.md#ti-pcm512x-pcm5121-pcm5122) |

### Biquad

```cpp
using Biquad = ::micro_dsp_biquad;  // struct micro_dsp_biquad { double b0, b1, b2, a1, a2; }
```

A `Biquad` holds the coefficients of H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2), normalised so a0 = 1.
Coefficients from another program or library can be filled in directly and passed to `pack_biquad()`. C and C++ share
the one type (`include/micro_dsp_biquad.h`), so biquads pass between the two interfaces as they are.

`FLAT_BIQUAD` is the flat biquad, `{1, 0, 0, 0, 0}`: the All Pass of the manufacturer's tuning software, and the value
for a biquad that is not in use.

### ASign

`enum class ASign : uint8_t { A_SIGN_STANDARD, A_SIGN_NEGATED }` names the sign a1 and a2 are held in.
`A_SIGN_STANDARD` is the form of [Biquad](#biquad) above. `A_SIGN_NEGATED` holds -a1 and -a2, the form of the
difference equation y = b0 x + b1 x1 + b2 x2 + a1 y1 + a2 y2 that many libraries use.

Every design function returns the standard form, and `calculate_gain_db()` and `search_peak_gain_db()` take only the
standard form. `pack_biquad()` takes either form: a caller that holds negated coefficients passes `A_SIGN_NEGATED`,
and the bytes are the same as for the standard form.

### Scale

`enum class Scale : uint8_t` sets the value of 1.0 in a format (`BiquadFormat`) or in `to_fixed_word()`. The table
lists the two values and what 1.0 is for each:

| Value | 1.0 is |
|---|---|
| `SCALE_POWER_OF_TWO` | 2^fraction_bits, the exact fixed point value |
| `SCALE_FULL_SCALE` | in a format, the largest stored value / 2^(integer_bits - 1), so full scale is exactly the largest stored value (2^31 - 1 for 5.27 in 4 bytes, 2^23 - 1 for 1.23 in 3 bytes); in `to_fixed_word()`, (2^31 - 1) / 2^(31 - fraction_bits), so full scale is exactly `INT32_MAX`. This is the scaling of the TAS58xx coefficients that the manufacturer's tuning software outputs. |

### Overflow

`enum class Overflow : uint8_t` sets what `pack_biquad()` does when a coefficient does not fit a format
(`BiquadFormat`). Nothing is ever clipped. The table shows, for each value, what happens when b0, b1 or b2 does not fit
and when a1 or a2 does not fit:

| Value | b0, b1 or b2 does not fit | a1 or a2 does not fit |
|---|---|---|
| `OVERFLOW_SCALE_NUMERATOR` (default) | b0, b1 and b2 are scaled down together so that the largest fits: the shape is kept, and the level drops by `numerator_scale` (on the TAS57xx this is every boost: [Boosts on the TAS57xx](#boosts-on-the-tas57xx); the gains that fit each type in 5.27 are in [this table](FILTERS.md#gains-that-fit-without-scaling)) | `pack_biquad()` fails |
| `OVERFLOW_STRICT` | `pack_biquad()` fails | `pack_biquad()` fails |

### DesignResult

```cpp
struct [[nodiscard]] DesignResult {
  Biquad biquad;
  bool ok;
  bool validated;
};
```

Every design function returns a `DesignResult`. `ok` is false for an impossible input, for a result that is not a
finite number, and for a formula the build leaves out. `biquad` is then the flat biquad (`FLAT_BIQUAD`), or b0 = +-1
for [design_gain_biquad](#design_gain_biquad).

The flat biquad is safe to write to the DSP, so a caller that only logs a failure can still pass `biquad` on.

#### validated

`validated` is true when the design is confirmed against its primary source: the manufacturer's tuning software for a
DAC's profile, the published formulas for `STANDARD_PROFILE`. It is information for the caller, for example to show beside a
filter in a user interface: a design with `validated` false is a correct filter, made with a published formula. The
table lists its value for each kind of design:

| Design | `validated` |
|---|---|
| `design_biquad()` with a DAC's built-in profile | true for the filter types whose designs match exports of the manufacturer's tuning software; false for those that use a reference implementation or a standard formula. The Source columns of [ADDING_A_DAC.md](ADDING_A_DAC.md#the-dac-profile-from-the-manufacturers-tuning-software) show which |
| `design_biquad()` with `STANDARD_PROFILE` | true: its filters are designed according to published formulas, which the library's tests and validation check against |
| `design_biquad()` with a profile of the caller's own | true for the filter types in its `validated_types` |
| `design_gain_biquad()`, `design_linkwitz_transform()` | true: each is one published formula |
| any design with `ok` false | false |

The low and the high pass of a pair share their Q and differ only in direction. Where the exports hold one of the pair,
`validated` is true for both.

### PeakResult

```cpp
struct [[nodiscard]] PeakResult {
  double gain_db;    // the highest gain found
  double frequency;  // where, in Hz
  bool ok;
};
```

[search_peak_gain_db](#search_peak_gain_db) returns a `PeakResult`. `ok` is false, with NaN in both values, for a
range or sample rate it cannot search, a biquad that is not finite or not stable, or more than 16 biquads that are not
flat.

## Design

### design_biquad

```cpp
DesignResult design_biquad(double sample_rate, const DacProfile &dac, FilterType type, double frequency,
                           const FilterSettings &settings) noexcept;
```

`design_biquad()` designs one [FilterType](#filtertype) with the conventions of the DAC profile `dac`, giving the
biquad that matches the output of the manufacturer's tuning software for that DAC. It takes the sample rate, the
profile and the filter type, then the frequency and the [FilterSettings](#filtersettings). `sample_rate` and
`frequency` are in Hz. With `STANDARD_PROFILE` it gives the RBJ cookbook conventions.

The profile turns the filter type and settings into one formula and a Q, which the library then designs. Where the
filter type takes `bandwidth_hz`, the Q comes from it: by the profile's `bandwidth_to_q` for `EQUALIZER_BY_BANDWIDTH`,
and Q = f / BW for the notch, band pass and all pass.

```cpp
// The same equalizer for two DACs: each gets the biquad of the manufacturer's tuning software for that DAC
const DesignResult eq58 =
    design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0, {.gain_db = 3.0, .q = 1.4});
const DesignResult eq57 =
    design_biquad(48000.0, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0, {.gain_db = 3.0, .q = 1.4});
// An 80 Hz Butterworth high pass: the TAS57xx profile sets the Q to 0.707, so no settings are needed
const DesignResult hp =
    design_biquad(48000.0, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2, 80.0, {});
if (!hp.ok) {
  // an impossible input: hp.biquad is the flat biquad
}
```

`design_biquad()` returns `ok` false, with the flat biquad, for:

- a filter type that is not a value of its enumeration, or a profile whose choices are not values of theirs (such a
  profile can only be built at run time, for example from configuration or by a cast);
- a formula the build leaves out ([build options](#build-options));
- a result that is not a finite number, for example from an absurd gain;
- a sample rate that is not a finite positive number;
- a frequency that is not above 0 and below sample_rate / 2;
- a gain or ripple that is not a finite number, or, for the Chebyshev pair, a ripple that is not above 0
  ([the Chebyshev pass band](#the-chebyshev-pass-band));
- both `q` and `bandwidth_hz` given, whatever the filter type;
- the width the filter type uses not given, or not a finite positive number;
- a bandwidth whose Q is impossible: with `PREWARPED`, a bandwidth at or above sample_rate / 2;
- a band wider than everything up to Nyquist. For the notch, band pass, all pass and the Orfanidis equalizer, that is
  a half bandwidth w0 / 2Q of 90 degrees or more;
- for the Mitra band pass, a band that reaches below 0 Hz or above sample_rate / 2, which is always so below Q 0.5.

Narrower limits, such as the ranges the manufacturer's tuning software accepts, are the caller's to apply.

#### The Chebyshev pass band

The 2nd order Chebyshev low and high pass (`FILTER_TYPE_CHEBYSHEV_LOW_PASS_2`, `FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2`)
have one reference level, the same as in the manufacturer's tuning software. The ripple peaks are at `gain_db`. DC (low
pass) or Nyquist (high pass) is `ripple_db` below them. `frequency` is the ripple band edge, where the level is
`ripple_db` below `gain_db` again before the filter falls away.

`ripple_db` must be above 0. A ripple of 0, a negative ripple or one that is not a finite number gives `ok` false and
the flat biquad.

For example, a low pass with `ripple_db` 1 and `gain_db` 0 starts at -1 dB at DC, rises to 0 dB at its ripple peak and
is at -1 dB again at `frequency`.

#### The equalizers of the manufacturer's tuning software

Each equalizer of the manufacturer's tuning software is one `design_biquad()` call, with the filter type of the same
name. The Q or the bandwidth is passed as the tool shows it: the profile converts a bandwidth by its own rule. The other
filters of each tool are listed in [ADDING_A_DAC.md](ADDING_A_DAC.md).

| DAC | Filter in the manufacturer's tuning software | `FilterType` | Setting | Formula |
|---|---|---|---|---|
| TAS58xx | Equalizer (Q Factor) | `EQUALIZER_BY_Q` | `q` | Zolzer |
| TAS58xx | Equalizer (Bandwidth) | `EQUALIZER_BY_BANDWIDTH` | `bandwidth_hz` | Zolzer, Q = f / BW |
| TAS58xx | Peaking EQ | `PEAKING_EQ` | `q` | RBJ peakingEQ |
| TAS57xx | EQ (Q) | `EQUALIZER_BY_Q` | `q` | Orfanidis |
| TAS57xx | EQ (bandwidth) | `EQUALIZER_BY_BANDWIDTH` | `bandwidth_hz` | Zolzer, Q from the prewarped bandwidth |
| TLV320AIC3xxx | EQ | `EQUALIZER_BY_BANDWIDTH` | `bandwidth_hz` | Zolzer, Q from the prewarped bandwidth |

The example designs one equalizer for each of the first, second, fourth and fifth rows, at 1 kHz and +3 dB, with Q 1.4
or a 200 Hz bandwidth:

```cpp
// TAS58xx, Equalizer (Q Factor)
const DesignResult a = design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                     {.gain_db = 3.0, .q = 1.4});
// TAS58xx, Equalizer (Bandwidth): Q = f / BW = 5
const DesignResult b = design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, 1000.0,
                                     {.gain_db = 3.0, .bandwidth_hz = 200.0});
// TAS57xx, EQ (Q)
const DesignResult c = design_biquad(48000.0, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                     {.gain_db = 3.0, .q = 1.4});
// TAS57xx, EQ (bandwidth): Q from the bandwidth on the prewarped axis = 4.9997
const DesignResult d = design_biquad(48000.0, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH, 1000.0,
                                     {.gain_db = 3.0, .bandwidth_hz = 200.0});
```

The TAS58xx and the TAS57xx differ in their equalizer by Q, not in their equalizer by bandwidth: both use the Zolzer equalizer for a
bandwidth. On the TAS58xx the equalizer by Q is the Zolzer equalizer too, so `b` is the same biquad as
`EQUALIZER_BY_Q` with Q 5. On the TAS57xx the equalizer by Q is the Orfanidis equalizer.
The TLV320AIC3xxx's equalizer by bandwidth is the same as TAS57xx's, so `d` is the same biquad on
`TI_AIC3XXX_PROFILE`. The manufacturer's tuning software for it sets an equalizer by its bandwidth only, and the
profile's `EQUALIZER_BY_Q` is the RBJ peaking equalizer.

#### The notch, band pass and all pass

The notch, band pass and 2nd order all pass take a bandwidth in Hz, and the Q is f / BW on every profile. The
profile's `band_formula` picks the formula: RBJ for `STANDARD_PROFILE`, Mitra for the TI profiles.

```cpp
// A notch at 1 kHz, 200 Hz wide (Q = 5), on the TAS58xx; the band pass and all pass are called the same way
const DesignResult n =
    design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_NOTCH, 1000.0, {.bandwidth_hz = 200.0});
```

### design_gain_biquad

```cpp
DesignResult design_gain_biquad(double gain_db, bool invert = false) noexcept;
```

`design_gain_biquad()` designs a biquad that only scales: the Gain of the manufacturer's tuning software. It takes the
gain in dB and whether to invert the polarity. The biquad has b0 = 10^(gain_db / 20), negated when `invert` is true, and
the other coefficients 0. Use it for a level trim or a polarity inversion inside a list of biquads, for example to set
one driver of a crossover against the other.

A gain of NaN or +infinity dB, or one too large for a double (above about 6000 dB), gives `ok` false with b0 = 1, or
b0 = -1 when `invert` is true, so the polarity asked for is kept. A gain of -infinity dB gives b0 = 0 with `ok` true.

### design_linkwitz_transform

```cpp
DesignResult design_linkwitz_transform(double sample_rate, double f0, double q0, double fp, double qp) noexcept;
```

`design_linkwitz_transform()` designs the biquad that moves a sealed box's low frequency response from its resonance
`f0`, `q0` to a target `fp`, `qp`, as published by Siegfried Linkwitz ([details](FILTERS.md#linkwitz-transform)). It
takes the sample rate, then the resonance and the target. The low frequency gain is (f0 / fp)^2, and high frequencies
are unchanged.

The frequencies are in Hz and must be above 0 and below sample_rate / 2, and the Qs must be above 0. Any other value
gives `ok` false with the flat biquad.

## Helpers

The helpers turn the numbers a user thinks in into the settings a design function takes. Each helper returns 0 for an
input it cannot use: a value that is not above 0, that is infinite or not a number, or a frequency that is not below
sample_rate / 2. It also returns 0 for a result that is not a finite number above 0. `design_biquad()` treats a width
of 0 as not given, so a design that uses a failed helper's result fails too.

The table lists each helper and what its result is for:

| Helper | For |
|---|---|
| `bandwidth_hz_from_octaves` | the `bandwidth_hz` of a filter set by octaves: `EQUALIZER_BY_BANDWIDTH`, the notch, band pass or all pass |
| `q_from_octaves` | the `q` of a filter set by octaves as the RBJ cookbook relates them |
| `all_pass_frequency_from_delay` | the frequency of `FILTER_TYPE_ALL_PASS_1` for a delay at DC or at a crossover frequency |

### bandwidth_hz_from_octaves

```cpp
double bandwidth_hz_from_octaves(double octaves, double center_frequency) noexcept;
```

`bandwidth_hz_from_octaves()` returns the bandwidth in Hz of a band `octaves` wide, centred geometrically on
`center_frequency`: f (2^(N/2) - 2^(-N/2)). For example, 1 octave about 1 kHz is 707.1 Hz.

Q = frequency / that bandwidth is the analog relation 1 / Q = 2 sinh(ln(2) / 2 N). Most hardware equalizers mean this
relation by octaves. For the RBJ cookbook's digital relation, use [q_from_octaves](#q_from_octaves).

`center_frequency` is the value passed as `frequency` to the design function.

### q_from_octaves

```cpp
double q_from_octaves(double sample_rate, double octaves, double center_frequency) noexcept;
```

`q_from_octaves()` returns the Q for a bandwidth in octaves, for a filter set by octaves. It takes the sample rate, then
the octaves and the centre frequency. It uses the RBJ cookbook's relation ([relation](FILTERS.md#q-from-octaves)).

For a narrow band, the -3 dB edges of a band pass designed with this Q are the asked octaves apart. The distance changes
as the band gets wider or its centre nears Nyquist; the relation's section has a measured table.

`center_frequency` is the value passed as `frequency` to the design function.

### all_pass_frequency_from_delay

```cpp
double all_pass_frequency_from_delay(double sample_rate, double delay_seconds, double at_frequency = 0.0) noexcept;
```

`all_pass_frequency_from_delay()` returns the frequency at which to design `FilterType::FILTER_TYPE_ALL_PASS_1` so
that its phase is that of a delay of `delay_seconds`. It takes the sample rate, then the delay and the frequency the
phase is matched at. With `at_frequency` 0 the phase is matched at DC. For a driver offset, pass the crossover frequency
as `at_frequency` ([details](FILTERS.md#gain-and-delay)).

The result is 0 for an impossible input:

- a delay or sample rate that is not above 0 or not a finite number;
- an `at_frequency` below 0, or at or above sample_rate / 2;
- a delay of half a period or more at `at_frequency`.

The example matches a 36 mm driver offset at a 2.5 kHz crossover on a 96 kHz DSP:

```cpp
// The delay is the distance over the speed of sound (about 343 m/s at 20 C): 0.036 m / 343 m/s, about 105 us
const double fc = micro_dsp::all_pass_frequency_from_delay(96000.0, 0.036 / 343.0, 2500.0);
```

## Single values

These functions convert one number, not a filter: for example a volume or a mixer gain, on its way to the register that
holds it.

### db_to_linear

```cpp
double db_to_linear(double gain_db) noexcept;
```

`db_to_linear()` returns 10^(gain_db / 20).

### to_fixed_word

```cpp
int32_t to_fixed_word(double value, uint8_t fraction_bits, Scale scale = Scale::SCALE_POWER_OF_TWO) noexcept;
```

`to_fixed_word()` returns one value in fixed point, rounded to nearest (half away from zero) and saturated to the 32
bit range. NaN gives 0. A single value has no way to report a problem, so this function saturates instead, and it
treats more than 31 fraction bits as 31.

A gain in dB is converted with `to_fixed_word(db_to_linear(gain_db), fraction_bits, scale)`. For example, a TAS58xx
input mixer gain (9.23) is `to_fixed_word(db_to_linear(gain_db), 23)`.

## Response

The response functions are linked only when called. They use the library's own sine and log, not the maths library's
(see [FILTERS.md](FILTERS.md#magnitude)). In this library a gain is always in dB.

A list of biquads is any contiguous run of `Biquad`: an array, a `std::array`, a `std::vector`, or
`std::span(pointer, count)`. The biquads of a list are in series, as in one channel of the DSP.

### calculate_gain_db

```cpp
double calculate_gain_db(double sample_rate, std::span<const Biquad> biquads, double frequency) noexcept;
double calculate_gain_db(double sample_rate, const Biquad &biquad, double frequency) noexcept;  // inline: a list of one
```

`calculate_gain_db()` returns the gain in dB of biquads in series at one frequency, from 0 to sample_rate / 2. It takes
the sample rate, then the biquads and the frequency. It stays accurate at low frequencies
([details](FILTERS.md#magnitude)).

- The gain is kept at or above -200 dB, which it reaches at a zero of the response.
- An empty list gives 0 dB.
- A frequency or sample rate out of range, or a coefficient that is not a finite number, gives NaN. Without this, the
  -200 dB floor would hide a coefficient that is not a number.
- The stability of the biquads is not checked: an unstable biquad's gain is that of its formula.

```cpp
const Biquad channel[15] = { /* the channel's 15 EQ biquads */ };
const double at_1k = calculate_gain_db(48000.0, channel, 1000.0);
```

### search_peak_gain_db

```cpp
PeakResult search_peak_gain_db(double sample_rate, std::span<const Biquad> biquads, double f_start, double f_stop,
                               bool along = false) noexcept;
PeakResult search_peak_gain_db(double sample_rate, const Biquad &biquad, double f_start,
                               double f_stop) noexcept;  // inline: a list of one
```

`search_peak_gain_db()` returns the highest gain of biquads in series from `f_start` to `f_stop`, and the frequency
where it is. It takes the sample rate, then the biquads and the range. `f_stop` is limited to sample_rate / 2. Use it,
for example, to find whether a set of boosts can clip the DSP.

With `along` true it returns the highest level along the list instead, and the frequency where it is. At each
frequency the level along the list is the highest of the input level (0 dB) and the level after each biquad, in list
order. A DSP runs its biquads one after another, so a boost that a later cut brings back down can still clip inside the
DSP; the level along the list finds it. The search steps are the same for both. In C, `along` is always passed.

It first sweeps the range at 24 steps an octave to find the peaks. It then narrows in on each peak by repeatedly
shrinking the interval between its neighbours (a golden-section search) ([details](FILTERS.md#peak-search)). The sweep
is in single precision, and the result comes from the double precision search.

It takes up to 16 biquads that are not flat. A flat biquad (b0 = 1, b1 = a1, b2 = a2) is left out and does not count,
so a DSP's whole table, with its unused biquads set flat, can be passed. [peak_search_fits](#peak_search_fits) checks a
list before the call.

`search_peak_gain_db()` returns `ok` false for:

- more than 16 biquads that are not flat;
- an `f_start` below 1 Hz, above `f_stop` or above sample_rate / 2;
- an `f_stop` that is not a number;
- a sample rate that is not a finite positive number;
- a coefficient that is not a finite number;
- a biquad that is not stable (|a2| < 1 and |a1| < 1 + a2, the test `pack_biquad()` makes): an unstable filter has no
  steady response to find a peak in.

Its own stack frame is 1,376 bytes on the ESP32 and ESP32-S3. Of these, 1,152 bytes hold the terms of up to 16
biquads, worked out once before the sweep in double and single precision. With the calls it makes, it needs about 2 KB
of free stack ([details](#tasks-interrupts-and-stack)). The ESPHome main loop's 8 KB stack has room.

```cpp
const PeakResult peak = search_peak_gain_db(48000.0, channel, 20.0, 20000.0);
if (peak.ok && peak.gain_db > 0.0) {
  // the channel can clip: lower its level by peak.gain_db
}
const PeakResult level = search_peak_gain_db(48000.0, channel, 20.0, 20000.0, true);
if (level.ok && level.gain_db > 24.0) {
  // somewhere along the channel the level is more than 24 dB above its input
}
```

### peak_search_fits

```cpp
bool peak_search_fits(std::span<const Biquad> biquads) noexcept;
```

`peak_search_fits()` returns true when [search_peak_gain_db](#search_peak_gain_db) takes the list: when at most 16 of
its biquads are not flat. Flat biquads are left out of the search and do not count. A list of one channel's biquads
always fits a TAS58xx (15 biquads a channel) or a TAS57xx. It checks the count only. The search makes its other checks
itself: the range, the sample rate, and finite and stable biquads.

```cpp
if (!peak_search_fits(channel)) {
  // more than 16 filters in use: search each channel on its own
}
```

## DSP layer

The DSP layer is in `micro_dsp_formats.h`, which includes `micro_dsp.h`:

```cpp
#include "micro_dsp_formats.h"
```

### BiquadFormat

A `BiquadFormat` (`micro_dsp::BiquadFormat`, the same struct as C's `micro_dsp_format`) describes how one processing
block of a DSP stores a biquad. There is one constant per block, named `VENDOR_FAMILY_BLOCK_FORMAT`, defined with its
fields in the order of the table below:

```cpp
inline constexpr BiquadFormat EXAMPLE_DAC_EQ{
    8, 24, Scale::SCALE_POWER_OF_TWO, 4, Padding::PADDING_NONE, Endian::ENDIAN_LITTLE,
    Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1.0, 1.0, 1.0, -1.0, -1.0},
    {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1, Coefficient::COEFFICIENT_B2,
     Coefficient::COEFFICIENT_A1, Coefficient::COEFFICIENT_A2}};
```

The table lists the members of a format, in order, and what each one holds:

| Member (all `const`) | Meaning |
|---|---|
| `uint8_t integer_bits` | the integer bits, including the sign bit: 5 for 5.27, 1 for 1.23 |
| `uint8_t fraction_bits` | the fraction bits: 27 for 5.27, 23 for 1.23 |
| `Scale scale` | the value of 1.0, as [Scale](#scale) |
| `uint8_t coefficient_length_bytes` | the bytes per coefficient, up to 8; one biquad is 5 times this |
| `Padding padding` | where the spare bytes (0) go when the number is shorter: `PADDING_NONE`, `PADDING_BEFORE` or `PADDING_AFTER` |
| `Endian endian` | each coefficient's byte order: `ENDIAN_BIG` or `ENDIAN_LITTLE` |
| `Overflow overflow` | what happens when a coefficient does not fit, as [Overflow](#overflow), applied to the stored values after `multiply_by` |
| `Biquad multiply_by` | each coefficient's sign and scaling, +-2^k with k from -8 to 8: for example 1, -1 (negated) or 0.5 (halved) |
| `Coefficient write_order[5]` | the order the DSP reads the coefficients in: `COEFFICIENT_B0`, `COEFFICIENT_B1`, `COEFFICIENT_B2`, `COEFFICIENT_A1`, `COEFFICIENT_A2` |
| `FormatConstants constants` | what `pack_biquad()` works out from the fields above; the constructor fills it in, not the author |

The enumerations of its fields are as follows (`Scale` and `Overflow` are described above):

```cpp
enum class Coefficient : uint8_t { COEFFICIENT_B0, COEFFICIENT_B1, COEFFICIENT_B2, COEFFICIENT_A1, COEFFICIENT_A2 };
enum class Endian : uint8_t { ENDIAN_BIG, ENDIAN_LITTLE };
enum class Padding : uint8_t { PADDING_NONE, PADDING_BEFORE, PADDING_AFTER };
```

`FormatConstants` (24 bytes) holds what `pack_biquad()` works out from a format: the byte layout, the largest integer,
each factor's power of two, and whether the sums can be kept. Its `valid` member is true for a valid format. The
constructor works out `constants` from the fields, at compile time for a `constexpr` format. The fields are read only,
so the constants always describe them. For another layout, define another format.

A format is valid when:

- its number has 2 to 32 bits, with at least 1 integer bit;
- the number fits `coefficient_length_bytes` (up to 8), and equals it when there is no padding;
- `write_order` names each of the five coefficients once;
- every factor in `multiply_by` is +-2^k with k from -8 to 8, since a DSP applies a factor as a shift.

A `constexpr` format that is not valid does not compile. A format built at run time, for example from configuration,
works the same way: its constructor works the constants out once, and if the format is not valid, `pack_biquad()`
returns `ok` false on every call.

`pack_biquad()` works in double precision, with the same steps for every biquad ([FILTERS.md](FILTERS.md#fixed-point)).
How to add a DAC is described in [ADDING_A_DAC.md](ADDING_A_DAC.md).

### PackResult

```cpp
struct [[nodiscard]] PackResult {
  double numerator_scale;  // the factor b0, b1, b2 were multiplied by to fit; 1.0 otherwise
  uint8_t bytes_written;   // 5 x coefficient_length_bytes; 0 when ok is false
  bool ok;                 // false: nothing is written
};
```

`pack_biquad()` returns a `PackResult`. It reports on the packing only: `pack_biquad()` packs a biquad exactly as it is
given, whatever designed it.

### pack_biquad

```cpp
PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, std::span<uint8_t> out) noexcept;
PackResult pack_biquad(const BiquadFormat &format, const Biquad &biquad, ASign form, std::span<uint8_t> out) noexcept;

template<const BiquadFormat &FORMAT> PackResult pack_biquad(const Biquad &biquad, std::span<uint8_t> out) noexcept;
template<const BiquadFormat &FORMAT>
PackResult pack_biquad(const Biquad &biquad, ASign form, std::span<uint8_t> out) noexcept;
```

`pack_biquad()` converts a biquad into the bytes the format describes: it applies `multiply_by`, converts to fixed
point, and writes the coefficients in `write_order` with the format's padding and byte order. It takes the format and
the biquad, then, in the second form, the sign, then the output buffer.

- `out` is the caller's buffer with its length. An array converts to it by itself.
- The first form takes a1 and a2 in the standard sign.
- The second form takes `form`, the sign the caller holds a1 and a2 in. A caller that holds them negated passes
  `ASign::A_SIGN_NEGATED`.

`pack_biquad()` returns `ok` false and writes nothing when:

- `out` is shorter than the format's biquad, 5 x `coefficient_length_bytes` (`MAX_PACKED_BIQUAD_BYTES`, 40, always
  holds one);
- a coefficient is not a number;
- a coefficient does not fit under the format's `overflow`;
- the rounded a1 and a2 give an unstable filter, which rounding can cause at very low frequencies relative to the sample
  rate ([details](FILTERS.md#fixed-point)).

```cpp
// 1 kHz, +3 dB, Q 1.4: the TAS58xx Equalizer (Q Factor) of the manufacturer's tuning software
const DesignResult d = design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                     {.gain_db = 3.0, .q = 1.4});
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, d.biquad, bytes);  // r.bytes_written is 20
```

The last two forms take the format in the call's name, for a caller whose DAC is known when it is compiled:

```cpp
const PackResult r = pack_biquad<TI_TAS58XX_EQ_FORMAT>(d.biquad, bytes);  // the same bytes
```

The result and the bytes are those of the first two forms. The compiler knows the format, so it leaves out the code that
the format does not use. `FORMAT` is one of the built-in biquad formats below. A format chosen at run time, and a format
of the caller's own, use the first two forms; a format of the caller's own given as `FORMAT` does not link. The table
gives the size of `pack_biquad()` in a firmware, with what it calls in the library and the format's constant (0.5.0,
ESP32, GCC 15.2, `-Os`, linked with `--gc-sections`). A firmware holds only the versions it calls:

| Calls | Size |
|---|---|
| `pack_biquad(format, ...)`, for any format | 1,643 bytes |
| `pack_biquad<TI_TAS58XX_EQ_FORMAT>()` | 1,220 bytes |
| `pack_biquad<TI_TAS57XX_EQ_FORMAT>()` | 849 bytes |
| `pack_biquad<TI_AIC32X4_EQ_FORMAT>()` | 849 bytes |
| two of them, for the TAS58xx and the TLV320AIC3204 | 1,944 bytes |

### Biquad formats

The table lists the built-in biquad formats, the DSP and block each one is for, and how it stores a biquad. Their
sources are in [FILTERS.md](FILTERS.md#biquad-formats).

| Constant | DSP, block | Stored |
|---|---|---|
| `TI_TAS58XX_EQ_FORMAT` | TI TAS5805M, TAS5825M: the EQ biquads | 5.27, full scale (2^31 - 1) / 16; b0 b1 b2 -a1 -a2; 4 bytes, big endian |
| `TI_TAS57XX_EQ_FORMAT` | TI TAS5754M, TAS5756M: the EQ biquads | 1.23 in the top 3 bytes of 4, big endian; b0, b1 / 2, b2, -a1 / 2, -a2 |
| `TI_TAS57XX_BASS_ENHANCER_FORMAT` | TI TAS5754M, TAS5756M: the bass enhancer's biquads | as the EQ; in the order -a1 / 2, -a2, b0 / 2, b1 / 4, b2 / 2 |
| `TI_AIC32X4_EQ_FORMAT` | TI TLV320AIC3204: the DAC biquads | 1.23 in the top 3 bytes of 4, big endian; b0, b1 / 2, b2, -a1 / 2, -a2 (the codec's N0, N1, N2, D1, D2) |
| `TI_PCM512X_EQ_FORMAT` | TI PCM5121, PCM5122: the biquads of process flow 5 | 1.23 in the top 3 bytes of 4, big endian; b0, b1 / 2, b2, -a1 / 2, -a2 (the datasheet's N0, N1, N2, D1, D2) |

#### Boosts on the TAS57xx

1.23 holds -1 to just under 1. A boost has b0 above 1: a peak or a shelf at any positive gain. So in
`TI_TAS57XX_EQ_FORMAT` the numerator of a boost is always scaled down to fit, and the manufacturer's tuning software
outputs the same scaled coefficients. The filter keeps its shape, and its level drops by `numerator_scale`, which for a
large boost can be most of the boost.

The caller makes the level up after the EQ, for example with the DAC's volume or a later gain stage. Alternatively, the
caller sets the EQ by cutting rather than boosting. `TI_AIC32X4_EQ_FORMAT` and `TI_PCM512X_EQ_FORMAT` hold the same
numbers, so the same applies to the TLV320AIC3204 and the PCM512x.

## C interface

To use the C interface, include `micro_dsp_c.h` and compile `src/micro_dsp_c.cpp` and `src/micro_dsp_formats.cpp` with
the core:

```c
#include "micro_dsp_c.h"
```

Each C++ function has a C function of the same name with a `micro_dsp_` prefix. It takes the same arguments in the
same order and gives the same results, with these differences:

- C has no default arguments, so every argument is passed.
- C has no default member values, so `micro_dsp_filter_settings` fields left out of an initializer are 0. A Chebyshev
  filter needs `ripple_db` set; every other field's default is 0 already.
- The structs pass by pointer, and a list is passed as a pointer and a count.
- The biquad is one type for both interfaces.
- The profiles and formats are the C++ objects themselves (one struct each, shared by C and C++), reached through
  constant handles set when the program is built.
- An enumeration value out of range gives `ok` false (0 for `micro_dsp_to_fixed_word()`), never another value's
  result.

Every pointer argument is checked:

- A NULL profile is `STANDARD_PROFILE`.
- NULL settings give `ok` false from `micro_dsp_design_biquad()`: there is no default filter to fall back on.
- NULL biquads with a count of 0 is an empty list. With a count above 0, NULL biquads give NaN from
  `micro_dsp_calculate_gain_db()`, false from `micro_dsp_peak_search_fits()`, and `ok` false with NaN in both values
  from `micro_dsp_search_peak_gain_db()`.
- A NULL format, biquad or `out` gives `ok` false from `micro_dsp_pack_biquad()`, with `numerator_scale` 1 and 0 bytes
  written.

The table lists each C++ name and its C twin:

| C++ | C |
|---|---|
| `FilterType::FILTER_TYPE_EQUALIZER_BY_Q` and the other values | `MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_Q` and the other values (`micro_dsp_filter_type`, the same values) |
| `FilterSettings` | `micro_dsp_filter_settings` (the same struct) |
| `DacProfile`; `STANDARD_PROFILE`, `TI_TAS58XX_PROFILE`, `TI_TAS57XX_PROFILE`, `TI_AIC3XXX_PROFILE`, `TI_PCM512X_PROFILE` | `micro_dsp_dac_profile`; `micro_dsp_standard_profile`, `micro_dsp_ti_tas58xx_profile`, `micro_dsp_ti_tas57xx_profile`, `micro_dsp_ti_aic3xxx_profile`, `micro_dsp_ti_pcm512x_profile` (`const micro_dsp_dac_profile *` handles) |
| `design_biquad()` | `micro_dsp_design_biquad()` (a NULL profile is `STANDARD_PROFILE`; the settings by pointer) |
| `bandwidth_hz_from_octaves()` | `micro_dsp_bandwidth_hz_from_octaves()` |
| `Biquad`; `FLAT_BIQUAD` | `micro_dsp_biquad` (the same type); `micro_dsp_flat_biquad` (an `extern const micro_dsp_biquad`) |
| `DesignResult` | `micro_dsp_design_result` |
| `PeakResult`, `PackResult` | `micro_dsp_peak_result`, `micro_dsp_pack_result` |
| `Scale::SCALE_POWER_OF_TWO`, `SCALE_FULL_SCALE` | `MICRO_DSP_SCALE_POWER_OF_TWO`, `MICRO_DSP_SCALE_FULL_SCALE` |
| `ASign::A_SIGN_STANDARD`, `A_SIGN_NEGATED` | `MICRO_DSP_A_SIGN_STANDARD`, `MICRO_DSP_A_SIGN_NEGATED` |
| `MICRO_DSP_VERSION` | the same macro, and `micro_dsp_version()` |
| `to_fixed_word()` | `micro_dsp_to_fixed_word()` |
| `db_to_linear()`, `q_from_octaves()` | `micro_dsp_db_to_linear()`, `micro_dsp_q_from_octaves()` |
| `design_gain_biquad()`, `all_pass_frequency_from_delay()` | `micro_dsp_design_gain_biquad()`, `micro_dsp_all_pass_frequency_from_delay()` (`invert` and `at_frequency` are always passed) |
| `design_linkwitz_transform()` | `micro_dsp_design_linkwitz_transform()` |
| `calculate_gain_db()`, `search_peak_gain_db()`, `peak_search_fits()` | `micro_dsp_calculate_gain_db()`, `micro_dsp_search_peak_gain_db()`, `micro_dsp_peak_search_fits()` (the biquads as `biquads, count`; one biquad is `&b, 1`; `along` is always passed) |
| `BiquadFormat`; `TI_TAS58XX_EQ_FORMAT`, `TI_TAS57XX_EQ_FORMAT`, `TI_TAS57XX_BASS_ENHANCER_FORMAT`, `TI_AIC32X4_EQ_FORMAT`, `TI_PCM512X_EQ_FORMAT` | `micro_dsp_format`; `micro_dsp_ti_tas58xx_eq_format`, `micro_dsp_ti_tas57xx_eq_format`, `micro_dsp_ti_tas57xx_bass_enhancer_format`, `micro_dsp_ti_aic32x4_eq_format`, `micro_dsp_ti_pcm512x_eq_format` (`const micro_dsp_format *` handles) |
| `MAX_PACKED_BIQUAD_BYTES` | `MICRO_DSP_MAX_PACKED_BIQUAD_BYTES` (an enum, so a constant in C) |
| `pack_biquad()` | `micro_dsp_pack_biquad()` (the buffer as `out, out_size`) |

The example designs the TAS58xx Equalizer (Q Factor) and packs it:

```c
#include "micro_dsp_c.h"

const micro_dsp_filter_settings eq = {.gain_db = 3.0, .q = 1.4};
micro_dsp_design_result d = micro_dsp_design_biquad(96000.0, micro_dsp_ti_tas58xx_profile,
                                                    MICRO_DSP_FILTER_TYPE_EQUALIZER_BY_Q, 1000.0, &eq);
uint8_t bytes[MICRO_DSP_MAX_PACKED_BIQUAD_BYTES];
micro_dsp_pack_result r =
    micro_dsp_pack_biquad(micro_dsp_ti_tas58xx_eq_format, &d.biquad, MICRO_DSP_A_SIGN_STANDARD, bytes, sizeof bytes);
```

## Build options

By default every filter type is built for every profile. A firmware that uses only some filter types, or only some
profiles, can leave the rest out to save flash. The table lists the defines:

| Define | Effect |
|---|---|
| `MICRO_DSP_SELECTED_FILTER_TYPES` | builds only the filter types selected with `MICRO_DSP_WITH_<FILTER_TYPE>` |
| `MICRO_DSP_WITH_<FILTER_TYPE>` | with `MICRO_DSP_SELECTED_FILTER_TYPES`, builds this filter type; `<FILTER_TYPE>` is the `FilterType` value without its `FILTER_TYPE_` prefix, for example `MICRO_DSP_WITH_EQUALIZER_BY_Q` |
| `MICRO_DSP_SELECTED_PROFILES` | builds only the formulas the profiles selected with `MICRO_DSP_WITH_PROFILE_<PROFILE>` use |
| `MICRO_DSP_WITH_PROFILE_<PROFILE>` | with `MICRO_DSP_SELECTED_PROFILES`, builds for this profile; `<PROFILE>` is the profile's name without `_PROFILE`, for example `MICRO_DSP_WITH_PROFILE_TI_TAS58XX` |

The two selections combine: the build holds the formulas that the selected filter types use on the selected profiles.
Without `MICRO_DSP_SELECTED_FILTER_TYPES` every filter type is selected, and without `MICRO_DSP_SELECTED_PROFILES`
every built-in profile is selected and a profile of the caller's own can use any formula. A filter type that is not
built, or a formula a profile needs that is not built, gives `ok` false with the flat biquad. With
`MICRO_DSP_SELECTED_PROFILES`, a profile of the caller's own works for the formulas its choices share with the
selected profiles.

`pack_biquad()` needs no define: naming the format in the call makes it smaller ([pack_biquad](#pack_biquad)).

For example, an ESPHome TAS58xx component that offers the equalizer by Q and the low and high pass builds the Zolzer
equalizer and the low and high pass formulas only:

```python
cg.add_build_flag("-DMICRO_DSP_SELECTED_FILTER_TYPES")
cg.add_build_flag("-DMICRO_DSP_WITH_EQUALIZER_BY_Q")
cg.add_build_flag("-DMICRO_DSP_WITH_VARIABLE_Q_LOW_PASS_2")
cg.add_build_flag("-DMICRO_DSP_WITH_VARIABLE_Q_HIGH_PASS_2")
cg.add_build_flag("-DMICRO_DSP_SELECTED_PROFILES")
cg.add_build_flag("-DMICRO_DSP_WITH_PROFILE_TI_TAS58XX")
```

Pass the defines as build flags. `cg.add_define()` does not work for this: it writes ESPHome's `defines.h`, which the
library does not include.

With 0.5.0 on an ESP32 (GCC 15.2, `-Os`), the design code in a linked firmware (`design_biquad()` with what it calls,
linked with `--gc-sections`, the maths library's functions not included) is about 6.7 KB with every filter type on every
profile. With the equalizer by Q, the low and high shelf and the low and high pass, built for `TI_TAS58XX_PROFILE` only,
it is about 3.7 KB, and with the equalizer by Q alone on that profile about 2.5 KB. The same five filter types built for
every profile are about 4.4 KB. On an ESP32-S3 it is within 10 bytes of these figures.

## Tasks, interrupts and stack

- Tasks: the library has no global or static variables that change, and a call uses only its arguments and its stack.
  So any number of FreeRTOS tasks can call it at the same time. Another task must not change a list or buffer passed
  to a call until the call returns.
- Interrupts: call the library from a task, not from an interrupt handler. ESP-IDF does not save the floating point
  registers when an interrupt starts unless it is configured to. The double precision arithmetic also runs in software
  and takes a long time.
- Stack: the table lists the largest stack frames on the ESP32 and ESP32-S3 (GCC's `-fstack-usage`, ESP-IDF 6.1.1,
  `-Os`), and the free stack to allow for each call. The frames of the maths library and of the software double
  routines add a little to these frames.

| Function | Own frame | Free stack to allow |
|---|---|---|
| `search_peak_gain_db()` | 1,376 bytes (1,152 of them the biquads' terms) | about 2 KB |
| `design_biquad()` and the other design functions | up to 128 bytes | about 1 KB |
| `pack_biquad()` | 240 bytes | about 1 KB |

The calls each function makes inside the library add under 400 bytes to these frames.
