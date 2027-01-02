# API map

This document draws the public interface of micro-dsp 0.5.1: what each function takes, what it gives, and how the
functions connect. The first three diagrams show the whole interface, and each section after them opens one part.
Every function is described in full in [API.md](API.md). What changed since 0.1.0 is in [CHANGE_LOG.md](CHANGE_LOG.md).

Every function has a C twin with the prefix `micro_dsp_`, which the diagrams do not draw. `Biquad` is the same type in
C (`micro_dsp_biquad`). Every enumeration value starts with its enumeration's name, for example
`FilterType::FILTER_TYPE_EQUALIZER_BY_Q`, and the diagrams leave the prefix out.

## The whole interface

Everything uses one common type, `Biquad`: the five coefficients b0, b1, b2, a1, a2 in double precision, with the
standard signs. The first diagram ends at `Biquad`, and the second diagram starts from it. So whatever makes a biquad
can hand it to whatever uses one. In the rendered page, clicking a box opens its section.

### Making a biquad

```mermaid
---
config:
  flowchart:
    curve: bumpX
---
flowchart LR
  help["helpers:<br/>octaves, bandwidth, delay"]
  prof[/"DacProfile"/]
  own["caller's own values"]
  dbq["design_biquad"]
  dgb["design_gain_biquad"]
  dlt["design_linkwitz_transform"]
  dr["DesignResult:<br/>biquad, ok, validated"]
  bq(["Biquad"])
  z[" "]
  help --> dbq
  prof --> dbq
  dbq --> dr
  dgb --> dr
  dlt --> dr
  dr --> bq
  own ----> bq
  z ~~~ bq
  style z fill:none,stroke:none
  click dbq href "#design_biquad"
  click dgb href "#design_gain_biquad"
  click dlt href "#design_linkwitz_transform"
  click own href "#callers-own-values"
  click dr href "#what-comes-back"
  click bq href "#where-dacprofile-and-biquadformat-sit"
  click prof href "#dacprofile"
  click help href "#the-helpers"
```

### Using biquads

```mermaid
flowchart LR
  bq(["Biquad"])
  fmt[/"BiquadFormat"/]
  subgraph use[" "]
    pack["pack_biquad"]
    calc["calculate_gain_db"]
    srch["search_peak_gain_db"]
    fits["peak_search_fits"]
  end
  bytes["bytes for the DSP,<br/>PackResult"]
  db["gain in dB"]
  pk["PeakResult:<br/>gain_db, frequency, ok"]
  yn["true: the search<br/>takes the list"]
  bq --> pack
  fmt --> pack
  bq -- "List" --> calc
  bq -- "List<span style='display:block;height:15px'></span>" --> srch
  bq -- "List" --> fits
  pack --> bytes
  calc --> db
  srch --> pk
  fits --> yn
  click bq href "#where-dacprofile-and-biquadformat-sit"
  click fmt href "#biquadformat"
  click pack href "#pack_biquad"
  click bytes href "#pack_biquad"
  click calc href "#calculate_gain_db"
  click db href "#calculate_gain_db"
  click srch href "#search_peak_gain_db"
  click pk href "#search_peak_gain_db"
  click fits href "#search_peak_gain_db"
  click yn href "#search_peak_gain_db"
```

### One number, not a filter

```mermaid
flowchart LR
  val["db_to_linear"] --> tfv["to_fixed_word"]
  tfv --> word["the value a<br/>register holds"]
  click val href "#single-values"
  click tfv href "#single-values"
  click word href "#single-values"
```

A single value, such as a volume or a mixer gain, takes this separate path.

Every function that can fail says so with `ok` in what it returns.

## Where DacProfile and BiquadFormat sit

A DAC family is described by two pieces of data, a `DacProfile` and a `BiquadFormat`. Each one is read by exactly one
function.

### The design side

```mermaid
flowchart LR
  dac["one DAC family,<br/>for example TAS58xx"] --> prof[/"DacProfile:<br/>its conventions"/]
  fs["sample rate"] --> dbq["design_biquad"]
  prof --> dbq
  ask["FilterType, frequency,<br/>FilterSettings"] --> dbq
  dbq --> bq(["Biquad"])
```

A `DacProfile` answers the question "which conventions give biquads that match the manufacturer's tuning software for
this DAC?". Only `design_biquad` reads it.

### The storage side

