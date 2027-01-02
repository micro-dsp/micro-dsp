# Adding a DAC to the Library

This document describes how to add support for a DAC to micro-dsp. micro-dsp designs a biquad and converts it into
the bytes the DAC's DSP holds, in two calls:

```cpp
#include "micro_dsp_formats.h"
using namespace micro_dsp;

// 1 kHz, +3 dB, Q 1.4 at 96 kHz: the biquad of the TAS58xx equalizer that the manufacturer's tuning software outputs
const DesignResult d = design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                     {.gain_db = 3.0, .q = 1.4});
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, d.biquad, bytes);
if (d.ok && r.ok) write_to_the_dac(bytes, r.bytes_written);
```

Supporting a new DAC takes two things, and neither normally needs new library code:

1. **Biquad formats**: one `BiquadFormat` constant per processing block, in `include/micro_dsp_formats.h`, taken from
   the datasheet. A format says how the block stores a biquad. It is defined as
   `inline constexpr BiquadFormat VENDOR_FAMILY_BLOCK_FORMAT{...};`, and its constructor works out its constants at
   compile time. A format that is not consistent does not compile: for example a coefficient missing from
   `write_order` or named in it twice, a factor that is not +-2^k with k from -8 to 8, or a number that does not fit
   the coefficient's bytes.
2. **A DAC profile**: one `DacProfile` constant in `include/micro_dsp.h`, named `VENDOR_FAMILY_PROFILE`. A profile holds
   the conventions that give biquads matching the output of the manufacturer's tuning software for that DAC, for each
   `FilterType`. `tools/find_conventions` works the conventions out from coefficients exported from the manufacturer's
   tuning software.

The two are independent. A DAC with several processing blocks has one profile and one biquad format per block: the
TAS57xx has two formats, for its EQ and its bass enhancer.

## What you are describing

A **biquad** is one 2nd order filter section with five coefficients:

    H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2)

`design_biquad()` returns b0, b1, b2, a1, a2 in this plain form for every filter type. A DSP stores them in its
own number format, signs, scaling, order and bytes: this is its **format**.

A **processing block** is one part of the DAC's audio processing, named as the datasheet names it, for example "EQ" or
"bass enhancer". Together the blocks make up the DAC's **process flow**, its whole signal path. Most DACs have one
block of biquads. Some have several blocks that store coefficients differently, and each of those gets its own biquad
format, named `VENDOR_FAMILY_BLOCK_FORMAT`: for example `TI_TAS57XX_EQ_FORMAT` and `TI_TAS57XX_BASS_ENHANCER_FORMAT`.

## The biquad format: from the datasheet

The table lists each field of a format, the question it answers, and its value for the TAS58xx EQ. Enumeration values
are written in the tables without their prefix: in code each starts with its enumeration's name, as
`FilterType::FILTER_TYPE_EQUALIZER_BY_Q` or `Padding::PADDING_NONE`.

| Field | Question | Example (TI TAS58xx EQ) |
|---|---|---|
| `integer_bits`, `fraction_bits` | What is the coefficient number format, as the datasheet writes it? "5.27" is 5 and 27, and the integer bits include the sign. | 5, 27 |
| `scale` | How does 1.0 become an integer? `POWER_OF_TWO` makes 1.0 = 2^fraction_bits. `FULL_SCALE` maps the largest value to the largest integer, 0x7FFFFF for 1.23. | `FULL_SCALE` |
| `coefficient_length_bytes` | How many bytes does each coefficient take? One biquad is 5 x this. | 4 |
| `padding` | Where do the spare bytes go when the number is shorter than its bytes, for example 24 bits in 4 bytes? `BEFORE` gives `00 12 34 56`, `AFTER` gives `12 34 56 00`, and otherwise it is `NONE`. | `NONE` |
| `endian` | Which byte comes first? `BIG` puts the most significant byte first, `LITTLE` the least. | `BIG` |
| `overflow` | What happens when a stored b0, b1 or b2 does not fit? `SCALE_NUMERATOR` scales all three down together (the level drops and the shape is kept), and with `STRICT` `pack_biquad()` returns `ok` false. | `SCALE_NUMERATOR` |
| `multiply_by` | What is each plain coefficient multiplied by before it is stored, as the datasheet writes it? `-a1/2` is `a1 = -0.5`. Each factor is +-2^k, with k from -8 to 8. | `{1, 1, 1, -1, -1}` |
| `write_order` | In which order does the DSP read the five coefficients, as `Coefficient` values (`COEFFICIENT_B0` to `COEFFICIENT_A2`)? | `COEFFICIENT_B0`, `COEFFICIENT_B1`, `COEFFICIENT_B2`, `COEFFICIENT_A1`, `COEFFICIENT_A2` |

