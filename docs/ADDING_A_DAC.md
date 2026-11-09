# Adding a DAC to the Library

micro-dsp calculates a biquad and stores it as the bytes a DAC holds, in two calls:

```cpp
#include "micro_dsp_formats.h"
using namespace micro_dsp;

// 1 kHz, +3 dB, Q 1.4, as the TAS58xx's manufacturer's tuning tool calculates its equalizer
const Biquad b = design_dac_biquad(DacFilter::EQ_Q, 96000.0, 1000.0, 3.0, 1.4, TI_TAS58XX);
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult r = pack_biquad(TI_TAS58XX_EQ, b, bytes);
if (r.ok) write_to_the_dac(bytes, r.bytes);
```

Supporting a new DAC takes two things, and neither normally needs new library code:

1. **DSP formats**: one `BiquadFormat` constant per processing block in `include/micro_dsp_formats.h`, from the
   datasheet, defined as `inline constexpr BiquadFormat NAME{...};` (its constructor works out its constants at
   compile time). It says how the block stores a biquad. A format that is not consistent (a coefficient missing from
   or twice in `write_order`, a factor of 0, a number that does not fit the coefficient's bytes) does not compile.
2. **A DAC profile**: one `DacProfile` constant in `include/micro_dsp.h`, from the DAC's tuning tool. It says how
   the DAC calculates each `DacFilter`. `tools/find_conventions` works it out from the tool's own coefficients.

The two are independent: a DAC with several processing blocks (the TAS57xx EQ and bass enhancer) has one profile plus
one DSP format per block (the TAS57xx has two)

## What you are describing

A **biquad** is one 2nd order filter section with five coefficients:

    H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2)

`design_formula_biquad()` returns b0, b1, b2, a1, a2 in this plain form for every filter type. A DAC stores them in its
own number format, signs, scaling, order and bytes: its **format**.

A **processing block** is one part of the DAC's audio processing, named as the datasheet names it ("EQ", "bass
enhancer"). Together the blocks make up the DAC's **process flow**, its whole signal path. Most DACs have one block
of biquads; some have several that store coefficients differently, and each of those gets its own DSP format, named
`VENDOR_FAMILY_BLOCK`: for example `TI_TAS57XX_EQ` and `TI_TAS57XX_BASS_ENHANCER`.

## The DSP format: from the datasheet

| Field | Question | Example (TI TAS58xx EQ) |
|---|---|---|
| `chip_family` | Vendor, family, the DACs it covers | `"TI TAS58xx (TAS5805M, TAS5825M)"` |
| `processing_block` | The block, as the datasheet names it | `"EQ"` |
| `integer_bits`, `fraction_bits` | The coefficient number format, as the datasheet writes it ("5.27" is 5 and 27; the integer bits include the sign) | 5, 27 |
| `scale` | How 1.0 becomes an integer: `POWER_OF_TWO` (1.0 = 2^fraction_bits) or `FULL_SCALE` (the largest value maps to the largest integer: 0x7FFFFF for 1.23) | `FULL_SCALE` |
| `coefficient_length_bytes` | Bytes per coefficient; one biquad is 5 x this | 4 |
| `padding` | When the number is shorter than its bytes (24 bits in 4 bytes): `BEFORE` gives `00 12 34 56`, `AFTER` gives `12 34 56 00`; else `NONE` | `NONE` |
| `endian` | `BIG` (most significant byte first) or `LITTLE` | `BIG` |
| `overflow` | When a stored b0, b1 or b2 does not fit: `SCALE_NUMERATOR` scales all three down together (the level drops, the shape is kept), `STRICT` fails | `SCALE_NUMERATOR` |
| `multiply_by` | What each plain coefficient is multiplied by before it is stored, as the datasheet writes it: `-a1/2` is `a1 = -0.5` | `{1, 1, 1, -1, -1}` |
| `write_order` | The order the DAC reads the five, as `Coefficient` values (`COEFF_B0` to `COEFF_A2`; not `B0`, which is a macro in ESP-IDF and Arduino headers) | `COEFF_B0, COEFF_B1, COEFF_B2, COEFF_A1, COEFF_A2` |

Worked examples:

| | TI TAS58xx EQ | TI TAS57xx EQ | TI TAS57xx bass enhancer | TI TLV320AIC3xxx (example only derived from TI note SLAA447) |
|---|---|---|---|---|
| Number format | 5.27 | 1.23 | 1.23 | 1.15 |
| Scale | `FULL_SCALE` | `FULL_SCALE` | `FULL_SCALE` | `FULL_SCALE` |
| Bytes, padding | 4, `NONE` | 4, `AFTER` | 4, `AFTER` | 2, `NONE` |
| `multiply_by` (b0, b1, b2, a1, a2) | 1, 1, 1, -1, -1 | 1, 0.5, 1, -0.5, -1 | 0.5, 0.25, 0.5, -0.5, -1 | 1, 0.5, 1, -0.5, -1 |
| `write_order` | B0 B1 B2 A1 A2 | B0 B1 B2 A1 A2 | A1 A2 B0 B1 B2 | B0 B1 B2 A1 A2 |

Check an application note's sample code before trusting it: SLAA447's example rounds down, where the library rounds to
nearest; compare with coefficients the DAC's own tool produced.

`pack_biquad()` fails (`ok` false, nothing written) when a coefficient is not a number or does not fit, and when the
rounded filter would be unstable, so an unstable filter never reaches the DAC.

## The DAC profile: from the tuning tool