```mermaid
flowchart LR
  dac["one DAC family,<br/>for example TAS58xx"] --> fmt[/"BiquadFormat:<br/>how its DSP stores a biquad"/]
  fmt --> pack["pack_biquad"]
  bq(["Biquad"]) --> pack
  pack --> bytes["bytes for the DSP"]
```

A `BiquadFormat` answers the question "how does this DSP hold a biquad in its coefficient memory?". Only `pack_biquad`
reads it. A DAC's DSP has one format for each processing block that stores biquads differently: the TAS57xx has two, its
EQ and its bass enhancer.

Between the two sides is the plain `Biquad`, which holds nothing about any DAC. The `Biquad` joins the two sides, so
they can be mixed. A biquad designed for one DAC's profile can be packed for any DSP, and any biquad can be passed to
`calculate_gain_db` and `search_peak_gain_db`.

Neither a profile nor a format is code. Supporting another DAC means writing one profile and one format as data, and no
function changes.

## design_biquad

```mermaid
flowchart TD
  fs["sample rate"] --> dbq["design_biquad"]
  p[/"DacProfile:<br/>which DAC"/] --> dbq
  t["FilterType: a filter as<br/>the DAC's tuning software<br/>offers it"] --> dbq
  inp["frequency,<br/>FilterSettings:<br/>gain dB, q, bandwidth Hz, ripple dB"] --> dbq
  dbq --> chk0{"filter type built,<br/>profile in range,<br/>settings consistent?"}
  chk0 -- no --> flat
  chk0 -- yes --> look["looks up: formula, Q<br/>(from q, or from the bandwidth),<br/>shelf rule"]
  look --> calc["design_formula<br/>(internal)"]
  calc --> chk{"inputs possible,<br/>result finite?"}
  chk -- yes --> good["DesignResult:<br/>the biquad, ok = true"]
  chk -- no --> flat["DesignResult:<br/>the flat biquad, ok = false"]
```

`design_biquad` designs a filter named as a DAC's tuning software offers it, for example the equalizer, the bass shelf
or the Butterworth low pass: 23 filter types in all. The `DacProfile` says which formula and which Q give biquads that
match the manufacturer's tuning software for that DAC. `STANDARD_PROFILE` gives the RBJ cookbook conventions, for a
caller that designs for no particular DAC. Each filter type takes one width, a Q (`q`) or a bandwidth in Hz
(`bandwidth_hz`) or none, and the function turns a bandwidth into the Q the profile's rule gives.

It returns the flat biquad (b0 = 1, the rest 0) with `ok` false for:

- a filter type that is not a value of its enumeration or not built, a profile whose choices are not values of their
  enumerations (such a profile can only be built at run time, for example from configuration or by a cast), or a
  formula the build leaves out;
- both `q` and `bandwidth_hz` given, whatever the filter type, or the width the filter type takes missing or not a
  finite number above 0;
- an impossible input, for example a frequency at or above half the sample rate, or a value that is not a number;
- a result that is not a finite number.

The sample rate, frequency, gain and ripple are checked on every call, even where the filter type does not use them.

The lookup is followed by one internal routine that calculates the formula, so each formula is calculated in one place
only.

## design_gain_biquad

```mermaid
flowchart TD
  g["gain in dB"] --> dgb["design_gain_biquad"]
  inv["invert:<br/>yes or no"] --> dgb
  dgb --> chk{"the gain as a factor<br/>a finite number?"}
  chk -- yes --> good["DesignResult:<br/>b0 = the gain as a factor,<br/>ok = true"]
  chk -- no --> flat["DesignResult:<br/>b0 = 1,<br/>ok = false"]
```

`design_gain_biquad` designs a biquad that is not a filter: it passes every frequency alike and only changes the
level. b0 is the gain as a plain factor, 10^(dB / 20), made negative when `invert` is set, and the other four
coefficients are 0. It needs no sample rate or frequency.

A DSP has a fixed number of biquads per channel. This function turns one of them into a level trim or a polarity
switch, for example to match the level of two drivers in a crossover or to invert one of them.

A gain of NaN or +infinity dB, or one too large for a double as a factor (above about 6000 dB), gives `ok` false with
b0 = 1, or b0 = -1 when `invert` is set, so the polarity asked for is kept. A gain of -infinity dB gives a factor
of 0 with `ok` true.

## design_linkwitz_transform