The table lists worked examples of the fields for four blocks:

| | TI TAS58xx EQ | TI TAS57xx EQ | TI TAS57xx bass enhancer | TI TLV320AIC32x4 DAC biquads |
|---|---|---|---|---|
| Number format | 5.27 | 1.23 | 1.23 | 1.23 |
| Scale | `FULL_SCALE` | `FULL_SCALE` | `FULL_SCALE` | `FULL_SCALE` |
| Bytes, padding | 4, `NONE` | 4, `AFTER` | 4, `AFTER` | 4, `AFTER` |
| `multiply_by` (b0, b1, b2, a1, a2) | 1, 1, 1, -1, -1 | 1, 0.5, 1, -0.5, -1 | 0.5, 0.25, 0.5, -0.5, -1 | 1, 0.5, 1, -0.5, -1 |
| `write_order` | B0 B1 B2 A1 A2 | B0 B1 B2 A1 A2 | A1 A2 B0 B1 B2 | B0 B1 B2 A1 A2 |

Check an application note's sample code before trusting it. SLAA447's example rounds down, where the library rounds to
nearest. Compare the format with coefficients exported from the manufacturer's tuning software.

`pack_biquad()` returns `ok` false and writes nothing when a coefficient is not a number or does not fit, and when the
rounded filter would be unstable. So an unstable filter never reaches the DSP.

## Rounding limits