A DAC's tuning tool names its filters in its own way and may define Q or bandwidth differently: one tool measures an
EQ's Q at the half gain points, another 3 dB back from the peak; one tool's Butterworth Q is 1/sqrt(2), another's
0.707. A caller asks for a `DacFilter`, and the profile says which core `FilterFormula` and Q calculate it on this DAC
([API.md](API.md#dacfilter)). DACs are known to differ in only a few ways, and those are the profile's fields:

| Field | Question | Values |
|---|---|---|
| `eq_q` | Which formula is the tool's equalizer by Q? | `RBJ` (`PEAKING`) or `ZOLZER` (`EQUALIZER`) or `ORFANIDIS` (`PEAKING_3DB_FROM_PEAK`) |
| `eq_bandwidth`, `bandwidth_to_q` | Which formula is its equalizer by bandwidth in Hz, and how does the bandwidth become Q? | as `eq_q`; `F_OVER_BW` (Q = f / BW) or `PREWARPED` (`q_from_prewarped_bandwidth()`) |
| `band` | Which notch, band pass and 2nd order phase shift? | `RBJ` or `MITRA` |
| `shelf_rule` | Where does its bass and treble shelf (no Q) put the frequency? | `HALF_GAIN` or `BEYOND_6DB` or `FROM_6DB` ([details](FILTERS.md#bass-and-treble-shelf)) |
| `q_butterworth`, `q_bessel`, `q_linkwitz_riley` | Which exact Q do its fixed alignments use? | for example 1/sqrt(2) or 0.707 |

Every profile covers every `DacFilter`. Each is calculated from the strongest evidence
([FILTERS.md](FILTERS.md#how-a-dacs-filters-are-chosen)): the manufacturer's coefficients, reproduced exactly; where
there are none, a named reference implementation for that DAC; where there is neither, `STANDARD`, the usual industry
conventions. Each profile below records each filter's source in its Source column. A filter whose source is a reference
implementation or `STANDARD` has no manufacturer's coefficients behind it yet.

The limits the tool accepts (frequency, gain, Q, bandwidth, ripple) belong with the profile's documentation. Applying
them, by clamping or by refusing a setting, is the caller's: the library rejects only what is impossible
([FILTERS.md](FILTERS.md#impossible-inputs)) and filters that would be unstable after rounding.

### TI TAS58xx (TAS5805M, TAS5825M)

`TI_TAS58XX`; DSP formats: `TI_TAS58XX_EQ`.

| DacFilter | Tool filter | Core type, Q | Validation Source |
|---|---|---|---|
| `EQ_Q` | Equalizer (Q Factor) | `EQUALIZER`, as given | manufacturer's coefficients |
| `EQ_BANDWIDTH_HZ` | Equalizer (Bandwidth) | `EQUALIZER`, Q = f / BW | manufacturer's coefficients |
| `PEAKING_EQ` | Peaking EQ | `PEAKING`, as given | manufacturer's coefficients |
| `LOW_SHELF`, `HIGH_SHELF` | Low Shelf, High Shelf | `LOW_SHELF`, `HIGH_SHELF`, as given | manufacturer's coefficients |
| `BASS_SHELF`, `TREBLE_SHELF` | Bass Shelf, Treble Shelf | `BASS_SHELF`, `TREBLE_SHELF`, rule `BEYOND_6DB` | manufacturer's coefficients |
| `LOW_PASS`, `HIGH_PASS` | (the tool sets Q only through the alignments below) | `LOW_PASS`, `HIGH_PASS`, as given | manufacturer's coefficients |
| `BUTTERWORTH_*_PASS_2` | Low / High Pass, Butterworth 2 | `LOW_PASS`, `HIGH_PASS`, Q = 1/sqrt(2) | manufacturer's coefficients |
| `LINKWITZ_RILEY_*_PASS_2` | Low / High Pass, Linkwitz-Riley 2 | `LOW_PASS`, `HIGH_PASS`, Q = 0.5 | manufacturer's coefficients |
| `BESSEL_*_PASS_2` | Low / High Pass, Bessel 2 | `LOW_PASS`, `HIGH_PASS`, Q = 1/sqrt(3) exactly | manufacturer's coefficients |
| `BUTTERWORTH_*_PASS_1` | Low / High Pass, Butterworth 1 | `LOW_PASS_FIRST_ORDER`, `HIGH_PASS_FIRST_ORDER` | manufacturer's coefficients |
| `CHEBYSHEV_*_PASS_2` | Low / High Pass, Chebyshev | `LOW_PASS_CHEBYSHEV`, `HIGH_PASS_CHEBYSHEV`; `ripple_db` as given (positive) | manufacturer's coefficients |
| `NOTCH` | Notch | `NOTCH` (Mitra), Q = f / bandwidth | manufacturer's coefficients |
| `BAND_PASS` | Band Pass | `BAND_PASS` (Mitra), Q = f / bandwidth | manufacturer's coefficients |
| `PHASE_SHIFT_2` | Phase Shift | `PHASE_SHIFT` (Mitra), Q = f / bandwidth | manufacturer's coefficients |
| `PHASE_SHIFT_1` | (none) | `ALL_PASS_FIRST_ORDER` | reference implementation (its delay) |
| `FLAT` | All Pass | flat | manufacturer's coefficients |

`PHASE_SHIFT_1` reference implementation: the crossover fork of the ESPHome tas58xx component
(craigmillard86/esphome-tas58xx, branch `crossover`, commit `95d6170b89`, `allpass_delay()`).

Limits: gain -24 to +24 dB (from the tool's exports); from 1 Hz to the lower of 20 kHz and 0.49 x the sample rate, Q
0.1 to 20, ripple 0.1 to 3 dB, a bandwidth of at least 1 Hz that fits inside that frequency range.

### TI TAS57xx (TAS5754M, TAS5756M)

`TI_TAS57XX`; DSP formats: `TI_TAS57XX_EQ`, `TI_TAS57XX_BASS_ENHANCER`. Reference implementation: airplay-esp32's
TAS57xx code (emlynmac/airplay-esp32s, branch `main-squeezeamp`, `components/dac_tas57xx/tas57xx_cram.c`, git blob
`f2d91188b5`). The manufacturer's coefficients are the tool's logs for TAS5754M at 48 kHz, matched exactly; where they
show the reference implementation calculating differently, the profile follows the logs.

| DacFilter | Tool filter | Core type, Q | Validation Source |
|---|---|---|---|
| `EQ_Q` | EQ (Q) | `PEAKING_3DB_FROM_PEAK`, as given | manufacturer's coefficients |
| `EQ_BANDWIDTH_HZ` | EQ (bandwidth, in Hz) | `EQUALIZER`, Q = `q_from_prewarped_bandwidth()` | manufacturer's coefficients |
| `PEAKING_EQ` | (none) | `PEAKING`, Q as given | `STANDARD` |
| `LOW_SHELF`, `HIGH_SHELF` | (none: the tool's shelf has no Q) | `LOW_SHELF`, `HIGH_SHELF`, Q as given | `STANDARD` |
| `BASS_SHELF`, `TREBLE_SHELF` | Bass shelf, Treble shelf | `BASS_SHELF`, `TREBLE_SHELF`, no Q; rule `FROM_6DB` | manufacturer's coefficients |
| `LOW_PASS`, `HIGH_PASS` | Low / High Pass, variable Q | `LOW_PASS`, `HIGH_PASS`, Q as given | reference implementation |
| `BUTTERWORTH_*_PASS_2` | Low / High Pass, Butterworth 2 | `LOW_PASS`, `HIGH_PASS`, Q = 0.707 | manufacturer's coefficients (high pass) |
| `LINKWITZ_RILEY_*_PASS_2` | Low / High Pass, Linkwitz-Riley | `LOW_PASS`, `HIGH_PASS`, Q = 0.5 | reference implementation |
| `BESSEL_*_PASS_2` | Low / High Pass, Bessel | `LOW_PASS`, `HIGH_PASS`, Q = 0.58 | manufacturer's coefficients (low pass) |
| `BUTTERWORTH_*_PASS_1` | Low / High Pass, Butterworth 1 | `LOW_PASS_FIRST_ORDER`, `HIGH_PASS_FIRST_ORDER` | manufacturer's coefficients (low pass) |
| `CHEBYSHEV_*_PASS_2` | Low / High Pass, Chebyshev | `LOW_PASS_CHEBYSHEV`, `HIGH_PASS_CHEBYSHEV`; `ripple_db` as given (positive) | manufacturer's coefficients |
| `NOTCH` | Notch (bandwidth in Hz) | `NOTCH` (Mitra), Q = f / bandwidth | manufacturer's coefficients |
| `BAND_PASS` | Band Pass (bandwidth in Hz) | `BAND_PASS` (Mitra), Q = f / bandwidth | manufacturer's coefficients |
| `PHASE_SHIFT_2` | Phase Shift (bandwidth in Hz; 2nd order) | `PHASE_SHIFT` (Mitra), Q = f / bandwidth | manufacturer's coefficients |
| `PHASE_SHIFT_1` | (none: the tool's phase shift is 2nd order) | `ALL_PASS_FIRST_ORDER` | reference implementation |
| `FLAT` | All Pass | flat | the definition |

`PHASE_SHIFT_1` reference implementation: airplay-esp32's TAS57xx code (`tas57xx_cram.c`, `TAS57XX_BQ_PHASE_1`, the
bilinear 1st order all pass), at the repository and file named above.

Limits (from airplay-esp32's TAS57xx code, which clamps): gain -15 to +12 dB; from 1 Hz to the lower of 20 kHz and 0.49
x the sample rate; Q 0.01 to 100; for the EQ (Q), Q raised so the half bandwidth w0 / (2 Q) is at most 1.5533 radians.

The formulas behind each core type and their published sources are in [FILTERS.md](FILTERS.md).

## Finding the profile from the tool's coefficients

Set a few filters of each kind in the DAC's tuning tool, save or export the coefficients it calculates, and run
`tools/find_conventions` on them. It tries every core type with every Q rule, reports which reproduce every filter,
and prints a table of each tool filter's core type and Q, from which the profile's fields follow.

1. Write the filters in a CSV file, one per line (see `tools/sample_export.csv`):
   `sample_rate, filter, frequency, gain_db, q, bandwidth, ripple_db, b0, b1, b2, a1, a2`.
   `filter` is the tool's name for it. The coefficients must be in the plain form above: convert the tool's numbers to
   decimals (divide by the value of 1.0), then undo the DSP format's `multiply_by` and order. A small script is usually
   enough.
2. Build and run (one build command):

       g++ -std=c++17 -O2 -Iinclude tools/find_conventions.cpp src/micro_dsp.cpp -o find_conventions
       ./find_conventions my_export.csv 23

   The number is the DAC's fraction bits; both sides are compared after rounding to them. A third number allows a
   difference of that many LSB (a tool may round slightly differently).

Without a tool export, look the definitions up in the tool's documentation and check them against coefficients from
the datasheet or an application note.

## A pull request for a new DAC requires

- The DSP format constants (one per processing block), in `include/micro_dsp_formats.h`, with a source comment above
  each: the datasheet or application note and section for every DSP format fact.
- The `DacProfile` constant, in `include/micro_dsp.h`, and its table in this file: each filter's tool filter, core
  type, Q and source, with the tool and version the coefficients come from, and the reference implementation if one
  is used.
- Evidence: the CSV file you ran `find_conventions` on and its output, or, without a tool export, coefficients from
  the datasheet or an application note.
- If the C interface should offer the new DSP formats, a handle for each in `include/micro_dsp_c.h` and
  `src/micro_dsp_c.cpp`.

## What a DSP format does not cover

Things that are not about storing one biquad stay with the caller: the tool's limits, a DAC that always runs at a
fixed rate whatever the input (design at that rate), register addresses and pages, checksums, and safe-load or
double-buffer sequences. If a tool uses a definition of Q or bandwidth that no core type covers, `find_conventions`
reports that nothing reproduces the filters and names the closest: open an issue with the CSV file, and a core type
can be added.