```mermaid
flowchart TD
  fs["sample rate"] --> dlt["design_linkwitz_transform"]
  have["the box as it is:<br/>f0, q0"] --> dlt
  want["the box as wanted:<br/>fp, qp"] --> dlt
  dlt --> chk{"inputs possible,<br/>result finite?"}
  chk -- yes --> good["DesignResult:<br/>the biquad, ok = true"]
  chk -- no --> flat["DesignResult:<br/>the flat biquad, ok = false"]
```

A sealed loudspeaker box rolls off below its resonance f0, which has a Q of q0. The Linkwitz transform, as published by
Siegfried Linkwitz, is one biquad that cancels that resonance and puts another in its place, at fp with a Q of qp. The
box then behaves like a larger box that reaches lower.

The price is a boost at low frequencies, (f0 / fp)^2 as a factor. `search_peak_gain_db` shows whether that boost can
clip the DSP. The four values must be above 0, and the two frequencies must be below half the sample rate.

## Caller's own values

```mermaid
flowchart TD
  src["coefficients from elsewhere"] --> bq(["Biquad"])
  bq --> pack["pack_biquad"]
  as["ASign:<br/>standard, or a1 and a2 negated"] --> pack
  pack --> bytes["bytes for the DSP"]
  bq -- "standard signs only" --> rsp["calculate_gain_db,<br/>search_peak_gain_db"]
```

A caller that already has coefficients, for example from its own formulas, from a file or from another program, fills
a `Biquad` directly. It then uses the library only to pack the biquad or to check its response.

Code written for a DSP that stores a1 and a2 negated often keeps -a1 and -a2. Such code passes `ASign` to
`pack_biquad`, and the bytes are the same as for the standard signs. Everything the library designs is in the standard
signs, and `calculate_gain_db` and `search_peak_gain_db` take only the standard signs.

## DacProfile

A profile is plain data in nine fields. It holds the conventions that give biquads matching the output of the
manufacturer's tuning software for one DAC family, for each filter that software offers. The two diagrams read from
left to right: the filter asked for, the profile field it reads, and what that field decides.

### The equalizers and the band filters

```mermaid
flowchart LR
  eqq["EQUALIZER_BY_Q"] --> f1["equalizer_by_q"]
  f1 --> o1["equalizer formula:<br/>RBJ, Zolzer or Orfanidis"]
  eqb["EQUALIZER_BY_BANDWIDTH"] --> f1b["equalizer_by_bandwidth"]
  f1b --> o2["equalizer formula:<br/>RBJ, Zolzer or Orfanidis"]
  eqb --> f2["bandwidth_to_q"]
  f2 --> o7["a Q from a bandwidth in Hz:<br/>f / bandwidth, or prewarped"]
  band["NOTCH, BAND_PASS,<br/>ALL_PASS_2"] --> f3["band_formula"]
  f3 --> o3["RBJ or Mitra<br/>formulas"]
```

### The shelves, the named low and high passes, and the rest

```mermaid
flowchart LR
  shelf["BASS_SHELF,<br/>TREBLE_SHELF"] --> f4["shelf_rule"]
  f4 --> o4["where the shelf<br/>frequency sits"]
  named["BUTTERWORTH, BESSEL,<br/>LINKWITZ_RILEY<br/>(2nd order)"] --> f5["q_butterworth, q_bessel;<br/>Linkwitz-Riley is Q 0.5"]
  f5 --> o5["the Q used"]
  rest["every other filter type"] --> o6["the same formula<br/>on every DAC:<br/>no field read"]
```

The table lists the four built-in profiles and the choice each one makes for the filters that differ between DACs:

| Profile | Equalizer by Q | Equalizer by bandwidth | Bandwidth to Q | Notch, band pass, all pass | Bass and treble shelf |
|---|---|---|---|---|---|
| `STANDARD_PROFILE` | RBJ | RBJ | f / bandwidth | RBJ | half gain point |
| `TI_TAS58XX_PROFILE` | Zolzer | Zolzer | f / bandwidth | Mitra | beyond 6 dB |
| `TI_TAS57XX_PROFILE` | Orfanidis | Zolzer | prewarped | Mitra | from 6 dB |
| `TI_AIC3XXX_PROFILE` | RBJ | Zolzer | prewarped | Mitra | from 6 dB |

`TI_PCM512X_PROFILE` makes the same choices as `TI_AIC3XXX_PROFILE`.

A caller can define its own profile in the same way, as described in [ADDING_A_DAC.md](ADDING_A_DAC.md).