Rounding to the format sets how low each filter type can go and still match its design. At a low frequency relative
to the sample rate a filter's poles sit close to z = 1, and the format's smallest step moves the filter's frequency, Q
or gain ([FILTERS.md](FILTERS.md#low-frequency-limit-from-rounding)). `test/range_tests.cpp` measures, for each filter
type and each sample rate from 32 to 192 kHz, the frequency above which every setting stays within 0.1 dB of its design
once rounded. For a format the library does not have, give its number format:

```sh
g++ -std=c++20 -O2 -Iinclude -Isrc -Itest test/range_tests.cpp src/micro_dsp.cpp src/micro_dsp_response.cpp src/micro_dsp_formats.cpp -o range_tests
./range_tests --format 2.30
./range_tests --format 1.23 --halve
```

`--format I.F` stores b0, b1, b2, -a1 and -a2 in I integer and F fraction bits with a power of two scale; `--halve`
stores b1 and a1 halved, as the TAS57xx does. a1 reaches -2 at low frequencies, so a format with one integer bit
needs `--halve`. The run takes about 3 minutes and prints a line for each type, as
`2.30 within 0.1 dB above (Hz) at 32k / 44.1k / 48k / 88.2k / 96k / 192k`. Give these limits with the format in the
pull request.

## The DAC profile: from the manufacturer's tuning software

The tuning software of each manufacturer names its filters in its own way, and may define Q or bandwidth differently.
For example, one measures an equalizer's Q at the half gain points and another 3 dB back from the peak. One uses a
Butterworth Q of 1/sqrt(2), and another 0.707.

A caller asks for a `FilterType` ([API.md](API.md#filtertype)). The profile says which formula and which Q give biquads
that match the manufacturer's tuning software for that filter on this DAC. DACs are known to differ in only a few ways,
and those are the profile's fields. The table lists each field, the question it answers, and its values:

| Field | Question | Values |
|---|---|---|
| `equalizer_by_q` | Which formula gives the equalizer by Q of the manufacturer's tuning software? | `RBJ` (the RBJ cookbook peakingEQ) or `ZOLZER` (the Zolzer equalizer) or `ORFANIDIS` (the Orfanidis equalizer, 3 dB from the peak) |
| `equalizer_by_bandwidth` | Which formula gives its equalizer by bandwidth in Hz? | `RBJ`, `ZOLZER` or `ORFANIDIS` |
| `bandwidth_to_q` | How does its equalizer by bandwidth turn the bandwidth in Hz into a Q? | `F_OVER_BW` (Q = f / BW) or `PREWARPED` (Q = pi f / (Fs tan(pi BW / Fs)), [equalizer](FILTERS.md#equalizer)) |
| `band_formula` | Which formulas give its notch, band pass and 2nd order all pass? | `RBJ` or `MITRA` |
| `shelf_rule` | Where does its bass and treble shelf (which has no Q) put the frequency? | `HALF_GAIN` or `BEYOND_6DB` or `FROM_6DB` ([details](FILTERS.md#bass-and-treble-shelf)) |
| `q_butterworth`, `q_bessel` | Which exact Q do its Butterworth and Bessel filters use? (Linkwitz-Riley is Q 0.5 on every DAC.) | for example 1/sqrt(2) or 0.707 |
| `validated_types` | Which filter types match exports of the manufacturer's tuning software? | `filter_type_mask({...})` with those types, or `all_filter_types_except({...})` with the others |

Every profile covers every `FilterType`. The conventions for each filter come from the strongest evidence available
([FILTERS.md](FILTERS.md#how-a-dacs-filters-are-chosen)):

1. exports of the manufacturer's tuning software, whose coefficients the profile's biquads match;
2. where there are no exports, a named reference implementation for that DAC;
3. where there is neither, `STANDARD_PROFILE`, the usual industry conventions.

Each profile below records the source of each filter in its Source column. In that column, "exports" means the
profile's biquads match exports of the manufacturer's tuning software. A filter whose source is a reference
implementation or `STANDARD_PROFILE` has no exports behind it yet. The profile's `validated_types`
names the filter types whose source is exports, and `validated` is true for each of these designs that returns `ok` true
([validated](API.md#validated)).

The limits the manufacturer's tuning software accepts (frequency, gain, Q, bandwidth and ripple) belong with the
profile's documentation. Applying them, by clamping a setting or by not accepting it, is the caller's responsibility.
`design_biquad()` returns `ok` false only for impossible inputs ([FILTERS.md](FILTERS.md#impossible-inputs)), and
`pack_biquad()` only for filters that would be unstable after rounding or that do not fit.

### TI TAS58xx (TAS5805M, TAS5825M)

The profile is `TI_TAS58XX_PROFILE`, and its biquad format is `TI_TAS58XX_EQ_FORMAT`. The first table lists each filter
of the manufacturer's tuning software, the `FilterType` that gives it, the formula and the width it takes, and its
source:

| Filter in the manufacturer's tuning software | `FilterType` | Formula and width | Source |
|---|---|---|---|
| All Pass | not a filter type: `FLAT_BIQUAD` | flat | exports |
| Equalizer (Q Factor) | `EQUALIZER_BY_Q` | Zolzer equalizer, `q` | exports |
| Equalizer (Bandwidth) | `EQUALIZER_BY_BANDWIDTH` | Zolzer equalizer, `bandwidth_hz`, Q = f / BW | exports |
| Peaking EQ | `PEAKING_EQ` | RBJ peaking equalizer, `q` | exports |
| Bass Shelf, Treble Shelf | `BASS_SHELF`, `TREBLE_SHELF` | bass and treble shelf, rule `BEYOND_6DB` | exports |
| Low Shelf, High Shelf | `LOW_SHELF`, `HIGH_SHELF` | RBJ low and high shelf, `q` | exports |
| Low / High Pass, Butterworth (1st order) | `BUTTERWORTH_LOW_PASS_1`, `BUTTERWORTH_HIGH_PASS_1` | 1st order low and high pass | exports |
| Low / High Pass, Variable Q (2nd order) | `VARIABLE_Q_LOW_PASS_2`, `VARIABLE_Q_HIGH_PASS_2` | 2nd order low and high pass, `q` | exports |
| Low / High Pass, Butterworth (2nd order) | `BUTTERWORTH_LOW_PASS_2`, `BUTTERWORTH_HIGH_PASS_2` | 2nd order low and high pass, Q = 1/sqrt(2) | exports |
| Low / High Pass, Linkwitz-Riley (2nd order) | `LINKWITZ_RILEY_LOW_PASS_2`, `LINKWITZ_RILEY_HIGH_PASS_2` | 2nd order low and high pass, Q = 0.5 | exports |
| Low / High Pass, Bessel (2nd order) | `BESSEL_LOW_PASS_2`, `BESSEL_HIGH_PASS_2` | 2nd order low and high pass, Q = 1/sqrt(3) exactly | exports |
| Low / High Pass, Chebyshev (2nd order) | `CHEBYSHEV_LOW_PASS_2`, `CHEBYSHEV_HIGH_PASS_2` | 2nd order Chebyshev low and high pass; `ripple_db` as given (positive) | exports |
| Notch | `NOTCH` | Mitra notch, `bandwidth_hz`, Q = f / BW | exports |
| Band Pass | `BAND_PASS` | Mitra band pass, `bandwidth_hz`, Q = f / BW | exports |
| Phase Shift | `ALL_PASS_2` | Mitra 2nd order all pass, `bandwidth_hz`, Q = f / BW | exports |

The second table lists each `FilterType` that has no filter of its own in the manufacturer's tuning software:

| `FilterType` | Formula and width | Source |
|---|---|---|
| `ALL_PASS_1` | 1st order all pass | reference implementation (its delay) |

The reference implementation for `ALL_PASS_1` is the crossover fork of the ESPHome tas58xx component
(craigmillard86/esphome-tas58xx, branch `crossover`, commit `95d6170b89`, `allpass_delay()`).

Limits: the gain is -24 to +24 dB, from the exports of the manufacturer's tuning software. The frequency is from 1 Hz
to the lower of 20 kHz and 0.49 x the sample rate. Q is 0.1 to 20, and the ripple 0.1 to 3 dB. A bandwidth must be at
least 1 Hz and fit inside that frequency range.

### TI TAS57xx (TAS5754M, TAS5756M)

The profile is `TI_TAS57XX_PROFILE`, and its biquad formats are `TI_TAS57XX_EQ_FORMAT` and
`TI_TAS57XX_BASS_ENHANCER_FORMAT`. The reference implementation is the TAS57xx code of
airplay-esp32, cited below the second table.

The exports are logs of the manufacturer's tuning software for the TAS5754M at 48 kHz, and the profile's biquads match
them exactly. Where the exports show the reference implementation calculating differently, the profile follows the
exports.

The first table lists each filter of the manufacturer's tuning software, the `FilterType` that gives it, the formula and
the width it takes, and its source:

| Filter in the manufacturer's tuning software | `FilterType` | Formula and width | Source |
|---|---|---|---|
| All Pass | not a filter type: `FLAT_BIQUAD` | flat | the definition |
| EQ (Q) | `EQUALIZER_BY_Q` | Orfanidis equalizer, `q` | exports |
| EQ (bandwidth, in Hz) | `EQUALIZER_BY_BANDWIDTH` | Zolzer equalizer, `bandwidth_hz`, Q from the prewarped bandwidth (`PREWARPED`) | exports |
| Bass shelf, Treble shelf | `BASS_SHELF`, `TREBLE_SHELF` | bass and treble shelf, no Q; rule `FROM_6DB` | exports |
| Low / High Pass, Butterworth (1st order) | `BUTTERWORTH_LOW_PASS_1`, `BUTTERWORTH_HIGH_PASS_1` | 1st order low and high pass | exports (low pass) |
| Low / High Pass, Variable Q (2nd order) | `VARIABLE_Q_LOW_PASS_2`, `VARIABLE_Q_HIGH_PASS_2` | 2nd order low and high pass, `q` | reference implementation (RBJ cookbook formula) |
| Low / High Pass, Butterworth (2nd order) | `BUTTERWORTH_LOW_PASS_2`, `BUTTERWORTH_HIGH_PASS_2` | 2nd order low and high pass, Q = 0.707 | exports (high pass) |
| Low / High Pass, Linkwitz-Riley (2nd order) | `LINKWITZ_RILEY_LOW_PASS_2`, `LINKWITZ_RILEY_HIGH_PASS_2` | 2nd order low and high pass, Q = 0.5 | reference implementation |
| Low / High Pass, Bessel (2nd order) | `BESSEL_LOW_PASS_2`, `BESSEL_HIGH_PASS_2` | 2nd order low and high pass, Q = 0.58 | exports (low pass) |
| Low / High Pass, Chebyshev (2nd order) | `CHEBYSHEV_LOW_PASS_2`, `CHEBYSHEV_HIGH_PASS_2` | 2nd order Chebyshev low and high pass; `ripple_db` as given (positive) | exports |
| Notch (bandwidth in Hz) | `NOTCH` | Mitra notch, `bandwidth_hz`, Q = f / BW | exports |
| Band Pass (bandwidth in Hz) | `BAND_PASS` | Mitra band pass, `bandwidth_hz`, Q = f / BW | exports |
| Phase Shift (bandwidth in Hz; 2nd order) | `ALL_PASS_2` | Mitra 2nd order all pass, `bandwidth_hz`, Q = f / BW | exports |

The TAS57xx's two equalizers use different formulas, so `EQUALIZER_BY_Q` and `EQUALIZER_BY_BANDWIDTH` give different
biquads on it ([the equalizers of the manufacturer's tuning software](API.md#the-equalizers-of-the-manufacturers-tuning-software)).

The second table lists each `FilterType` that has no filter of its own in the manufacturer's tuning software:

| `FilterType` | Formula and width | Source |
|---|---|---|
| `PEAKING_EQ` | RBJ peaking equalizer, `q` | `STANDARD_PROFILE` |
| `LOW_SHELF`, `HIGH_SHELF` | RBJ low and high shelf, `q`: the shelf of the manufacturer's tuning software has no Q | `STANDARD_PROFILE` |
| `ALL_PASS_1` | 1st order all pass: the "Phase Shift" of the manufacturer's tuning software is 2nd order | reference implementation |

The reference implementation is the TAS57xx code of [airplay-esp32](https://github.com/rbouteiller/airplay-esp32)
(branch `main`, `components/dac_tas57xx/tas57xx_cram.c`, git blob `f2d91188b5`). It gives the Variable Q low and high
pass (the RBJ cookbook formula), the Linkwitz-Riley pair, and `ALL_PASS_1` (`TAS57XX_BQ_PHASE_1`, the bilinear 1st
order all pass).

Limits, from airplay-esp32's TAS57xx code, which clamps to them: the gain is -15 to +12 dB. The frequency is from 1 Hz
to the lower of 20 kHz and 0.49 x the sample rate. Q is 0.01 to 100. For the EQ (Q), the Q is raised so that the half
bandwidth w0 / 2Q is at most 1.5533 radians.

### TI TLV320AIC3xxx (TLV320AIC3204)

The profile is `TI_AIC3XXX_PROFILE`, and its biquad format for the DAC biquads of the TLV320AIC3204 is
`TI_AIC32X4_EQ_FORMAT`.

The exports are from the manufacturer's tuning software for its TLV320AIC3xxx codecs: 79 filters at 44.1 and 48 kHz, 24
of them in 24 bit words, with at least one of every filter in the first table. The profile's biquads, rounded toward
zero as that software rounds them, give every exported word. The library rounds to nearest, so its packed 24 bit words
can differ from the exported ones by 1 LSB.

The first table lists each filter of the manufacturer's tuning software, the `FilterType` that gives it, the formula and
the width it takes, and its source:

| Filter in the manufacturer's tuning software | `FilterType` | Formula and width | Source |
|---|---|---|---|
| EQ (bandwidth, in Hz) | `EQUALIZER_BY_BANDWIDTH` | Zolzer equalizer, `bandwidth_hz`, Q from the prewarped bandwidth (`PREWARPED`) | exports |
| Bass Shelf, Treble Shelf | `BASS_SHELF`, `TREBLE_SHELF` | bass and treble shelf, no Q; rule `FROM_6DB` | exports |
| Low / High Pass, Butterworth (1st order) | `BUTTERWORTH_LOW_PASS_1`, `BUTTERWORTH_HIGH_PASS_1` | 1st order low and high pass | exports |
| Low / High Pass, Variable Q (2nd order) | `VARIABLE_Q_LOW_PASS_2`, `VARIABLE_Q_HIGH_PASS_2` | 2nd order low and high pass, `q` | exports |
| Low / High Pass, Butterworth (2nd order) | `BUTTERWORTH_LOW_PASS_2`, `BUTTERWORTH_HIGH_PASS_2` | 2nd order low and high pass, Q = 0.707 | exports |
| Low / High Pass, Linkwitz-Riley (2nd order) | `LINKWITZ_RILEY_LOW_PASS_2`, `LINKWITZ_RILEY_HIGH_PASS_2` | 2nd order low and high pass, Q = 0.5 | exports |
| Low / High Pass, Bessel (2nd order) | `BESSEL_LOW_PASS_2`, `BESSEL_HIGH_PASS_2` | 2nd order low and high pass, Q = 0.58 | exports |
| Notch (bandwidth in Hz) | `NOTCH` | Mitra notch, `bandwidth_hz`, Q = f / BW | exports |
| Phase Shift (2nd order) | `ALL_PASS_2` | Mitra 2nd order all pass, `bandwidth_hz`, Q = f / BW | exports |

The second table lists each `FilterType` that has no filter of its own in the manufacturer's tuning software:

| `FilterType` | Formula and width | Source |
|---|---|---|
| `EQUALIZER_BY_Q`, `PEAKING_EQ` | RBJ peaking equalizer, `q` | `STANDARD_PROFILE` |
| `LOW_SHELF`, `HIGH_SHELF` | RBJ low and high shelf, `q` | `STANDARD_PROFILE` |
| `CHEBYSHEV_LOW_PASS_2`, `CHEBYSHEV_HIGH_PASS_2` | 2nd order Chebyshev low and high pass; `ripple_db` as given (positive) | `STANDARD_PROFILE` |
| `BAND_PASS` | Mitra band pass, `bandwidth_hz`, Q = f / BW | the profile's `band_formula`, which its notch and all pass set |
| `ALL_PASS_1` | 1st order all pass | `STANDARD_PROFILE` |

The notch of the manufacturer's tuning software for this codec multiplies b0, b1 and b2 by its gain setting. `NOTCH`
takes no gain on any profile, so for a notch with a gain the caller multiplies b0, b1 and b2 by
`db_to_linear(gain_db)`.

Limits: the exports cover 100 Hz to 20 kHz and -10 to +12 dB. The TLV320AIC3204's 1.23 coefficients hold every cut, and
a boost is scaled down to fit ([Boosts on the TAS57xx](API.md#boosts-on-the-tas57xx)). The number of biquads depends on
the codec's processing block.

### TI PCM512x (PCM5121, PCM5122)

The profile is `TI_PCM512X_PROFILE`, and its biquad format is `TI_PCM512X_EQ_FORMAT`, for the biquads of the DAC's fixed
audio processing flow (program 5).

- `TI_PCM512X_EQ_FORMAT` is an alias for `TI_AIC32X4_EQ_FORMAT` since both DACs store a biquad in the same way
  ([biquad formats](FILTERS.md#biquad-formats)).
- `TI_PCM512X_PROFILE` makes the same choices as `TI_AIC3XXX_PROFILE`, so every filter in the tables above gives the
  same biquad. `validated` is false for each of its designs until filter formulas for the PCM512x can be confirmed.

Limits, from the datasheet: program 5 runs at sample rates up to 48 kHz. It has six EQ biquads, and the left and right
channels share their coefficients. The 1.23 coefficients hold every cut, and a boost is scaled down to fit
([Boosts on the TAS57xx](API.md#boosts-on-the-tas57xx)).

The formulas and their published sources are described in [FILTERS.md](FILTERS.md).

## A DAC defined in your own project

A profile and a biquad format are plain constants, so a project can define them in its own code and use a DAC the
library does not list, without a change to the library:

```cpp
constexpr DacProfile MY_DAC_PROFILE{/* the fields of the table above */};
constexpr BiquadFormat MY_DAC_EQ_FORMAT{/* the fields of the biquad format table */};

const DesignResult d = design_biquad(48000.0, MY_DAC_PROFILE, FilterType::FILTER_TYPE_BASS_SHELF, 100.0,
                                     {.gain_db = 3.0});
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult r = pack_biquad(MY_DAC_EQ_FORMAT, d.biquad, bytes);
```

The TLV320AIC3204's profile and format, defined this way, give the same bytes as the built-in ones. Three rules apply:

- The format is passed to `pack_biquad(format, ...)`; naming it in the call, `pack_biquad<FORMAT>()`, is for the
  built-in formats ([pack_biquad](API.md#pack_biquad)).
- The profile chooses among the formulas the library has.
- In a build with `MICRO_DSP_SELECTED_PROFILES`, the profile can use the formulas that the selected profiles use
  ([build options](API.md#build-options)).

A DAC that others can use is welcome in the library: see
[what a pull request requires](#a-pull-request-for-a-new-dac-requires).

## Finding the profile from exported biquads

Set a few filters of each kind in the manufacturer's tuning software, export the coefficients it outputs, and run
`tools/find_conventions` on them. It tries every formula of the library with every Q rule and reports which ones
reproduce every filter. It then prints a table of the formula and Q for each filter of the manufacturer's tuning
software, from which the profile's fields follow.

1. Write the filters in a CSV file, one per line (see `tools/sample_export.csv`):
   `sample_rate, filter, frequency, gain_db, q, bandwidth, ripple_db, b0, b1, b2, a1, a2`.
   `filter` is the name the manufacturer's tuning software gives the filter. The coefficients must be in the plain form
   above. Convert the exported numbers to decimals by dividing by the value of 1.0, then undo the biquad
   format's `multiply_by` and order. A small script is usually enough.
2. Build and run `find_conventions` (the first line is one build command):

       g++ -std=c++20 -O2 -Iinclude -Isrc tools/find_conventions.cpp src/micro_dsp.cpp src/micro_dsp_response.cpp src/micro_dsp_formats.cpp -o find_conventions
       ./find_conventions my_export.csv 23

   The number is the DAC's fraction bits: both sides are compared after rounding to them. A third number allows a
   difference of that many LSB. The default is 1, because the manufacturer's tuning software may round slightly
   differently from the library.

Without an export, look the definitions up in the documentation of the manufacturer's tuning software, and check them
against coefficients from the datasheet or an application note.

## A pull request for a new DAC requires

A pull request that adds a DAC includes the following:

- The biquad format constants (one per processing block), in `include/micro_dsp_formats.h`, with a source comment above
  each: the datasheet or application note, and the section, for every fact of the biquad format.
- For each biquad format, a `template PackResult pack_biquad<...>` line at the end of `src/micro_dsp_formats.cpp`, so a
  caller can name the format in the call ([pack_biquad](API.md#pack_biquad)), and the format in `test/named_format.cpp`.
- The `DacProfile` constant, in `include/micro_dsp.h`, and its table in this file. The table gives, for each filter,
  the filter of the manufacturer's tuning software, the `FilterType`, the formula, the width and the source. It names the software
  and the version the coefficients come from, and the reference implementation if one is used.
- Evidence: the CSV file you ran `find_conventions` on and its output, or, without an export, coefficients from the
  datasheet or an application note. `validated_types` names only the filter types that the exports show.
- If the C interface should offer the new biquad formats, a handle for each in `include/micro_dsp_c.h` and
  `src/micro_dsp_c.cpp`.

## What a biquad format does not cover

Things that are not about storing one biquad stay with the caller: the limits of the manufacturer's tuning software, a
DAC that always runs at a fixed rate whatever the input (design at that rate), register addresses and pages, and
checksums.

The manufacturer's tuning software may use a definition of Q or bandwidth that no formula of the library covers.
`find_conventions` then reports that nothing reproduces the filters, and names the closest. Open an issue with the CSV
file, and a formula can be added.

### Writing to a DAC that is playing

A DSP keeps running while its coefficients are written. Each biquad is five coefficients written one after another,
and a change often covers several biquads. So for a moment the DSP can run a filter that is half old and half new,
which gives a click, or a brief burst of gain if that mixture boosts.

Muting first hides this. The DAC's soft mute ramps the volume down over a few milliseconds (the datasheet gives the
rate), so the mute itself does not click. The biquads are then written in silence, and unmuting ramps the volume back up
with every biquad complete. In outline:

```cpp
// Designs and packs every biquad first, so nothing that fails is written and the mute is short
uint8_t bytes[BIQUAD_COUNT][MAX_PACKED_BIQUAD_BYTES];
for (size_t i = 0; i < BIQUAD_COUNT; i++) {
  const DesignResult d = design_biquad(sample_rate, TI_TAS58XX_PROFILE, filter[i], frequency[i], settings[i]);
  const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, d.biquad, bytes[i]);
  if (!d.ok || !r.ok) return false;  // keeps the filters playing now
}
dac_soft_mute(true);       // the DAC ramps the volume down
wait_for_mute_ramp();      // the ramp time from the datasheet's rate
for (size_t i = 0; i < BIQUAD_COUNT; i++)
  dac_write_biquad(i, bytes[i]);  // the five coefficients of biquad i
dac_soft_mute(false);      // the DAC ramps the volume back up
return true;
```

Some DACs have safe-load or double-buffer sequences. Whether to use them is left to the caller to evaluate for the
DAC.
