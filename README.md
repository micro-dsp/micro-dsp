# micro-dsp

The micro-dsp library designs EQ biquad filter coefficients for DSPs. It turns a filter type, frequency, gain and Q into
the five coefficients of a biquad, converts them to the bytes a DSP holds, and checks the response and headroom of a set
of biquads. It does not process audio. The designs run in double precision.

The docs use these terms:

- **DAC**: the chip, named by its part number, for example the TAS5805M. Some of these chips are amplifiers with a DAC
  and a built-in DSP. The docs call the whole chip the DAC.
- **DSP**: the processor that processes the audio with the biquads, usually built into the DAC.
- The **DAC's DSP**: the DSP of a particular DAC.
- **biquad**: the five coefficients (b0, b1, b2, a1, a2, with a0 = 1) of one filter stage of a DSP, the `Biquad` type.
- **coefficient**: one of a biquad's five numbers, in double precision in a `Biquad` and in fixed point in a DSP.
- **packed biquad**: a biquad in the bytes a DSP's coefficient memory holds, made by `pack_biquad()`.
- **exported biquad**: a biquad output by a manufacturer's tuning software.

The library designs biquads that match the output of the manufacturer's tuning software for three TI DAC families and can
also design biquads according to industry standard filter formulas (RBJ cookbook). For the TAS58xx (TAS5805M, TAS5825M),
using 61 biquads exported from the manufacturer's tuning software, the packed biquads are within 1 LSB of the exported
biquad values, and the response of each biquad is within 0.1 dB of the exported biquad's response or closer to the
exact filter formula result ([Fixed point](docs/FILTERS.md#fixed-point)). For the TAS57xx (TAS5754M, TAS5756M), the
packed biquads match the biquads exported from the manufacturer's tuning software for the TAS5754M byte for byte. For
the TLV320AIC3xxx codecs (TLV320AIC3204), the profile gives the same 24 bit coefficients as the manufacturer's tuning
software, rounded as that software rounds them, for the equalizer set by bandwidth, the bass and treble shelves, the
1st order Butterworth low and high pass, the 2nd order low and high pass (variable Q, Butterworth, Linkwitz-Riley and
Bessel), the notch and the 2nd order all pass ([details](docs/ADDING_A_DAC.md#ti-tlv320aic3xxx-tlv320aic3204)). For the
PCM512x (PCM5121, PCM5122), the biquad format is taken from TI's datasheet and the profile makes the same choices as
the TLV320AIC3xxx's ([details](docs/ADDING_A_DAC.md#ti-pcm512x-pcm5121-pcm5122)).

Where to read more:

- [docs/API.md](docs/API.md): every type, function and build option.
- [docs/API_MAP.md](docs/API_MAP.md): diagrams of what each function takes and gives, and how the functions connect.
- [docs/FILTERS.md](docs/FILTERS.md): the formulas, sources and conventions behind each filter, and their accuracy.
- [docs/ADDING_A_DAC.md](docs/ADDING_A_DAC.md): each DAC profile in detail, and how to add a DAC.
- [docs/CHANGE_LOG.md](docs/CHANGE_LOG.md): what changed in each release, and what to change in a caller's code.

## How it is used

Everything uses one common type, `Biquad`: the five coefficients b0, b1, b2, a1, a2 in double precision, normalised so
a0 = 1. A caller uses the library in three steps ([the whole interface](docs/API_MAP.md#the-whole-interface)):

1. Design a `Biquad`: `design_biquad()` takes the filter type, the frequency and the filter's settings, and the DAC's
   profile, which holds the conventions used to match the DAC's tuning software outputs
   ([Designing a biquad](#designing-a-biquad)).
2. Optionally, check the response of a channel's biquads with `calculate_gain_db()` and `search_peak_gain_db()`
   ([Checking the response and headroom](#checking-the-response-and-headroom)).
3. Prepare the biquad for writing to the DAC's DSP: `pack_biquad()` gives the bytes the DSP's coefficient memory holds
   ([Prepare the biquad for writing to the DAC's DSP](#prepare-the-biquad-for-writing-to-the-dacs-dsp)).

An example:

```cpp
#include "micro_dsp.h"
#include "micro_dsp_formats.h"

using namespace micro_dsp;

// Step 1: the TAS58xx equalizer, 1 kHz, +3 dB, Q 1.4 at 96 kHz, matching the equalizer biquad the manufacturer's
// tuning software for TAS58xx outputs
const DesignResult design = design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                          {.gain_db = 3.0, .q = 1.4});

// Step 3: the 20 bytes the TAS58xx EQ block holds (5.27 fixed point, a1 and a2 negated, scaled as in the output of
// the manufacturer's tuning software)
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult result = pack_biquad(TI_TAS58XX_EQ_FORMAT, design.biquad, bytes);
if (design.ok && result.ok) {
  // write result.bytes_written bytes; result.numerator_scale is below 1.0 when b0, b1, b2 were scaled down to fit
}
```

Step 2 is shown in [Checking the response and headroom](#checking-the-response-and-headroom).

Every function reports whether it succeeded: the design functions return a `DesignResult` (the `biquad` and `ok`),
`search_peak_gain_db()` returns a `PeakResult`, and `pack_biquad()` returns a `PackResult`. On an impossible input `ok`
is false and the biquad is the flat biquad, so nothing harmful reaches the DSP. Each C++ function has a C twin
([Adding micro-dsp to a build](#adding-micro-dsp-to-a-build)).

## Designing a biquad

`design_biquad(sample_rate, dac, type, frequency, settings)` takes the sample rate, a DAC profile and a `FilterType`,
then the frequency and the filter's `FilterSettings` (`gain_db`, `q`, `bandwidth_hz` and `ripple_db`: each filter type
uses the ones its row of the table below shows). The profile holds the conventions that give biquads matching the output
of the manufacturer's tuning software for that DAC ([FilterType](docs/API.md#filtertype)). The arguments are described in
[design_biquad](docs/API.md#design_biquad), and its diagram is in [API_MAP](docs/API_MAP.md#design_biquad).

Some examples:

```cpp
// The same equalizer request for two DACs
const DesignResult eq58 = design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                        {.gain_db = 3.0, .q = 1.4});
const DesignResult eq57 = design_biquad(48000.0, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                        {.gain_db = 3.0, .q = 1.4});
// An 80 Hz Butterworth high pass: the profile sets the Q, so no settings are needed
const DesignResult hp =
    design_biquad(48000.0, TI_TAS57XX_PROFILE, FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2, 80.0, {});
// A notch at 1 kHz, 200 Hz wide
const DesignResult notch =
    design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_NOTCH, 1000.0, {.bandwidth_hz = 200.0});
// An RBJ cookbook low shelf, 120 Hz, +4 dB, Q 0.707 at 48 kHz
const DesignResult shelf = design_biquad(48000.0, STANDARD_PROFILE, FilterType::FILTER_TYPE_LOW_SHELF, 120.0,
                                         {.gain_db = 4.0, .q = 0.707});
```

The table below lists the profiles and the DACs each one is for; `STANDARD_PROFILE` uses the industry conventions of the
RBJ cookbook. An equalizer set by a bandwidth in Hz is the filter type `EQUALIZER_BY_BANDWIDTH`: the profile converts the
bandwidth to a Q by its rule ([one example per equalizer](docs/API.md#the-equalizers-of-the-manufacturers-tuning-software));
`bandwidth_hz_from_octaves()` and `q_from_octaves()` convert a bandwidth in octaves. Each profile's filters, their
sources and the frequency, gain and Q ranges are given in [docs/ADDING_A_DAC.md](docs/ADDING_A_DAC.md); keeping inputs
within those ranges is the caller's responsibility. Adding a DAC means adding a biquad format constant and a profile,
which `tools/find_conventions` can determine using biquads exported from the manufacturer's tuning software.

| Profile | DACs |
|---|---|
| `STANDARD_PROFILE` | industry conventions (RBJ cookbook) |
| `TI_TAS58XX_PROFILE` | TI TAS5805M, TAS5825M |
| `TI_TAS57XX_PROFILE` | TI TAS5754M, TAS5756M |
| `TI_AIC3XXX_PROFILE` | TI TLV320AIC3204 |
| `TI_PCM512X_PROFILE` | TI PCM5121, PCM5122 |

### Filter types

The table below lists each `FilterType`, whether it takes a gain, which width it takes (a Q, a bandwidth in Hz, or none),
and how it reads its frequency and its width. Enumeration values are written in the tables without their prefix: in code
each starts with its enumeration's name, as `FilterType::FILTER_TYPE_EQUALIZER_BY_Q` or `Padding::PADDING_NONE`. The
equalizers and the peaking filter read Q by different rules, so the same Q gives a different width in each: see
[Q of the three peak filters](docs/FILTERS.md#q-of-the-three-peak-filters). Both `q` and `bandwidth_hz` given gives `ok`
false for every filter type.

| `FilterType::FILTER_TYPE_` | Gain | Width | Notes |
|---|---|---|---|
| `EQUALIZER_BY_Q` | yes | `q` | the profile picks the formula: Zolzer *DAFX* peak filter ("Equalizer (Q Factor)" in the manufacturer's tuning software for TAS58xx), Orfanidis peaking filter with Q measured 3 dB back from the peak ("EQ (Q)" for TAS57xx), or the RBJ cookbook peakingEQ |
| `EQUALIZER_BY_BANDWIDTH` | yes | `bandwidth_hz` | the profile picks the formula and how the bandwidth becomes a Q ("Equalizer (Bandwidth)" for TAS58xx, "EQ (bandwidth)" for TAS57xx, "EQ" for TLV320AIC3xxx) |
| `PEAKING_EQ` | yes | `q` | RBJ cookbook peakingEQ ("Peaking EQ" for TAS58xx) |
| `BASS_SHELF`, `TREBLE_SHELF` | yes | none | RBJ cookbook shelf at Q 1/sqrt(2); the profile's shelf rule says where the frequency is: the half gain point, or the point 3 dB short of the full gain beyond +-6 dB ("Bass Shelf" / "Treble Shelf" in the manufacturer's tuning software for TAS58xx) |
| `LOW_SHELF`, `HIGH_SHELF` | yes | `q` | RBJ cookbook |
| `BUTTERWORTH_LOW_PASS_1`, `BUTTERWORTH_HIGH_PASS_1` | yes, pass band level | none | Mitra 1st order Butterworth (6 dB per octave), -3 dB at the frequency |
| `VARIABLE_Q_LOW_PASS_2`, `VARIABLE_Q_HIGH_PASS_2` | yes, pass band level | `q` | RBJ cookbook LPF / HPF; the level at the frequency is 20 log10(Q) dB; two in series at Q 0.707 give LR4 |
| `BUTTERWORTH_LOW_PASS_2`, `BUTTERWORTH_HIGH_PASS_2` | yes, pass band level | none | 2nd order at the profile's Butterworth Q (-3.01 dB at the frequency) |
| `LINKWITZ_RILEY_LOW_PASS_2`, `LINKWITZ_RILEY_HIGH_PASS_2` | yes, pass band level | none | 2nd order at Q 0.5, Linkwitz-Riley LR2 (-6.02 dB at the frequency) |
| `BESSEL_LOW_PASS_2`, `BESSEL_HIGH_PASS_2` | yes, pass band level | none | 2nd order at the profile's Bessel Q, 1/sqrt(3) (-4.77 dB at the frequency: it is the phase matched pole frequency, not the -3 dB point) |
| `CHEBYSHEV_LOW_PASS_2`, `CHEBYSHEV_HIGH_PASS_2` | yes, pass band level | none (`ripple_db` instead, default 0.5 dB) | Orfanidis 2nd order Chebyshev type I; the frequency is the ripple band edge |
| `NOTCH`, `BAND_PASS` | no | `bandwidth_hz` | the profile picks the formula: Mitra (Q = frequency / bandwidth_hz, the band pass centred) or RBJ cookbook (0 dB peak BPF, not centred) |
| `ALL_PASS_1` | no | none | Mitra 1st order all pass, -90 degrees at the frequency |
| `ALL_PASS_2` | no | `bandwidth_hz` | 2nd order all pass, -180 degrees at the frequency; Mitra or RBJ cookbook APF as the profile picks |

A design's result also says whether it is confirmed against its primary source, as `validated`
([details](docs/API.md#validated)). For a DAC's profile, it is true for the filter types that match exports of the
manufacturer's tuning software. `STANDARD_PROFILE`, the gain biquad and the Linkwitz transform are designed according to
published formulas, which the library's tests and validation check against, so `validated` is true for each of these
designs that returns `ok` true.

The flat biquad and a gain are not filter types: `FLAT_BIQUAD` is the flat biquad as a constant, and
`design_gain_biquad()` designs a biquad that only scales ([Crossover and alignment helpers](#crossover-and-alignment-helpers)).

Accuracy is judged against the exact filter formula result: the response of the biquad in double precision, before
rounding to fixed point ([Accuracy](docs/FILTERS.md#accuracy)).

### Input ranges

Every filter type is stable and correct for sample rates 32 to 192 kHz, frequencies from 5 Hz to the lower of 20 kHz and
0.49 of the sample rate, gains +-24 dB and Q 0.1 to 20. An impossible input gives `ok` false with the flat biquad. The
impossible inputs are:

- a rate, gain, ripple, Q or bandwidth that is not a finite number;
- a rate, a Chebyshev ripple, or the Q or bandwidth the filter type takes, that is not above 0;
- both `q` and `bandwidth_hz` given;
- a frequency that is not between 0 and Nyquist;
- a band wider than everything up to Nyquist. For the notch, band pass, all pass and the Orfanidis equalizer, that is
  a half bandwidth w0 / 2Q of 90 degrees or more;
- a centred band pass that reaches below 0 Hz or above Nyquist.

Fixed point rounding limits the low end: at low frequencies relative to the sample rate, rounding can no longer place
the poles accurately; see [docs/FILTERS.md](docs/FILTERS.md#ranges) for how low each type stays within 0.1 dB
in 5.27 and 1.23.

## Prepare the biquad for writing to the DAC's DSP

A DSP does not take a `Biquad` as it is designed: it holds each coefficient as a fixed point number, in its own signs,
scaling, order and byte order. `pack_biquad(format, biquad, bytes)` (in `micro_dsp_formats.h`) converts a `Biquad` into
exactly the bytes the DSP's coefficient memory holds, ready to write to the DAC. `pack_biquad()` returns `ok` false and
writes no bytes for anything that would clip or give an unstable filter.

An example:

```cpp
#include "micro_dsp_formats.h"

// 1 kHz, +3 dB, Q 1.4: the equalizer biquad that the manufacturer's tuning software for TAS58xx outputs
const DesignResult d = design_biquad(96000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 1000.0,
                                     {.gain_db = 3.0, .q = 1.4});
uint8_t bytes[MAX_PACKED_BIQUAD_BYTES];
const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, d.biquad, bytes);  // r.bytes_written is 20 for the TAS58xx
```

A firmware made for one DAC can name the format in the call instead,
`pack_biquad<TI_TAS58XX_EQ_FORMAT>(d.biquad, bytes)`. The bytes are the same and the code is smaller
([pack_biquad](docs/API.md#pack_biquad)).

The table below lists the biquad formats `pack_biquad()` takes and, for each one, the DSP and the biquads it is for.
The TAS57xx, the TLV320AIC3204 and the PCM512x store b0 in 1.23 (-1 to just under 1), so every boost is scaled down to
fit and its level drops by `numerator_scale`. The caller makes the level up after the EQ, with the DAC's volume or a
later gain stage, or sets the EQ by cutting rather than boosting ([details](docs/API.md#boosts-on-the-tas57xx)). In 5.27
the gains that fit each type without scaling are listed in [FILTERS.md](docs/FILTERS.md#gains-that-fit-without-scaling).
The arguments are described in [pack_biquad](docs/API.md#pack_biquad), and its diagram is in
[API_MAP](docs/API_MAP.md#pack_biquad).

| Biquad format | DSP |
|---|---|
| `TI_TAS58XX_EQ_FORMAT` | TI TAS5805M, TAS5825M: the EQ biquads |
| `TI_TAS57XX_EQ_FORMAT` | TI TAS5754M, TAS5756M: the EQ biquads |
| `TI_TAS57XX_BASS_ENHANCER_FORMAT` | TI TAS5754M, TAS5756M: the bass enhancer's biquads |
| `TI_AIC32X4_EQ_FORMAT` | TI TLV320AIC3204: the DAC biquads |
| `TI_PCM512X_EQ_FORMAT` | TI PCM5121, PCM5122: the biquads of process flow 5 |

### Coefficients that do not fit

`pack_biquad()` checks that each coefficient fits the format's number range. The table below shows, for each `Overflow`
setting of the biquad format, what happens when b0, b1 or b2 does not fit and when a1 or a2 does not fit. A failed
`pack_biquad()` sets `ok` to false and writes no bytes. Nothing is ever clipped: clipping one coefficient changes the
filter's shape or makes it unstable. A coefficient that is not a number fails, and so does a filter whose rounded a1 and
a2 would be unstable (rounding can do that at very low frequencies relative to the sample rate), so an unstable filter
never reaches the DSP.

| `Overflow::OVERFLOW_` | b0, b1 or b2 does not fit | a1 or a2 does not fit |
|---|---|---|
| `SCALE_NUMERATOR` (default) | b0, b1 and b2 are scaled down together so that the largest fits: the shape is kept and the level drops by `numerator_scale` (make the level up elsewhere, for example with a later gain stage, or log it) | `pack_biquad()` fails |
| `STRICT` | `pack_biquad()` fails | `pack_biquad()` fails |

### Other storage conventions

The design functions return the textbook form, normalised so a0 = 1: H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2
z^-2). How a DSP stores the coefficients (signs, scaling, order, number format) is its storage convention. Each
convention is the textbook form multiplied by constants. The biquad format holds these constants, and `pack_biquad()`
applies them as it packs the biquad. For example:

- a1 and a2 negated (y = b0 x + b1 x1 + b2 x2 + a1 y1 + a2 y2): set by a factor of -1 in the `multiply_by` field of the
  format.
- b1 and a1 stored halved (to keep every value within plus or minus 1): set by a factor of 0.5 in the `multiply_by`
  field of the format, as in `TI_TAS57XX_EQ_FORMAT`.
- A different unit of 1: set by the `scale` field of the format.

### Coefficients from elsewhere, polarity and bypass

The following shows how to pack coefficients from another source, invert the polarity and bypass a biquad.

- Coefficients from elsewhere: a `Biquad` can be made directly from six coefficients (b0, b1, b2, a0, a1, a2 from
  another program or library) and packed without a design call. Divide each by a0 and keep a1 and a2 in the signs of the
  textbook form:

  ```cpp
  const Biquad raw{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
  const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, raw, bytes);
  ```

- Polarity inversion: design the biquad, then negate b0, b1 and b2, then pack it. Negating a coefficient changes only
  its sign, so the inverted biquad has exactly the same gain at every frequency:

  ```cpp
  DesignResult d = design_biquad(48000.0, STANDARD_PROFILE, FilterType::FILTER_TYPE_VARIABLE_Q_LOW_PASS_2, 2500.0, {.q = 0.707});
  d.biquad.b0 = -d.biquad.b0;
  d.biquad.b1 = -d.biquad.b1;
  d.biquad.b2 = -d.biquad.b2;
  const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, d.biquad, bytes);
  ```

  Or design a biquad that only inverts, and write it into a spare biquad of the same channel: one that the channel's
  EQ does not use. `design_gain_biquad(gain_db, invert)` takes the gain in dB and whether to invert the polarity. A gain
  of 0 dB with `invert` true gives a biquad that only inverts (b0 = -1):

  ```cpp
  const DesignResult invert = design_gain_biquad(0.0, true);
  const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, invert.biquad, bytes);  // write the bytes to the spare biquad
  ```

- Bypass: the flat biquad (b0 = 1, the others 0) passes the signal unchanged. `FLAT_BIQUAD` is the flat biquad as a
  constant, so it can be packed with no design call:

  ```cpp
  const PackResult r = pack_biquad(TI_TAS58XX_EQ_FORMAT, FLAT_BIQUAD, bytes);
  ```

## Checking the response and headroom

These functions take the biquads of a channel in series, as a list (a `std::span` of `Biquad`, for example an array of a
channel's EQ biquads) or as one biquad. Diagrams are in [API_MAP](docs/API_MAP.md#calculate_gain_db).

- `calculate_gain_db(sample_rate, biquads, frequency)` gives the gain in dB of the biquads at one frequency. Use it to
  draw a response curve or to compare with a measurement. It uses the RBJ cookbook's form in sin^2(w / 2), which stays
  accurate at low frequencies.
- `search_peak_gain_db(sample_rate, biquads, f_start, f_stop)` gives the highest gain of the biquads over a range and
  the frequency where it is. To find whether a set of boosts can clip the DSP: it first steps through the range at 24
  points an octave to find each local maximum, then narrows in on each one by repeatedly shrinking the interval around
  it (a golden-section search), which finds sharp peaks (high Q, or near Nyquist) that lie between two steps. Its
  accuracy is in [FILTERS.md](docs/FILTERS.md#peak-search). With `along` true (a fifth argument, false by default) it
  gives the highest level along the list instead: at its input or after any of its biquads. It takes up to 16 biquads
  that are not flat (flat ones are skipped).
- `peak_search_fits(biquads)` returns whether a list is within the limit of 16 biquads that are not flat.

An example:

```cpp
// A channel of three biquads: a bass shelf, an equalizer and a high pass
const std::array<Biquad, 3> channel{
    design_biquad(48000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_BASS_SHELF, 100.0, {.gain_db = 6.0}).biquad,
    design_biquad(48000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_EQUALIZER_BY_Q, 3000.0, {.gain_db = 4.0, .q = 2.0})
        .biquad,
    design_biquad(48000.0, TI_TAS58XX_PROFILE, FilterType::FILTER_TYPE_BUTTERWORTH_HIGH_PASS_2, 30.0, {}).biquad};
const PeakResult peak = search_peak_gain_db(48000.0, channel, 20.0, 20000.0);
if (peak.ok && peak.gain_db > 0.0) {
  // the channel can clip at peak.frequency: lower its level by peak.gain_db
}
```

## Crossover and alignment helpers

These design functions help with the drivers of a speaker. Each returns a `DesignResult` and is linked into the firmware
only when called.

- `design_linkwitz_transform(sample_rate, f0, q0, fp, qp)` gives the biquad that moves a sealed box's resonance f0, q0
  to fp, qp, as published by Siegfried Linkwitz (linkwitzlab.com). The low frequency gain is (f0 / fp)^2.
- `design_gain_biquad(gain_db, invert = false)` gives a biquad that only scales (b0 = 10^(gain_db / 20), negated for
  polarity). Use it for a driver's level trim and polarity, and write it into one of the biquads of that driver's
  channel on the DSP.
- `all_pass_frequency_from_delay(sample_rate, delay_seconds, at_frequency = 0)` returns the frequency at which to design
  `FILTER_TYPE_ALL_PASS_1` so that it gives the delay asked for at DC, or the phase of that delay at
  `at_frequency` (for example a crossover frequency), for a driver's time alignment; it returns 0 for an impossible
  input. The all pass is not a true delay: it matches the delay at the one frequency chosen.

An example:

```cpp
// A tweeter 36 mm in front of the woofer, crossed over at 2.5 kHz on a 96 kHz DSP
// The delay is the distance over the speed of sound: 0.036 m / 343 m/s, about 105 us
const double fc = all_pass_frequency_from_delay(96000.0, 0.036 / 343.0, 2500.0);
const DesignResult align = design_biquad(96000.0, STANDARD_PROFILE, FilterType::FILTER_TYPE_ALL_PASS_1, fc, {});
```

## Adding micro-dsp to a build

- ESP-IDF: add it from the ESP Component Registry
  ([micro-dsp/micro-dsp](https://components.espressif.com/components/micro-dsp/micro-dsp)) with
  `idf.py add-dependency "micro-dsp/micro-dsp^0.5.1"`, which adds it to the project's `idf_component.yml`, or copy it
  into the project's `components/` folder; it is tested with ESP-IDF 5.5.4 and 6.1.1 and needs 5.5.4 or later.
- ESPHome (ESP-IDF framework): in the external component's `__init__.py`, call
  `add_idf_component(name="micro-dsp/micro-dsp", ref="0.5.1")` from `esphome.components.esp32`.
- PlatformIO, any framework including Arduino: add it to `lib_deps` (`library.json`); it builds with C++20, and the code
  that includes it needs C++20 too (`build_unflags = -std=gnu++17`, `build_flags = -std=gnu++20`).
- Other builds: compile `src/micro_dsp.cpp` and `src/micro_dsp_response.cpp` with `include/` on the include path
  (C++20). For `pack_biquad()` and the formats, also compile `src/micro_dsp_formats.cpp`.
- From C: include `micro_dsp_c.h` and also compile `src/micro_dsp_c.cpp` and `src/micro_dsp_formats.cpp`. Each C++
  function has a C function of the same name with a `micro_dsp_` prefix (`micro_dsp_design_biquad()`,
  `micro_dsp_pack_biquad()`), with the same arguments and results (a list is passed as a pointer and a count, and a
  buffer as a pointer and its size). C++ callers link the C interface only if they call it.

### Smaller builds

Every filter type is built for every profile by default. A firmware that uses a fixed set of filter types, or designs for
a fixed set of profiles (known when it is compiled, not chosen at run time), can build only those. Add the compiler flag
`-DMICRO_DSP_SELECTED_FILTER_TYPES` and one flag `-DMICRO_DSP_WITH_<FILTER_TYPE>` per filter type, and the flag
`-DMICRO_DSP_SELECTED_PROFILES` and one flag `-DMICRO_DSP_WITH_PROFILE_<PROFILE>` per profile, to the flags the library is
compiled with. `<FILTER_TYPE>` is the `FilterType` value without `FILTER_TYPE_`, for example
`-DMICRO_DSP_WITH_EQUALIZER_BY_Q` and `-DMICRO_DSP_WITH_LOW_SHELF`. `<PROFILE>` is the profile's name without `_PROFILE`,
for example `-DMICRO_DSP_WITH_PROFILE_TI_TAS58XX`. The build holds the formulas that the selected filter types use on the
selected profiles. Naming the biquad format in the call, `pack_biquad<TI_TAS58XX_EQ_FORMAT>(biquad, bytes)`, makes
`pack_biquad()` smaller and needs no flag ([pack_biquad](docs/API.md#pack_biquad)). Where the flags go depends on the
build:

- PlatformIO: add them to the `build_flags` line of `platformio.ini`.
- ESP-IDF: add them in the project's `CMakeLists.txt` with
  `idf_build_set_property(COMPILE_OPTIONS "-DMICRO_DSP_SELECTED_FILTER_TYPES" APPEND)` and one such line per flag.
- ESPHome code generation: add each one with `cg.add_build_flag("-DMICRO_DSP_WITH_EQUALIZER_BY_Q")` (`cg.add_define()`
  writes ESPHome's `defines.h`, which the library does not read).

Filter types and formulas not built are left out of the code and give `ok` false with the flat biquad ([build
options](docs/API.md#build-options)). With version 0.5.0 on an ESP32 (GCC 15.2, `-Os`), the design code in
a linked firmware (`design_biquad()` with what it calls, linked with `--gc-sections`, the maths library's functions not
included) is about 6.7 KB with every filter type on every profile, about 3.7 KB with the equalizer by Q, the low and high
shelf and the low and high pass on `TI_TAS58XX_PROFILE` only, and about 2.5 KB with the equalizer by Q alone on that
profile; on an ESP32-S3 it is within 10 bytes of these.

### Chips, tasks and stack

- Chips: the sizes, speeds and stack figures in these documents are from an ESP32 (Xtensa, 240 MHz). The designs are
  double precision, which no ESP32 has in hardware, so they run in
  software on every ESP32. The peak search sweeps in single precision and the refinement of each peak is double
  precision and runs in software on every chip.
- Tasks: any number of FreeRTOS tasks can call micro-dsp functions at once (the library has no global or static
  variables that change); call them from a task, not an interrupt handler.
- Stack: the peak search needs about 2 KB of stack, and the other functions need about 1 KB
  ([details](docs/API.md#tasks-interrupts-and-stack)).

Double precision is used throughout because a float's 24 bit mantissa cannot hold the 27 fraction bits of a 5.27
coefficient of the TAS58xx. A float can hold the 23 fraction bits of the 1.23 coefficients of the TAS57xx, the
TLV320AIC3204 and the PCM512x; double precision is used for them too, so that one set of formulas, as published, serves
every DAC. The library has its own sin and cos for its range of angles (fdlibm's kernels, in `src/trig.h`), which are
much smaller in flash than the maths library's sin and cos, so from the maths library it uses only exp and sqrt, and
atan, which only `all_pass_frequency_from_delay()` calls.

## Why more than Espressif's ESP-DSP library is needed

Espressif's ESP-DSP library processes audio on the ESP32. Its `dsps_biquad_gen_*` functions design biquads for its own
filters. The DSP in a DAC needs more: in precision, in filters and in what is done for it, as described below.

### Precision

ESP-DSP designs in single precision, which has a 24 bit mantissa; a 5.27 coefficient has 27 fraction bits. At low corner
frequencies this moves the filter away from the one produced by the manufacturer's tuning software. A level change of
about 1 dB is the smallest that most listeners notice ([sources on audibility](#sources)). Every difference that is
above 1 dB is therefore audible. For example, a bass shelf at 40 Hz on a 96 kHz DSP shapes the range of a bass
guitar's lowest note (E, 41 Hz) and of a kick drum (about 50 to 60 Hz). An error of several dB in this range is plainly
heard as too much or too little bass. The table below shows the largest difference in response between ESP-DSP's
formulas rounded to 5.27 and that filter, by corner frequency, for Q 0.5 to 10 and gains up to +-12 dB:

| Corner frequency | Low and high shelf, 48 / 96 kHz | Low and high pass, 48 / 96 kHz |
|---|---|---|
| 10 to 49 Hz | 8.9 / 20.5 dB | 1.3 / 9.1 dB |
| 50 to 99 Hz | 0.4 / 1.6 dB | 0.2 / 0.6 dB |

### Filters

The table below lists the DSP filters that micro-dsp has beyond ESP-DSP's filters, and what each is needed for:

| micro-dsp has | Needed for |
|---|---|
| Boost and cut equalizers (ESP-DSP's `peakingEQ` has no gain: it is a band pass with 0 dB at the peak) | parametric EQ |
| Bass and treble shelves set by frequency and gain | tone controls |
| 1st order low and high pass, Butterworth, Linkwitz-Riley, Bessel and Chebyshev, pass band gain on the low and high passes | crossovers and level matching between drivers |
| 1st order all pass, the Linkwitz transform | phase alignment, extending a driver's bass |

### For the DSP

The table below lists what micro-dsp does for a DSP and why each is needed:

| micro-dsp does | Needed to |
|---|---|
| Each DAC's definitions of Q and bandwidth: for its equalizer by bandwidth (the profile's `bandwidth_to_q`), and for its notch and band pass (the profile's band formula) | give the filter set in the DAC's tuning software |
| Packs to the DSP's biquad format (5.27, 1.23), scaling a numerator that does not fit and checking stability after rounding | write coefficients the DSP holds without clipping or an unstable filter |
| Holds a1 and a2 in either sign | serve code and DSPs that store them negated |
| Response and peak search | check headroom: whether a set of boosts can clip |

## Sources

The filters are based on published formulas: R. Bristow-Johnson's Audio EQ Cookbook, U. Zolzer's *DAFX*, S. K. Mitra's
*Digital Signal Processing*, S. J. Orfanidis's *Introduction to Signal Processing* (the 3 dB peaking filter and the
Chebyshev filters), A. G. Constantinides (1970) and S. Linkwitz's Linkwitz transform (linkwitzlab.com); the bass and
treble shelves are derived from the cookbook shelf (see [docs/FILTERS.md](docs/FILTERS.md)). The exports of the
manufacturer's tuning software are test references: they check that these published formulas and conventions give
the biquads of the manufacturer's tuning software within the bounds in [Accuracy](docs/FILTERS.md#accuracy).
Espressif's ESP-DSP library is at [github.com/espressif/esp-dsp](https://github.com/espressif/esp-dsp).

The sources on how audible a level or response difference is are as follows:

- E. Zwicker and H. Fastl, *Psychoacoustics: Facts and Models*, 3rd edition, Springer, 2007. Section 7.1 finds that
  the hearing processes level in steps of about 1 dB.
- F. E. Toole and S. E. Olive, "The Modification of Timbre by Resonances: Perception and Measurement", J. Audio Eng.
  Soc. 36(3), pp. 122-142, 1988. Broad, low Q deviations of about 0.5 dB are as audible as narrow ones of about 5 dB.

## Tests and validation

The library has two separate checks. Neither needs a device, and anyone with a g++ that supports C++20 can run both.

### Tests

The tests are C++ programs in `test/`. They check every filter type against a plain double precision version written
from its published formula, check each type's defining property over its whole range, check the packing against a plain
double precision pack, check the peak search against an independent search and a dense scan, and check the C interface
against the C++ functions. Every build option is also built and run, and clang-format and clang-tidy are run on the
library.

Run it with:

```sh
test/run.sh
```

The run succeeds when its exit status is 0. Each step prints a heading and a line that ends in zero failures, such as
`range tests: 0 failures`, and the run ends with the clang-format and clang-tidy lines. A step that fails prints a line
for each failing case and a count that is not zero, and the exit status is 1. Each test is described, and the results
are explained, in [docs/TESTS.md](docs/TESTS.md).

### Validation

The validation is a second check, in Python, by another route. It compares the library's designs, over a grid of every
DAC profile, filter, sample rate, frequency, gain and Q, with the published formulas written separately in high
precision (50 digits). Those formulas are in turn checked against SciPy.

Run it with:

```sh
validation/run.sh
```

The first run makes its own Python environment. The run succeeds when its last line reports only passed checks (for
example `591 passed`) and the exit status is 0. A failing check is listed as `FAILED` with the first designs that differ
from the formula, and the exit status is 1. The validation is described, and the results are explained, in
[docs/VALIDATION.md](docs/VALIDATION.md).

## Licence

MIT, see [LICENSE](LICENSE). `src/trig.h` contains code from fdlibm, Copyright (C) 1993 by Sun Microsystems, Inc., used
under its notice (kept in that file), which permits use, copying, modification and distribution.