## BiquadFormat

### The number

```mermaid
flowchart TD
  num["<b>The number:</b> how a coefficient becomes an integer<br/>integer_bits, fraction_bits<br/>scale<br/>multiply_by: a factor for each coefficient<br/>overflow"]
  num --> c["constants,<br/>worked out at compile time"]
  c --> pack["pack_biquad"]
```

### The layout

```mermaid
flowchart TD
  lay["<b>The layout:</b> how five integers become bytes<br/>write_order<br/>coefficient_length_bytes, padding<br/>endian"]
  lay --> pack["pack_biquad"]
```

A format describes how one processing block of a DSP stores a biquad. Its fields fall into three groups, and the
diagrams draw the first two:

- **The number**: how a coefficient becomes an integer. This group holds the bit counts (5.27, 1.23), the value that
  counts as 1.0 (`scale`), the factor the DSP expects on each coefficient (for example 1, -1 or 0.5), and what to do
  when a value does not fit (`overflow`).
- **The layout**: how the five integers become bytes. This group holds their order, how many bytes each one takes,
  where any spare bytes go, and the byte order.
- **The label**: the chip family and block names, used in messages.

A format is usually a compile time constant. The numbers `pack_biquad` needs are then worked out when the program is
built, and a `constexpr` format whose fields disagree does not compile. A format built at run time, for example from
configuration, works the same way: its constructor works the numbers out once, and if its fields disagree, `pack_biquad`
returns `ok` false on every call. Four formats are built in: `TI_TAS58XX_EQ_FORMAT`, `TI_TAS57XX_EQ_FORMAT`,
`TI_TAS57XX_BASS_ENHANCER_FORMAT` and `TI_AIC32X4_EQ_FORMAT`. `TI_PCM512X_EQ_FORMAT` is another name for
`TI_AIC32X4_EQ_FORMAT`.

## pack_biquad

`pack_biquad` is the one step from a biquad to the bytes written to the DAC's DSP.

### What goes in

```mermaid
flowchart LR
  fmt[/"BiquadFormat"/] --> pack["pack_biquad"]
  bq(["Biquad"]) --> pack
  as["ASign (optional): are the<br/>input's a1, a2 negated?"] --> pack
  buf["the caller's buffer<br/>and its length"] --> pack
  pack --> res["PackResult:<br/>numerator_scale,<br/>bytes_written, ok"]
  pack --> bytes["the bytes,<br/>in the caller's buffer"]
```

### What it does

```mermaid
flowchart TD
  s0{"format valid,<br/>buffer long enough?"}
  s0 -- no --> bad["nothing written,<br/>ok = false"]
  s0 -- yes --> s1["apply the factors<br/>and the sign held"]
  s1 --> s3{"does everything<br/>fit?"}
  s3 -- "b0, b1 or b2 too large<br/>(OVERFLOW_SCALE_NUMERATOR)" --> s4["scale b0, b1, b2<br/>down together"]
  s4 --> s6
  s3 -- yes --> s6["scale to the format,<br/>round to nearest"]
  s6 --> s5{"still stable<br/>after rounding?"}
  s3 -- "a1 or a2 too large, b0, b1 or b2<br/>too large (OVERFLOW_STRICT),<br/>or not a number" --> bad
  s5 -- yes --> ok["bytes written,<br/>ok = true"]
  s5 -- no --> bad
```

The bytes go into the caller's buffer, which is passed with its length. `MAX_PACKED_BIQUAD_BYTES` (40) is always long
enough. `pack_biquad` returns a `PackResult`, which reports on the packing:

- `ok`: whether the biquad was packed. When `ok` is false, nothing was written.
- `numerator_scale`: 1.0 normally. If b0, b1 or b2 was too large for the format, all three were scaled down together
  by this factor, so the filter keeps its shape at a lower level.
- `bytes_written`: how many bytes went into the buffer, or 0 when `ok` is false.

Nothing is ever clipped. A filter that would be unstable once rounded gives `ok` false, so an unstable filter never
reaches the DSP.

## calculate_gain_db

```mermaid
flowchart LR
  fs["sample rate"] --> calc["calculate_gain_db"]
  ch["a list of biquads:<br/>one or more, in series"] --> calc
  fq["frequency"] --> calc
  calc --> db["the gain of all of them<br/>together, in dB"]
```

`calculate_gain_db` answers the question: if a signal at this one frequency went through these biquads, how much
louder or quieter would it come out? The list is the biquads in series, for example the 15 biquads of one DSP channel.
One biquad is a list of one, and an empty list gives 0 dB. The answer is arithmetic on the coefficients, and no audio is
involved. Call it over a list of frequencies to draw a response curve.

In this library a gain is always in dB. A frequency outside 0 to half the sample rate, or a coefficient that is not a
finite number, gives "not a number". The gain of the list stops at -200 dB, which it reaches at a zero of the response.

## search_peak_gain_db

```mermaid
flowchart TD
  fs["sample rate"] --> srch["search_peak_gain_db"]
  ch["a list of biquads:<br/>one or more, in series"] --> srch
  rng["f_start (1 Hz or more),<br/>f_stop"] --> srch
  srch --> chk{"range possible,<br/>biquads finite and stable,<br/>at most 16 not flat?"}
  chk -- no --> bad["PeakResult:<br/>ok = false"]
  chk -- yes --> sw["sweep:<br/>24 points per octave"]
  sw --> rs["refine each peak<br/>(golden section)"]
  rs --> res["PeakResult:<br/>ok = true, gain_db, frequency"]
```

`search_peak_gain_db` finds the highest gain of the same kind of list over a frequency range, and the frequency where
it is. Use it, for example, to see whether a set of boosts can clip the DSP. A fast sweep finds where the peaks are.
Then, for each peak, a search that repeatedly shrinks the interval between the peak's neighbours (a golden-section
search) gives the value. With `along` true it finds the highest level along the list instead: at the input (0 dB) or
after any of its biquads.

It returns `ok` false, with "not a number" in both values, for:

- a range that cannot be searched: a start below 1 Hz, above the stop or above half the sample rate, or a stop that is
  not a number;
- a sample rate that is not a finite positive number;
- a coefficient that is not a finite number;
- a biquad that is not stable, since it has no steady response to search;
- more than 16 biquads that are not flat.

Flat biquads (b0 = 1, b1 = a1, b2 = a2) are left out and do not count, so a DSP's whole table, with its unused biquads
set flat, can be passed. `peak_search_fits` says whether a list is within the limit of 16.

## The helpers

```mermaid
flowchart LR
  oct["bandwidth<br/>in octaves"] --> q["q_from_octaves"]
  q --> uq["q, for a filter type<br/>that takes one"]
  oct --> bw["bandwidth_hz_from_octaves"]
  bw --> hz["bandwidth<br/>in Hz"]
  hz --> ub["bandwidth_hz, for the equalizer<br/>by bandwidth, the notch,<br/>band pass and all pass"]
  dl["sample rate,<br/>delay in seconds,<br/>optional frequency"] --> apf["all_pass_frequency_from_delay"]
  apf --> ua["a frequency, for a<br/>1st order all pass"]
```

The helpers turn the numbers a user thinks in, such as a bandwidth in octaves or in Hz, or a delay, into the inputs a
design function takes. Each helper returns 0 for an input it cannot use.

## Single values

```mermaid
flowchart LR
  dbv["gain in dB"] --> lin["db_to_linear"]
  lin --> tfv["to_fixed_word"]
  fb["fraction bits,<br/>scale"] --> tfv
  tfv --> w["the value a register holds:<br/>volume, mixer gain"]
```

This is the path for one number, not a filter, such as a volume or a mixer gain. `db_to_linear` turns decibels into a
plain factor, 10^(dB / 20). `to_fixed_word` turns a factor into the fixed point value a register holds, rounded to
nearest and limited to the 32 bit range.

## What comes back

The table lists what each function returns, and what it returns on failure:

| Function | Returns | On failure |
|---|---|---|
| the three design functions | `DesignResult`: `biquad`, `ok`, `validated` ([whether the design is confirmed](API.md#validated)) | `ok` and `validated` false, the flat biquad |
| `pack_biquad` | `PackResult`: `numerator_scale`, `bytes_written`, `ok` | `ok` false, nothing written |
| `search_peak_gain_db` | `PeakResult`: `gain_db`, `frequency`, `ok` | `ok` false (also for a biquad that is not finite or not stable, or more than 16 that are not flat) |
| `peak_search_fits` | `true` when the search takes the list | `false`: more than 16 biquads that are not flat |
| `calculate_gain_db` | the gain in dB, a plain number | "not a number" (also for a coefficient that is not finite) |
| the helpers | a plain number | 0 |
