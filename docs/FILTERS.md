# Filters and transforms

This document describes how each filter type, transform and conversion in micro-dsp is calculated: the formula, its
published source, the convention chosen and why, and some implementation notes. The short comments in the code point
here. The functions themselves, with their inputs and results, are described in [API.md](API.md).

The library is written from published formulas. For each filter type, the published formula and its common variations
were compared with exports of the manufacturer's tuning software. The library uses the one combination of maths and
conventions that gives biquads matching the exported biquads, within the bounds in [Accuracy](#accuracy).

The filters, the transforms and the helpers are calculated in double precision. Calculation optimisations speed up the
double precision arithmetic where the gain is significant and the effect on memory use is small.

## Contents

- [Conventions](#conventions), [how a DAC's filters are chosen](#how-a-dacs-filters-are-chosen)
- Filter types: [equalizer](#equalizer), [peaking](#peaking),
  [peaking measured 3 dB from the peak](#peaking-measured-3-db-from-the-peak),
  [peaking matched to its analog response](#peaking-matched-to-its-analog-response),
  [Q of the three peak filters](#q-of-the-three-peak-filters), [bass and treble shelf](#bass-and-treble-shelf),
  [low and high shelf](#low-and-high-shelf), [1st order filters](#1st-order-filters),
  [low and high pass](#low-and-high-pass), [Chebyshev low and high pass](#chebyshev-low-and-high-pass),
  [notch, band pass and all pass](#notch-band-pass-and-all-pass),
  [RBJ notch, all pass and band pass](#rbj-notch-all-pass-and-band-pass), [impossible inputs](#impossible-inputs)
- Transforms and helpers: [Linkwitz transform](#linkwitz-transform), [gain and delay](#gain-and-delay),
  [Q from octaves](#q-from-octaves)
- Response: [magnitude](#magnitude), [peak search](#peak-search)
- Implementation: [sine and cosine](#sine-and-cosine), [fixed point](#fixed-point), [biquad formats](#biquad-formats),
  [build options](#build-options)
- [Ranges](#ranges), [accuracy](#accuracy)

## Conventions

Every filter is returned in the textbook form, normalised so a0 = 1:

    H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2)

w0 = 2 pi f0 / Fs is the frequency in radians per sample. Double precision is used throughout, because a 5.27
coefficient has 27 fraction bits, more than a float's 24 bit mantissa. `pack_biquad()` then applies the biquad format,
which holds how the DSP stores the coefficients (signs, scaling, order and number format). Code that holds a1 and a2
negated passes `ASign::A_SIGN_NEGATED` to `pack_biquad()`.

The labels O1 to O4, S8 and S9 (speed) and S1 to S7 (flash size) mark the optimisations for microcontrollers without
double precision hardware ([OPTIMIZATIONS.md](OPTIMIZATIONS.md)). Each gives exactly the same fixed point coefficients
as the plain formula.

The table lists each formula the library designs with, the published source of the formula, and the convention chosen.
Each [FilterType](API.md#filtertype) is one of these formulas with a Q, which the DAC profile and the settings give
([How a DAC's filters are chosen](#how-a-dacs-filters-are-chosen)):

| Formula | Published source | Convention chosen |
|---|---|---|
| Zolzer equalizer | U. Zolzer (ed.), *DAFX: Digital Audio Effects*, section 2.3.2 "Peak Filters" | bandwidth term t = pi fb / Fs, not prewarped; fb = f0 / Q; a cut uses V0 in the all pass coefficient |
| RBJ peaking equalizer | R. Bristow-Johnson, *Cookbook formulae for audio EQ biquad filter coefficients* (the "RBJ cookbook"), peakingEQ | as published |
| Orfanidis equalizer, 3 dB from the peak | S. J. Orfanidis, *Introduction to Signal Processing*, 1996, section 11.4, eq. (11.4.6) | bandwidth f0 / Q measured 3 dB back from the peak |
| Peaking matched to its analog response | S. J. Orfanidis, "Digital Parametric Equalizer Design with Prescribed Nyquist-Frequency Gain", JAES 45(6), 1997, Appendix B | the RBJ peak's analog response, matched up to Nyquist; Q as the RBJ peaking equalizer; the gain at Nyquist is the analog filter's, with the bandwidth gain sqrt(G1 G) |
| Bass shelf and treble shelf | RBJ cookbook analog shelf at Q = 1/sqrt(2), bilinear frequency mapping | the frequency is the half gain point up to +-6 dB, the point 3 dB short of the full gain beyond (the TAS58xx rule; the profile's shelf rule picks it) |
| Low shelf and high shelf | RBJ cookbook, lowShelf / highShelf, Q form | as published |
| 1st order low pass and high pass | Mitra, section 4.5 | the frequency is the -3 dB point |
| 2nd order low pass and high pass | RBJ cookbook, LPF / HPF | the gain multiplies b0, b1, b2; Q = 1/sqrt(2) is Butterworth, Q = 0.5 Linkwitz-Riley |
| 2nd order Chebyshev low pass and high pass | S. J. Orfanidis, *Introduction to Signal Processing*, 1996, section 11.6.6 "Chebyshev Filter Design": the type I analog prototype at order 2, bilinear transform | the frequency is the ripple band edge; ripple > 0 puts the ripple peaks at 0 dB |
| Mitra notch | S. K. Mitra, *Digital Signal Processing: A Computer-Based Approach*, 2nd edition, section 4.5 | bandwidth = f0 / Q |
| RBJ notch | RBJ cookbook notch | Q as RBJ defines it |
| Mitra band pass | S. K. Mitra, *Digital Signal Processing: A Computer-Based Approach*, 2nd edition, section 4.5 | bandwidth = f0 / Q; the band pass centred between its band edges |
| RBJ band pass | RBJ cookbook BPF (0 dB peak) | Q as RBJ defines it; the band pass not centred |
| 1st order all pass | Mitra, section 4.5: the low pass minus the high pass of the same pair | -90 degrees at the frequency |
| Mitra 2nd order all pass | Mitra, sections 4.5 and 4.6: the all pass the notch is built from | bandwidth = f0 / Q; -180 degrees at f0 |
| RBJ 2nd order all pass | RBJ cookbook APF | Q as RBJ defines it |

The alternatives compared before these were chosen include: RBJ or Zolzer peak filters, with or without prewarping the
bandwidth and with a symmetric or V0 based cut; shelves with Q or slope S; low and high pass with or without prewarping;
notch and band pass after Mitra or the RBJ cookbook, with or without prewarping and band pass centring; Chebyshev
frequency at the ripple edge or -3 dB, with the ripple peaks or the pass band start at 0 dB.

## How a DAC's filters are chosen

A caller asks for a `FilterType`, for example an equalizer by Q, a Butterworth high pass or a bass shelf. The DAC profile
holds the conventions used for that filter on that DAC ([API.md](API.md#dacprofile)). Every profile covers every
filter, and the conventions for each filter come from the strongest evidence available:

1. Exports of the manufacturer's tuning software: the conventions give biquads that match the exported biquads.
2. Where there are no exports, a named reference implementation for that DAC, such as an existing open source driver.
3. Where there is neither, `STANDARD_PROFILE`, described below.

The source of each filter is recorded with the DAC ([ADDING_A_DAC.md](ADDING_A_DAC.md)). When stronger evidence becomes
available for a filter, the library is updated to follow it.

### The standard profile

`STANDARD_PROFILE` is every DAC's fallback. It uses the industry conventions of the RBJ cookbook, as the Web Audio API
specification, Room EQ Wizard, Equalizer APO, miniDSP and CamillaDSP use them. Where the industry has no single
convention, the most common one is used. The table lists, for each filter type, the convention `STANDARD_PROFILE` uses:

| Filter type | `STANDARD_PROFILE` |
|---|---|
| Equalizer by Q | RBJ peakingEQ: Q at the half gain (dB) points, a boost and an equal cut cancel |
| Equalizer by bandwidth in Hz | RBJ peakingEQ with Q = f / BW, the bandwidth between the half gain points |
| Peaking EQ | RBJ peakingEQ: Q at the half gain (dB) points, a boost and an equal cut cancel |
| Bass and treble shelf | RBJ shelf at S = 1 (Q = 1/sqrt(2) at any gain), frequency at the midpoint, no 6 dB rule |
| Low and high shelf | RBJ shelf with Q; the frequency is the midpoint, where the gain is half the set value in dB |
| 1st order low and high pass | the frequency at -3 dB |
| Butterworth, Linkwitz-Riley | Q = 1/sqrt(2) and 0.5 respectively |
| Bessel | Q = 1/sqrt(3) with the frequency at the pole frequency, so low and high pass are phase matched; the level there is -4.77 dB (Butterworth -3.01 dB, Linkwitz-Riley -6.02 dB) |
| Chebyshev | the frequency at the ripple band edge |
| Notch, band pass, 2nd order all pass | RBJ notch, band pass (0 dB peak) and all pass, Q from the -3 dB points |
| 1st order all pass | the frequency at -90 degrees |

`bandwidth_hz_from_octaves()` converts a bandwidth in octaves to Hz by the analog relation most hardware equalizers
use. `q_from_octaves()` gives the cookbook's digital relation.

## Equalizer

A second order peak filter built from an all pass section, from Zolzer, *DAFX*, section 2.3.2 "Peak Filters" (the same
section number in the 2002 and 2011 editions):

    H(z) = 1 + (V0 - 1) / 2 * (1 - A(z))
    A(z) = (-a + d (1 - a) z^-1 + z^-2) / (1 + d (1 - a) z^-1 - a z^-2)
    d = -cos(w0),  V0 = 10^(gain / 20)
    boost: a = (t - 1) / (t + 1),  cut: a = (t - V0) / (t + V0)

Zolzer has t = tan(pi fb / Fs) with the bandwidth fb = f0 / Q. The biquads the manufacturer's tuning software
outputs match t = pi fb / Fs, the small-angle form without the tan, so the library uses that convention.

The published, prewarped form is the same filter with a different Q. So a bandwidth on the prewarped axis is converted
to a Q first: Q = pi f0 / (Fs tan(pi fb / Fs)), which makes t = tan(pi fb / Fs). The equalizer by
bandwidth of the TAS57xx and of the TLV320AIC3xxx uses this conversion: `design_biquad()` with
`FilterType::FILTER_TYPE_EQUALIZER_BY_BANDWIDTH` on `TI_TAS57XX_PROFILE` or `TI_AIC3XXX_PROFILE`, whose `bandwidth_to_q`
is `BandwidthToQ::BANDWIDTH_TO_Q_PREWARPED` and whose `equalizer_by_bandwidth` is the Zolzer equalizer. Its biquads match
the output of the manufacturer's tuning software for the TAS5754M and for the TLV320AIC3xxx
([Accuracy](#accuracy)).

## Peaking

The RBJ cookbook peakingEQ, as published:

    b0 = (1 + alpha A) / a0,  b1 = a1 = -2 cos(w0) / a0,  b2 = (1 - alpha A) / a0,  a2 = (1 - alpha / A) / a0
    a0 = 1 + alpha / A,  alpha = sin(w0) / (2 Q),  A = 10^(gain / 40)

As an optimisation, 1 / a0 is calculated once and multiplied. At 0 dB the numerator equals the denominator, so the
response is flat, although the coefficients are not 1, 0, 0, 0, 0.

## Peaking measured 3 dB from the peak

This is a peaking filter whose Q is measured 3 dB back from the peak. Its biquads match the coefficients the
manufacturer's tuning software outputs for the TAS57xx. It is derived from Orfanidis, *Introduction to Signal
Processing*, Prentice Hall 1996, section 11.4 "Parametric Equalizer Filters", with reference gain G0 = 1, peak gain G
and bandwidth Dw = w0 / Q measured at the level GB:

    H(z) = ((1 + G beta) - 2 cos(w0) z^-1 + (1 - G beta) z^-2) / ((1 + beta) - 2 cos(w0) z^-1 + (1 - beta) z^-2)
    beta = tan(Dw / 2) sqrt((GB^2 - 1) / (G^2 - GB^2))                                        (eq. 11.4.6)

GB is 3 dB back from the peak (G x 10^(-+3 / 20)) when the gain is more than 3 dB. Otherwise GB is the arithmetic
mean GB^2 = (1 + G^2) / 2 (Orfanidis problem 11.4), because a peak under 3 dB has no point 3 dB back from it. At 0 dB
the square root is 0 / 0, and the filter is flat whatever beta is. The library uses beta = 1, so b = a.

## Peaking matched to its analog response

`FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED` takes the gain and Q of `FILTER_TYPE_PEAKING_EQ`, the RBJ peaking equalizer, and
gives the response of the analog filter the RBJ cookbook starts from, up to Nyquist. The bilinear transform of the RBJ
peaking equalizer ends at 0 dB at Nyquist; this filter ends at the analog filter's gain there. It is the digital
equalizer of Orfanidis (JAES 45(6), 1997) with the Nyquist gain set to the analog filter's, and the bandwidth gain he
recommends for it (his section 5). The analog filter, with s in units of w0:

    H(s) = (s^2 + s A / Q + 1) / (s^2 + s / (A Q) + 1),  A = 10^(gain / 40),  G = A^2 = 10^(|gain| / 20)

The design of a boost (G above 1), with p = G^2 and x = (pi / w0)^2:

    G1^2 = ((1 - x)^2 + x G / Q^2) / ((1 - x)^2 + x / (G Q^2))        the analog filter's gain at Nyquist
    GB^2 = G1 G                                                       the bandwidth gain (Orfanidis section 5)
    dw = w0 sqrt((G - G1) / (Q^2 (G1 G - 1)))                         the analog band edges at the level GB
    r = sqrt((p - G1^2) / (p - 1)),  W^2 = r tan(w0 / 2)^2
    s = sqrt((GB^2 - 1)(GB^2 - G1^2)),  D1 = (1 + (GB^2 - 1) W^2 / s) tan(dw / 2)
    C = (GB^2 - G1^2) D1^2 - 2 W^2 (GB^2 - G1 - s),  D = 2 W^2 (p - G1 - (p - 1) r)
    A' = sqrt((C + D) / (p - GB^2)),  B' = sqrt((p C + GB^2 D) / (p - GB^2)),  n = 1 + W^2 + A'
    b0 = (G1 + W^2 + B') / n,  b1 = -2 (G1 - W^2) / n,  b2 = (G1 + W^2 - B') / n
    a1 = -2 (1 - W^2) / n,  a2 = (1 + W^2 - A') / n

These are Orfanidis's equations (16), (17) and (20) with G0 = 1, written for this analog filter (his Appendix B,
`peq.m`, is the reference in `test/reference_design.cpp`). A cut is the inverse of the boost of the same dB (his eq.
39): with b0, b1, b2, a1, a2 of that boost, the cut is 1 / b0, a1 / b0, a2 / b0 over b1 / b0, b2 / b0, so a boost and a
cut of the same Q and frequency make a flat response. 0 dB gives the flat biquad. The half bandwidth dw / 2 must be
below 90 degrees, as for the other bandwidth filters (see [impossible inputs](#impossible-inputs)).

The gain at the frequency is the set gain, the gain at DC is 0 dB, and the gain at Nyquist is the analog filter's.
The largest difference in dB from the analog response (20 Hz to Nyquist) at 48 kHz and Q 1.414, from
`test/analog_match.cpp`, which also checks, over 2,304 settings (6 sample rates from 32 to 192 kHz, centres from 0.002
to 0.45 of the sample rate, 8 gains from -24 to +24 dB, 6 Q from 0.3 to 10), that no setting is further from the analog
response than the RBJ peaking equalizer:

| Centre | +6 dB RBJ | +6 dB matched | +12 dB RBJ | +12 dB matched |
|---|---|---|---|---|
| 2000 Hz | 0.05 | 0.01 | 0.10 | 0.03 |
| 4000 Hz | 0.21 | 0.05 | 0.41 | 0.11 |
| 8000 Hz | 0.85 | 0.15 | 1.60 | 0.32 |
| 12000 Hz | 1.89 | 0.28 | 3.55 | 0.53 |
| 16000 Hz | 3.30 | 0.51 | 6.23 | 0.92 |

The match is of the magnitude response from DC to Nyquist; the phase is not matched (Särkkä and Huovilainen, IEEE
TASLP 19(8), 2011, show the phase of Orfanidis's design leaving the analog filter's from about 13 kHz in their example).
The coefficients agree with an 80 digit calculation to 1e-11 for gains from 0.001 dB, and to 5e-16 for centres from 5 Hz
at 96 and 192 kHz. On an ESP32 the design adds about 1.3 KB of flash when built (it is left out by defining
`MICRO_DSP_SELECTED_FILTER_TYPES` without `MICRO_DSP_WITH_PEAKING_EQ_ANALOG_MATCHED`, see [build options](#build-options)).

Sources: S. J. Orfanidis, "Digital Parametric Equalizer Design with Prescribed Nyquist-Frequency Gain", JAES 45(6),
444-455, 1997; V. Välimäki and J. D. Reiss, "All About Audio Equalization: Solutions and Frontiers", Applied Sciences
6(5), 129, 2016 (section 5.2, the analog matched equalizer); M. Vicanek, "Matched Second Order Digital Filters", 2016
(the Orfanidis peak in his section 3.3); L. de Soras, "Comparison of 2nd-Order Filter Designs with Analog-Matched
Magnitude Response", 2025.

## Q of the three peak filters

For the three peaking formulas, the Zolzer equalizer, the RBJ peaking equalizer and the Orfanidis equalizer, a peak is
set by its frequency, gain and width, and Q gives the width as frequency / bandwidth. A bandwidth needs two band edges,
and the edges of a peak can be taken at more than one level. The three formulas take them at different levels, so the
same Q gives a different width in each. The Zolzer equalizer is `FILTER_TYPE_EQUALIZER_BY_Q` on `TI_TAS58XX_PROFILE`,
the Orfanidis equalizer the same filter type on `TI_TAS57XX_PROFILE`, and the RBJ peaking equalizer
`FILTER_TYPE_PEAKING_EQ` on every profile and `FILTER_TYPE_EQUALIZER_BY_Q` on `STANDARD_PROFILE`.

All three are the same kind of filter, a second order peak. Its shape is fixed by three things: the frequency, the
gain, and how sharp it is. Q is only the setting for how sharp it is, and each of the three filters reads Q by its own
rule, shown below.

| Formula | Band edges of a boost |
|---|---|
| Zolzer equalizer | the mean of the powers at 0 dB and at the peak: 10 log10((1 + G^2) / 2) dB, G = 10^(gain / 20) |
| RBJ peaking equalizer | half the gain: gain / 2 dB |
| Orfanidis equalizer | 3 dB below the peak: gain - 3 dB; for a gain of 3 dB or less, as the Zolzer equalizer |

A cut mirrors a boost: its edges are the same number of dB above the dip.

For small gains, the Zolzer equalizer is close to the RBJ peaking equalizer, so the three formulas give nearly the same
width. As the gain grows, the Zolzer equalizer moves towards the Orfanidis equalizer: it widens compared with the RBJ
peaking equalizer and comes close to the Orfanidis equalizer. Where each formula's bandwidth sits on the frequency axis
is in its own section ([Equalizer](#equalizer), [Peaking](#peaking),
[Peaking measured 3 dB from the peak](#peaking-measured-3-db-from-the-peak)).

## Bass and treble shelf

The manufacturer's tuning software for TAS58xx has two kinds of shelf: "Low Shelf" / "High Shelf" with a Q (the RBJ
shelves) and "Bass Shelf" / "Treble Shelf" without one. The second kind is the same RBJ shelf at Q = 1/sqrt(2), with the
frequency naming a different point of the response.
From the cookbook's analog lowShelf (s in units of w0, A^2 = G the linear shelf gain):

    H(s) = A (s^2 + (sqrt(A) / Q) s + A) / (A s^2 + (sqrt(A) / Q) s + 1)

1. With Q = 1/sqrt(2) the cross terms cancel and |H(jW)|^2 = G (G + W^4) / (1 + G W^4), a Butterworth shelf. At W = 1 it
   is G, so the RBJ w0 is the half gain point (half the gain in dB).
2. The point where |H| = F is W_F^4 = (G^2 - F^2) / (G (F^2 - 1)).
3. The convention: up to +-6 dB the frequency is the half gain point (F^2 = G, W_F = 1, the plain shelf); beyond, it is
   the point 3 dB short of the full gain (boost F^2 = G^2 / 2, cut F^2 = 2 G^2). Both give W_F^4 = 1 / (V - 2 / V) with
   V = 10^(|gain| / 20), so the RBJ w0 sits at r = (V - 2 / V)^(1/4) times the frequency.
4. The highShelf is the lowShelf with s replaced by 1 / s, so for the treble shelf the ratio is 1 / r.
5. The bilinear transform maps analog frequency ratios through tan(w / 2), so the shelf is designed at w0' with
   tan(w0' / 2) = r tan(w0 / 2). With T = tan(w0' / 2), cos(w0') = (1 - T^2) / (1 + T^2) and
   sin(w0') = 2 T / (1 + T^2), so no tan or atan is needed (S5).

The shelf's sqrt(A) = 10^(gain / 80) also gives V: sqrt(A)^4 = 10^(gain / 20), which is V for a boost and 1 / V for a
cut. V - 2 / V is the same expression with the two terms swapped, so with G4 = sqrt(A)^4 a boost is G4 - 2 / G4 and a
cut 1 / G4 - 2 G4: one exp for both (O1). At 0 dB the shelf is flat (its poles and zeros coincide) and the flat biquad
is returned rather than the equal but non-trivial RBJ coefficients.

### The shelf rule

The bass and treble shelf are the RBJ cookbook shelf at Q = 1/sqrt(2). The only thing that varies is which point of
the response the entered frequency f names. A rule decides that, and the shelf is then designed at a design
frequency f' derived from f:

1. **Half gain point.** f is the shelf's midpoint, where the gain is half the set gain in dB. This is the RBJ
   formula's own frequency, so f' = f.
2. **Point 3 dB short of the full gain.** f is where the response is 3 dB short of the full shelf gain. Because the
   RBJ formula is written for the midpoint, the design frequency is moved so that this point lands on f:

       r = (V - 2 / V)^(1/4),  V = 10^(|gain| / 20)
       bass shelf:   tan(pi f' / Fs) = r tan(pi f / Fs)
       treble shelf: tan(pi f' / Fs) = tan(pi f / Fs) / r

   The RBJ shelf is then designed at f'. Its shape is unchanged; the whole response slides along the frequency axis.

A DAC profile's `ShelfRule` says when step 2 applies (the TAS58xx's is `BEYOND_6DB`):

| `ShelfRule` | f names the half gain point | f names the point 3 dB short of the full gain |
|---|---|---|
| `HALF_GAIN` (`STANDARD_PROFILE`) | at every gain | never |
| `BEYOND_6DB` (TAS58xx) | up to +-6 dB | beyond +-6 dB |
| `FROM_6DB` (TAS57xx, TLV320AIC3xxx) | below +-6 dB | from +-6 dB |

r exists only when V > sqrt(2) (|gain| above 3.01 dB), so a rule can switch to step 2 no lower than that.

## Low and high shelf

The RBJ cookbook lowShelf and highShelf in the Q form. The high shelf is the low shelf with cos(w0) and the signs of b1
and a1 negated, so one function gives both filters. With s = 2 sqrt(A) alpha, x = (A + 1) + (A - 1) cos(w0),
y = (A + 1) - (A - 1) cos(w0):

    low shelf: b0 = A (y + s) / a0,  b1 = 2 A ((A - 1) - (A + 1) cos(w0)) / a0,  b2 = A (y - s) / a0
               a0 = x + s,  a1 = -2 ((A - 1) + (A + 1) cos(w0)) / a0,  a2 = (x - s) / a0

sqrt(A) = 10^(gain / 80) is calculated with one exp and squared for A, which avoids a sqrt (optimisation O2); the bass
and treble shelf reuse that optimisation.

## 1st order filters

From Mitra, section 4.5 "Simple Digital Filters":

    low pass:  (1 - a) / 2 * (1 + z^-1) / (1 - a z^-1)
    high pass: (1 + a) / 2 * (1 - z^-1) / (1 - a z^-1)
    a = (1 - sin(wc)) / cos(wc),  wc the -3 dB frequency

This is the bilinear transform of the 1st order Butterworth 1 / (1 + s) and s / (1 + s). With t = tan(wc / 2),
a = (1 - t) / (1 + t), (1 - a) / 2 = t / (1 + t) and (1 + a) / 2 = 1 / (1 + t): one divide gives every coefficient (O3),
and there is no division by cos(wc), which is 0 at Fs / 4. t = sin(w0) / (1 + cos(w0)) (S5). The gain scales b0 and b1.

The 1st order all pass is the low pass minus the high pass of the same pair (low pass + high pass = 1, so
low pass = (1 + A(z)) / 2):

    A(z) = (-a + z^-1) / (1 - a z^-1),  -a = (t - 1) / (1 + t),  phase -90 degrees at wc

It has no gain.

## Low and high pass

The RBJ cookbook LPF and HPF, with the gain applied to the numerator:

    b0 = b2 = (1 -/+ cos(w0)) / 2 / a0,  b1 = +/-2 b0,  a0 = 1 + alpha,  a1 = -2 cos(w0) / a0,  a2 = (1 - alpha) / a0

Q = 1/sqrt(2) is the 2nd order Butterworth, and Q 0.5 is the 2nd order Linkwitz-Riley. Two Butterworth sections in
series give the 4th order Linkwitz-Riley. Bessel is Q 1/sqrt(3) for the TAS58xx and 0.58 for the TAS57xx and
the TLV320AIC3xxx, the values whose biquads match the output of the manufacturer's tuning software for each DAC.

At the set frequency the level is 20 log10(Q): Butterworth -3.01 dB, Bessel -4.77 dB (-4.73 dB at 0.58) and
Linkwitz-Riley -6.02 dB. Bessel's frequency is the pole frequency, not the -3 dB point.

## Chebyshev low and high pass

2nd order Chebyshev type I, from Orfanidis, *Introduction to Signal Processing*, Prentice Hall 1996, section 11.6.6
"Chebyshev Filter Design": the analog prototype's poles at order 2, then the bilinear transform. With ripple r dB,
u = 10^(r / 20), epsilon = sqrt(u^2 - 1) and a = asinh(1 / epsilon) / 2, the poles are
-sinh(a) sin(pi / 4) +- j cosh(a) cos(pi / 4), so their product is cosh(2 a) / 2 = u / (2 epsilon) and their sum
sqrt(2) sinh(a) = sqrt(2 b - 1). With s in units of the ripple band edge:

    H(s) = c / (s^2 + p s + b)
    b = u / (2 epsilon) (pole product),  p = sqrt(2 b - 1) (pole sum)
    c = b / u (DC gain 1 / u, the ripple peaks at 0 dB, as Orfanidis)

The high pass is the low pass with s replaced by 1 / s. The bilinear transform with T = tan(pi f / Fs) maps the band
edge to f:

    low pass:  D = 1 + p T + b T^2,  b0 = c T^2 / D,  a1 = (2 b T^2 - 2) / D,  a2 = (1 - p T + b T^2) / D
    high pass: D = b + p T + T^2,    b0 = c / D,      a1 = (2 T^2 - 2 b) / D,  a2 = (b - p T + T^2) / D

b1 = +/-2 b0 and b2 = b0; the gain scales b0, b1, b2. T = tan(w0 / 2) is given as sin(w0) / (1 + cos(w0)) (S5). The
frequency is the ripple band edge, not the -3 dB point. A ripple that is not above 0 is impossible: `ok` false with
the flat biquad ([the levels](API.md#the-chebyshev-pass-band)).

## Notch, band pass and all pass

From Mitra, section 4.5 "Simple Digital Filters":

    band pass: (1 - k) / 2 * (1 - z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
    notch:     (1 + k) / 2 * (1 - 2 b z^-1 + z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
    k = (1 - t) / (1 + t),  t = tan(pi BW / Fs),  bandwidth BW = f0 / Q

The notch uses b = cos(w0). The band pass places w0 midway between the band edges w1, w2 = w0 -+ pi BW / Fs, which
gives biquads that match the biquads the manufacturer's tuning software outputs. It uses
b = cos((w2 + w1) / 2) / cos((w2 - w1) / 2) = cos(w0) / cos(pi BW / Fs), the lowpass to bandpass relation of A. G.
Constantinides, "Spectral transformations for digital filters", Proc. IEE, vol. 117, 1970, pp. 1585-1590. The identity
1 / cos(x) = sqrt(1 + tan(x)^2) reuses t instead of calculating a cos.

The 2nd order all pass is the one the notch is built from (Mitra section 4.6, "Allpass Transfer Function"):
notch = (1 + A(z)) / 2, so

    A(z) = (k - b (1 + k) z^-1 + z^-2) / (1 - b (1 + k) z^-1 + k z^-2),  b = cos(w0)

Its phase is -180 degrees at f0, and the bandwidth sets how fast the phase turns. Since (1 + k) / 2 = 1 / (1 + t) and
(1 - k) / 2 = t / (1 + t), one divide gives every coefficient of all three (O3).

The tan of the half bandwidth w0 / 2Q comes from sin and cos as tan = sin / cos (optimisation S5). A half bandwidth of
pi / 2 or more is a band wider than everything up to Nyquist. Its tan does not exist or is negative, and it gives an
unstable filter, so it is an impossible input. The centred band pass also needs both band edges between 0 and Nyquist.
Otherwise its centring factor is above 1 and the filter is unstable, which is always so below Q 0.5.

## RBJ notch, all pass and band pass

The RBJ cookbook notch, APF and BPF (constant 0 dB peak gain) are the same three filters with RBJ's
alpha = sin(w0) / (2 Q) in place of t, and the band pass not centred (b = cos(w0)). With t = alpha, 1 / (1 + t) = 1 / a0
and k = (1 - alpha) / a0.

## Impossible inputs

Every design function returns `ok` false with the flat biquad, never a broken filter, when:

- the sample rate is not a finite positive number;
- the frequency is not above 0 and below Nyquist;
- the gain or ripple is not a finite number, or, for the Chebyshev types, the ripple is not above 0;
- for the types with a Q, the Q is not a finite positive number;
- for the notch, band pass, all pass and 3 dB peaking, the half bandwidth w0 / 2Q is 90 degrees or more, and for
  `FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED`, the half bandwidth dw / 2 of its analog band edges is 90 degrees or more;
- for the centred band pass, the band reaches below 0 Hz or above Nyquist;
- any of the five coefficients is not a finite number, for example from an absurd gain.

## NaN

A NaN or an infinity is recognized from the bits of the double: the exponent all ones (a NaN also has a mantissa that
is not 0). Every test of a range (`positive`, `between`, `within` in `src/double_bits.h`) first requires a finite
number from those bits, then compares real numbers; to_fixed_word() tests a NaN the same way. This is smaller than
`std::isfinite` on the ESP32 and gives the same answers when the code is built with `-ffast-math` or
`-ffinite-math-only`, which let a compiler assume a comparison with a NaN never happens (`test/fast_math.cpp`).

## Linkwitz transform

The Linkwitz transform, as published by Siegfried Linkwitz (linkwitzlab.com), is the analog section that moves a
sealed box's low frequency response from its resonance f0, Q q0 to a target fp, Q qp:

    H(s) = (s^2 + (w0 / q0) s + w0^2) / (s^2 + (wp / qp) s + wp^2),  w0 = 2 pi f0,  wp = 2 pi fp

by the bilinear transform s = k (1 - z^-1) / (1 + z^-1), k = wc / tan(wc / (2 Fs)), prewarped at fc = (f0 + fp) / 2, the
point the miniDSP and CamillaDSP implementations use too. Written in x = w / k = (f / fc) tan(pi fc / Fs), each side of
the section is x^2 + x / q + 1, 2 (x^2 - 1), x^2 - x / q + 1 before division by a0, so one function gives the numerator
and the denominator. The low frequency gain is (f0 / fp)^2 and high frequencies are unchanged. At the frequencies it is
used at (below a few hundred Hz) the choice of fc moves the result far less than the rounding to 5.27, and the digital
response is within 0.0001 dB of the analog one. Matched-z alternatives (for example Gunness and Chauhan, 2007) improve
the response near Nyquist, where a Linkwitz transform is not used.

## Gain and delay

`design_gain_biquad()` returns a biquad that only scales: b0 = 10^(gain / 20), negated for polarity, the rest 0.

`all_pass_frequency_from_delay(Fs, T, fx)` returns the corner fc of the 1st order all pass, `FILTER_TYPE_ALL_PASS_1`.
The digital 1st order all pass has a flat level and the phase

    phase(f) = -2 atan(tan(pi f / Fs) / tan(pi fc / Fs))

and a true delay T has the phase -2 pi f T. With fx = 0 the corner gives the delay T at DC, the slope of the phase
there:

    tan(pi fc / Fs) = 1 / (Fs T)

With fx above 0 the corner gives the phase of the delay at fx (a crossover frequency, where two drivers add):

    tan(pi fc / Fs) = tan(pi fx / Fs) / tan(pi fx T)

which needs fx T below 1/2 (a delay under half a period; 69 mm at 2.5 kHz). The two agree as fx falls to 0. An all pass
is not a true delay: the match is exact at the one frequency chosen, and a long delay departs from it elsewhere. The
tables are measured at 96 kHz, 343 m/s (`test/all_pass_delay.cpp`).

Phase at 2.5 kHz, in degrees, for a corner at DC and at 2.5 kHz:

| Offset | True delay | Corner for DC (1 / (pi T)) | Corner for 2.5 kHz | Corner for 2.5 kHz in Hz |
|---|---|---|---|---|
| 20 mm | -52.5 | -48.8 | -52.5 | 5,037 |
| 40 mm | -105.0 | -84.9 | -105.0 | 1,922 |
| 60 mm | -157.4 | -108.0 | -157.4 | 500 |

Delay kept (phase delay as a share of the true delay) with the corner for DC:

| Offset | Samples | 10 Hz | 1 kHz | 2.5 kHz |
|---|---|---|---|---|
| 21 mm | 5.9 | 99.0 % | 97.9 % | 92.6 % |
| 36 mm | 10.1 | 99.7 % | 96.3 % | 83.6 % |
| 107 mm | 29.9 | 100.0 % | 79.1 % | 48.3 % |

Without the sample rate the corner is approximated by 1 / (pi T) at DC and by fx / tan(pi fx T) at fx; the sample rate
makes both exact, which matters at lower rates (48 kHz, 20 mm, fx = 2.5 kHz: 4,938 Hz exact, 5,072 Hz approximated).

## Q from octaves

The RBJ cookbook's relation between a bandwidth BW in octaves and Q:

    1 / Q = 2 sinh(ln(2) / 2 x BW x w0 / sin(w0))

As an optimisation, sinh is derived from exp.

`q_from_octaves()` follows the RBJ cookbook's relation exactly. The cookbook derives it for the analog filter and
carries it to the digital one with the frequency warped by w0 / sin(w0). So the -3 dB edges of the digital band pass
are the asked octaves apart for a narrow band, and the distance changes as the band gets wider or its centre nears
Nyquist. The -3 dB width measured on the RBJ band pass (`FILTER_TYPE_BAND_PASS` on `STANDARD_PROFILE`) made with it at
48 kHz (`test/octaves.cpp`):

| Centre | 0.33 octave | 1 octave | 2 octaves | 3 octaves |
|---|---|---|---|---|
| 100 Hz | 0.330 | 1.000 | 2.000 | 3.000 |
| 1000 Hz | 0.330 | 1.000 | 1.998 | 2.992 |
| 4000 Hz | 0.330 | 0.997 | 1.972 | 2.902 |
| 8000 Hz | 0.330 | 0.989 | 1.923 | 2.774 |
| 12000 Hz | 0.330 | 0.991 | 1.940 | 2.837 |
| 16000 Hz | 0.332 | 1.044 | 2.223 | 3.452 |

If the -3 dB edges must be exactly a given distance apart, measure the response with `calculate_gain_db()` and adjust
the octaves until they are.

## Magnitude

The gain at w = 2 pi f / Fs uses the RBJ cookbook's form in phi = sin^2(w / 2), which keeps its precision at low
frequencies where the cos(w) form cancels:

    |N|^2 = (b0 + b1 + b2)^2 - 4 (b0 b1 + 4 b0 b2 + b1 b2) phi + 16 b0 b2 phi^2

and the same for the denominator with (1, a1, a2). One function gives both sides.

A list multiplies its numerators and its denominators and divides once, since a division is a software call on the
ESP32 that costs about three multiplies. The list's |H|^2 is kept at or above 1e-20 (-200 dB), because rounding can
take the value at a zero of the response slightly below 0. One logarithm then gives the dB. A coefficient that is not
finite would pass the floor as 1e-20, so `calculate_gain_db()` and the peak search check every coefficient first.

Each side is written as a polynomial in phi, constant - linear phi + quadratic phi^2. Its three terms depend on the
coefficients only, so a search works them out once per biquad: `MagnitudeTerms`, and `MagnitudeTermsF` in single
precision for the peak search's sweep.

10 log10(x) is worked out as (10 / ln 10) ln(x), with the library's own ln. It writes x = m 2^e with m between
sqrt(1/2) and sqrt(2), and works out ln m = 2 atanh((m - 1) / (m + 1)) by its series to the 19th power. So the maths
library's `log` and `log10` are not linked. The tests check the gain against the transfer function evaluated directly,
within 1e-6 dB per dB of level.

## Peak search

`search_peak_gain_db()` works in three steps.

1. Sweep: the list at `f_start`, every 1/24 octave (the frequency multiplied by a step ratio from one exp), and
   `f_stop` (or Nyquist, the lower). The search takes up to 16 biquads that are not flat (flat ones are left out); the
   sweep is in single precision
   (the ESP32 has a single precision FPU and does double precision in software, about 100 times slower), with its own
   sine: the angle pi f / Fs stays between 0 and pi / 2, so a polynomial (Abramowitz and Stegun 4.3.97, error below
   2e-9) serves without the maths library's `sinf`. Each side's terms are worked out once and kept on the stack, in
   double and in single precision. A chain whose terms do not fit single precision is swept in double precision. Either
   way the sweep keeps each point's |H|^2 in single precision, so the search covers responses up to about 385 dB
   (`FLT_MAX`, 3.4e38); above that the sweep reads flat and only its first point is refined.
2. Peaks: a sweep point is a peak if it rises above the point before it by a factor 1.00001 (single precision noise on
   a flat top is not a peak), is not below the point after it, and is within 20 dB of the highest sweep point; the
   first point counts as rising and the last needs only to rise. The highest sweep point is always a peak. The sweep is
   run twice, the first time only to find the highest point, so the 20 dB count from the whole sweep without a list of
   peaks to keep.
3. Refinement: each peak is refined in double precision by a golden-section search between its two neighbours (the
   bracket, 1/12 octave, narrows by 0.618 at each of 12 steps, one evaluation a step), keeping the highest
   value seen, the peak point itself included. The result is the highest value of all the refinements, so it comes
   from double precision evaluations only.

With `along` true, every evaluation in these steps gives the highest level along the list instead of its gain at the
end. It keeps a running product of the biquads' |H|^2 and the highest value of that product, which starts at 1, the
input level. In double precision the product is kept as a numerator and a denominator: a level after a biquad is a new
highest when the numerator is above the highest value times the denominator, one multiplication a biquad, and only a
new highest needs a division. The sweep, the peak rule, the refinement and the pole frequencies run unchanged on this
level. Flat biquads are left out here as well; because the input level counts, leaving them out changes nothing.

A sharp peak (high Q, or near Nyquist, where the bilinear transform narrows it) can lie between two steps. A plain
sweep at 24 steps per octave reads a Q 10, +15 dB peak near 18.5 kHz at 48 kHz up to 7.9 dB low. The sweep only has to
make a local maximum next to the peak, and the refinement finds the top.

Each refinement finds one top between two sweep points, and the pole frequencies are refined only for narrow poles.
So the search can fall short of the highest gain in two ways:

- Two tops closer than one step, such as two narrow boosts side by side near Nyquist, share one refinement, which can
  settle on the lower top. A chain of ten narrow boosts at 44.1 kHz with two of them near 15.9 kHz gave 0.023 dB below
  the highest gain.
- A rise narrower than one step, away from a narrow pole, makes no local maximum of the sweep and is not refined. Along
  the list this gave up to 0.032 dB below the highest level, and a narrow band can be missed by more, for example
  Q 100 near 27 Hz at 96 kHz.

Over 45,000 random chains of the kinds below (bands up to Q 50, from 20 Hz), 4 results were between 0.01 and 0.032 dB
below a dense scan and the rest within 0.01 dB.

The tests (`test/peak_search.cpp`) run the search on random driver chains, on chains of one or two sharp bands (Q up
to 50) and on chains of ten narrow boosts. They compare it with the same method in double precision throughout (largest
difference 1.3e-6 dB; limit 3e-5 dB, the largest of the 45,000 chains being 2.2e-5 dB, where both refinements stop
short of a very sharp top) and with a dense scan of 4096 steps per octave (largest shortfall 1.1e-5 dB). The same
checks with `along` true compare the level along the list with the same method along the list in double precision
(largest difference 1.3e-6 dB) and with a dense scan of the level after each biquad (largest shortfall 0.0047 dB).

A biquad with b0 = 1, b1 = a1 and b2 = a2 has the same numerator and denominator, so its gain is exactly 1 at every
frequency. It is left out of the search without changing a bit of the result. This matters because a DSP has more
biquads than a setting uses.

## Sine and cosine

The library's angles are all between 0 and pi: w0 is below Nyquist, and half bandwidths are below pi / 2. The maths
library's sin and cos handle any argument. Most of their flash, about 3.4 KB of 5.7 KB on the ESP32, is the reduction of
large arguments (`__kernel_rem_pio2`, floor, scalbn), which this range never needs.

`src/trig.h` is fdlibm's sin and cos (k_sin.c, k_cos.c, e_rem_pio2.c, s_sin.c, s_cos.c, Sun Microsystems 1993, used
under its notice), with only the reduction paths for positive arguments up to pi. It has the same polynomial kernels,
constants and operations as the newlib the ESP32 uses. On a PC the results are within 1 ulp of `std::sin` and
`std::cos`. On an ESP32 every filter type gave the same fixed point coefficients as the plain formulas.

One call gives both sin and cos and shares the reduction. With `want_sin` false only cos is given, and the kernel it
does not need is left out (optimisations S6, S8). `design_biquad()` calculates w0, cos(w0) and sin(w0) once for
every type (S4), and tan is made from sin and cos (S5).

## Fixed point

`Scale::SCALE_POWER_OF_TWO` multiplies by 2^fraction_bits, the exact fixed point value. `Scale::SCALE_FULL_SCALE`
multiplies by (2^31 - 1) / 2^(31 - fraction_bits) instead (0x7FFFFFFF / 16 for 5.27). This is slightly smaller, so
that full scale maps exactly onto INT32_MAX. It is the scaling of the TAS58xx coefficients that the manufacturer's
tuning software outputs. Both scales round to nearest, half away from zero.

Against the exported coefficients, the exact 2^27 scale was 1 LSB out in about 8 % of them (those near a rounding
boundary), and the scale (2^31 - 1) / 16 in none. Rounding to nearest matched, and truncating toward zero did not.

Rounding: the conversion to an integer truncates toward zero, and x minus its integer part is exact in double, so
comparing the fraction with 0.5 is exact. The conversion uses only arithmetic, which the ESP32 has in ROM; ldexp, round
and fmax would add about 680 bytes of flash (optimisations S1 to S3). Every step is exact, so the results are bit for
bit those of ldexp, round and fmax.

Rounding that keeps the sums works as follows. b0, b2 and a2 are rounded to nearest. a1 is then chosen so that
1 + a1 + a2 is nearest its exact value. b1 is chosen so that the numerator's sum is nearest the exact ratio of the two
sums (the response at 0 Hz) times the written denominator's sum.

The sums are the two sides' values at z = 1 (0 Hz), about w^2 for a filter at angular frequency w. For a filter at
20 Hz they are a few hundred steps of 5.27, while the coefficients themselves are 134 million steps. A low filter's
response near its corner is set by those small values: a zero's or pole's angle has
cos theta = (c0 + c2 - sum) / (2 sqrt(c0 c2)), and the coefficients' own rounding errors enter only through w^2 or
sin w.

Rounding the three coefficients of a side apart lets a sum drift by up to 1.5 steps. That moved a 20 Hz, Q 16 peaking
filter at 96 kHz by up to 0.9 dB from the exact filter formula result. With the sums kept it is within 0.26 dB, and
every type's worst case is as close to the exact filter formula result as before or closer (`test/parity.cpp` checks
this for every type). Holding the ratio, rather than the numerator's own sum, keeps an all pass an all pass (its two
sums are equal) and keeps a peaking filter's 0 Hz gain at unity. For settings above about 100 Hz the fixed point
coefficients are the same either way in most cases, and the response differs by less than 0.01 dB.

The manufacturer's tuning software rounds each coefficient on its own. Using the 61 test biquads exported from the
TAS58xx manufacturer's tuning software, the library's fixed point coefficients are within 1 LSB of the exported
coefficients, and the response of each biquad is within 0.1 dB of the exported biquad's response or closer to the exact
filter formula result ([Accuracy](#accuracy)).

The rule applies to a side whose factors are the same power of two, as in `TI_TAS58XX_EQ_FORMAT`. The TAS57xx formats
and `TI_AIC32X4_EQ_FORMAT`, whose factors differ between b0 and b1, keep each coefficient rounded on its own. A sum or a
derived coefficient that would not fit the format also keeps each coefficient rounded on its own. That happens for a
large gain far from 0 Hz, where one step in the sum makes no difference.

Packing: `pack_biquad()` works in double precision, in one path. Each coefficient is multiplied by its factor
(+-2^k, exact) and by the format's unit, and rounded to a fixed point coefficient. The numerator's scale (below) is
worked out first and is 1.0 when the numerator fits, so every biquad takes the same steps. The sums are kept as above,
with the targets worked out in double precision from the `Biquad`'s own sums.

A fixed point coefficient can differ by 1 LSB from a calculation in exact arithmetic only in two cases: where the value
is within about 1e-6 of a step from half way, or where 1 + a1 + a2 is so small that its double sum is off by more than
a step in the numerator's target.

Overflow (`Overflow::OVERFLOW_SCALE_NUMERATOR`, the default): b0, b1 or b2 may not fit, for example where a high pass
with a large boost has b1 = -2 b0 beyond -16 in 5.27. Then all three are scaled down together, so that the largest
becomes the largest stored value. The response keeps its shape at a lower level, and the manufacturer's tuning
software outputs the same scaled coefficients. The factor (the largest stored value / the largest numerator
coefficient, one division) is reported as `numerator_scale`. Clipping one coefficient would change the shape.

`pack_biquad()` returns `ok` false when a1 or a2 does not fit, and when any coefficient does not fit with
`Overflow::OVERFLOW_STRICT`. It also returns `ok` false for more than 31 fraction bits, which is not a 32 bit format.

Stability: `pack_biquad()` returns `ok` false for a filter whose rounded a1 and a2 would be unstable, so an unstable
filter never reaches a DSP. At very low frequencies relative to the sample rate, the poles sit so close to z = 1 that
rounding a1 and a2 can put them on or outside the unit circle. The test is the stability triangle |a2| < 1 and
|a1| < 1 + a2. It is made in double precision on the rounded coefficients in the standard form's signs: each fixed
point coefficient, with its factor undone (a division by +-2^k, exact), is compared with the unit.

## Biquad formats

`pack_biquad()` applies a format's `multiply_by` (each coefficient's sign and scaling), its write order, the fixed point
conversion above, the padding and the byte order. The library's formats and their sources are as follows:

- `TI_TAS58XX_EQ_FORMAT`: TAS5805M datasheet (SLASEH5D) section 7.5.2.5 and TAS5825M datasheet (SLASEH7H) section
  9.5.2.5: the biquad coefficients are in book 0xAA, the five of a biquad written in order; 5.27, b0 b1 b2 a1 a2 with a1
  and a2 negated, 4 bytes, most significant byte first, as TI's process-flow application notes for the TAS5805M
  (SLOA263A) and the TAS5825M. The scaling comes from the coefficients exported from the manufacturer's tuning software,
  which are rounded with 1.0 = (2^31 - 1) / 16.
- `TI_TAS57XX_EQ_FORMAT` and `TI_TAS57XX_BASS_ENHANCER_FORMAT`: TAS5754M datasheet (SLAS987), coefficient RAM of the
  miniDSP; TI document SLAU577A (TAS5754M process flows): 1.23 in the top 3 bytes of 4, most significant byte first. The
  EQ blocks store b0, b1 / 2, b2, -a1 / 2, -a2; the bass enhancer's sections -a1 / 2, -a2, b0 / 2, b1 / 4, b2 / 2 (the
  DSP doubles the stored values). The same packing was observed in the TAS57xx code of airplay-esp32
  ([ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tas57xx-tas5754m-tas5756m)).
- `TI_AIC32X4_EQ_FORMAT`: TLV320AIC3204 application reference guide (SLAA557), Table 2-18 and sections 5.12 and 5.13:
  each biquad's N0, N1, N2, D1, D2 in that order, 24 bit coefficients in the first 3 of 4 registers, most significant
  byte first, and a flat biquad's N0 is 0x7FFFFF. The exports of the manufacturer's tuning software give the rest: the
  biquad is (N0 + 2 N1 z^-1 + N2 z^-2) / (1 - 2 D1 z^-1 - D2 z^-2), so N1 is b1 / 2, D1 is -a1 / 2 and D2 is -a2, with
  1.0 = 2^23 - 1.

Every enumeration value starts with its enumeration's name, for example `Coefficient::COEFFICIENT_B0` and
`Endian::ENDIAN_BIG`, as ESPHome requires. Platform headers define common names as macros: `B0` in ESP-IDF's
`sys/termios.h` and Arduino's `binary.h`, `BIG_ENDIAN` and `PI`. How to add a DAC is described in
[ADDING_A_DAC.md](ADDING_A_DAC.md).

## Build options

Every filter type is built for every profile by default. A build can select the filter types it uses and the profiles
it designs for, and the library then holds only the formulas those filter types use on those profiles
([API.md](API.md#build-options)). `MICRO_DSP_SELECTED_FILTER_TYPES` with one `MICRO_DSP_WITH_<FILTER_TYPE>` per filter
type selects the types, where `<FILTER_TYPE>` is the `FilterType` value without `FILTER_TYPE_` (for example
`MICRO_DSP_WITH_EQUALIZER_BY_Q`). `MICRO_DSP_SELECTED_PROFILES` with one `MICRO_DSP_WITH_PROFILE_<PROFILE>` per profile
selects the profiles, for example `MICRO_DSP_WITH_PROFILE_TI_TAS58XX`. A filter type that is not built, and a formula that
a profile needs and the build leaves out, give `ok` false with the flat biquad.

`src/selected_types.h` turns the two selections into `MICRO_DSP_TYPE_<FILTER_TYPE>` and `MICRO_DSP_PROFILE_<PROFILE>` (1 or
0), then into `MICRO_DSP_HAS_<FORMULA>` for each formula that is built and for each group of formulas that share code.
Each `MICRO_DSP_HAS_` is defined or not, with no value. The library takes its options from the compiler's flags, so
ESPHome's code generation passes them as build flags with `cg.add_build_flag()`:

    cg.add_build_flag("-DMICRO_DSP_SELECTED_FILTER_TYPES")
    cg.add_build_flag("-DMICRO_DSP_WITH_EQUALIZER_BY_Q")
    cg.add_build_flag("-DMICRO_DSP_SELECTED_PROFILES")
    cg.add_build_flag("-DMICRO_DSP_WITH_PROFILE_TI_TAS58XX")

## Ranges

Every type is stable and has its defining property within 0.0001 dB (a peaking filter's level at f0 equals its gain, a
shelf's two plateaus, a notch 0 at f0, the all passes flat, and so on) for sample rates 32 to 192 kHz, frequencies from
5 Hz to the lower of 20 kHz and 0.49 of the sample rate, gains -24 to +24 dB, Q 0.1 to 20 and Chebyshev ripples 0.1 to
3 dB.

### Low frequency limit from rounding

A DSP stores the coefficients in its own fixed point format, and rounding to it limits how low a filter can go. The
table below gives, for each type, the lowest frequency at which the filter still matches its design within 0.1 dB
once rounded. Above that frequency every setting stays within 0.1 dB up to the top of the test (the
lower of 20 kHz and 0.49 of the sample rate); there is no limit at the top.

What sets these frequencies:

- **The biquad format, not the formulas.** At a low frequency relative to the sample rate, a filter's poles sit very
  close to z = 1, and the smallest step of a1 and a2 (2^-27 in 5.27, 2^-23 in 1.23, 16 times coarser) is no longer small
  beside that distance: rounding moves the filter's frequency, Q or gain a little. Any program that writes these
  coefficients to the same DSP meets the same limit. Using the 61 test biquads exported from the TAS58xx manufacturer's
  tuning software, their coefficients are within 1 LSB of the library's. Below the lowest frequency the filter still
  works and is still written, but it differs from its design by more than 0.1 dB, by more as the frequency falls.
  `pack_biquad()` returns `ok` false when rounding would make the filter unstable.
- **The ratio to the sample rate.** What counts is f / Fs: 31 Hz at 96 kHz is as hard as 15.5 Hz at 48 kHz. The
  TAS58xx runs its DSP at 88.2 kHz with input of the 44.1 kHz family and at 96 kHz otherwise, about twice the
  frequency of a 48 kHz DSP of the same format, and the TAS57xx and the TLV320AIC3204 at the
  input rate.
- **The settings.** The "All Settings" columns are set by the settings at the ends of the ranges: Q 20 for the peaking
  types, the shelves and the band filters (the narrowest filters, whose poles are closest to the unit circle), Q 0.1
  to 0.3 for the low pass, and mostly a gain of +-18 to +-24 dB. For example the equalizer at 96 kHz is 23 Hz in
  the "All Settings" column and 12 Hz in the "Typical Settings" column.
- **No DC leak from the 5.27 high pass.** 5.27 stores b1 = -2 b0 rounded on its own, which alone would leave
  b0 + b1 + b2 a little above 0 and let some DC through; the library chooses b1 so that the numerator's sum is nearest
  its exact value (rounding that keeps the sums, below), so the high passes are no harder than the other
  types. With typical settings at 96 kHz every 5.27 type is within 0.1 dB above 72 Hz, set by the notches; without
  them, above 27 Hz, set by the Mitra band pass.
- **The error of a rounded 5.27 high pass.** The largest difference between the rounded filter and the exact one, 5 Hz
  to the top, for a high pass of Q 0.707 (from `test/range_tests.cpp --table`, steps of 1 %). It grows with the sample
  rate, as the poles move towards z = 1; the TAS58xx's DSP runs at 88.2 or 96 kHz (above), and 192 kHz is shown for the
  trend:

  | 5.27 high pass, Q 0.707 | 48 kHz | 96 kHz | 192 kHz |
  |---|---|---|---|
  | 15 Hz | 0.003 dB | 0.020 dB | 0.093 dB |
  | 30 Hz | 0.001 dB | 0.003 dB | 0.022 dB |

  The worst point is at 5 Hz, where the filter already cuts the level by 19 dB (15 Hz) or 31 dB (30 Hz).
- **Notches.** Near the dip the response is so steep that the small shift of the notch frequency from rounding reads
  as a large difference in dB.
- **The test.** `test/range_tests.cpp --table` prints the table's rows and `test/format_limits.h`, the limits at every
  sample rate (about 3 minutes; without `--table` the same test runs with 40 random settings per step and reports
  limits found from those). Each frequency is a step of a grid of 60
  steps from 5 Hz to the top, each about 15 % above the last, so the true limit lies between a frequency in the table
  and the step below; 5 Hz means every step passed. At each step it designs the type for the settings below, rounds it
  to the format, and compares the two responses at frequencies from 10 Hz up, each 6 % above the last, wherever the
  exact response is within 40 dB of its own peak. The settings are the grid (gains -24, -18, -12, -6, -3, 0, 3, 6, 12,
  18, 24 dB, also for the Chebyshev types; Q 0.1, 0.2, 0.3, 0.5, 0.707, 1, 2, 5, 10, 20; ripples 0.1, 0.5, 1, 3 dB), and
  400 random settings over the whole range and 400 over the typical range, from a fixed seed (20261123), at each step.
  The numbers belong to these settings and these check frequencies: more settings, or a finer check step, can only raise
  a limit, and a notch's, whose dip is steep, the most.

### Lowest Frequency Limits

The table lists, for each type, the lowest frequency in Hz at which the rounded filter is within 0.1 dB of its
design, for each format and sample rate. The Typical Settings columns use gains -12 to +12 dB and Q 0.5 to 5. The All
Settings columns use gains -24 to +24 dB and Q 0.1 to 20.

Each row is one formula, named as `test/range_tests.cpp` prints it. [Conventions](#conventions) lists the formulas, and
[ADDING_A_DAC.md](ADDING_A_DAC.md) the formula each `FilterType` uses on each profile. `EQUALIZER` is the Zolzer
equalizer, `PEAKING` the RBJ peaking equalizer, `PEAKING_3DB_FROM_PEAK` the Orfanidis equalizer and
`PEAKING_ANALOG_MATCHED` the peaking matched to its analog response. `LOW_PASS` and `HIGH_PASS` are the 2nd order low
and high pass, the `FIRST_ORDER` rows the 1st order filters, and `NOTCH`, `BAND_PASS` and `ALL_PASS_SECOND_ORDER` the
Mitra formulas, with `_RBJ` the RBJ cookbook's.

<table>
<tr><th rowspan="3">Type</th><th colspan="8" align="center" style="text-align:center">Lowest frequency (Hz) within 0.1 dB</th></tr>
<tr><th colspan="2" align="center" style="text-align:center">5.27 at 88.2 kHz</th><th colspan="2" align="center" style="text-align:center">5.27 at 96 kHz</th><th colspan="2" align="center" style="text-align:center">1.23 at 44.1 kHz</th><th colspan="2" align="center" style="text-align:center">1.23 at 48 kHz</th></tr>
<tr><th>Typical Settings</th><th>All Settings</th><th>Typical Settings</th><th>All Settings</th><th>Typical Settings</th><th>All Settings</th><th>Typical Settings</th><th>All Settings</th></tr>
<tr><td><code>EQUALIZER</code></td><td align="right">10</td><td align="right">15</td><td align="right">12</td><td align="right">23</td><td align="right">41</td><td align="right">83</td><td align="right">47</td><td align="right">83</td></tr>
<tr><td><code>PEAKING</code></td><td align="right">15</td><td align="right">36</td><td align="right">18</td><td align="right">36</td><td align="right">47</td><td align="right">110</td><td align="right">63</td><td align="right">110</td></tr>
<tr><td><code>PEAKING_3DB_FROM_PEAK</code></td><td align="right">15</td><td align="right">27</td><td align="right">18</td><td align="right">23</td><td align="right">72</td><td align="right">110</td><td align="right">110</td><td align="right">110</td></tr>
<tr><td><code>PEAKING_ANALOG_MATCHED</code></td><td align="right">15</td><td align="right">36</td><td align="right">18</td><td align="right">36</td><td align="right">47</td><td align="right">110</td><td align="right">55</td><td align="right">110</td></tr>
<tr><td><code>BASS_SHELF</code></td><td align="right">7</td><td align="right">8</td><td align="right">8</td><td align="right">8</td><td align="right">31</td><td align="right">31</td><td align="right">36</td><td align="right">36</td></tr>
<tr><td><code>TREBLE_SHELF</code></td><td align="right">7</td><td align="right">31</td><td align="right">8</td><td align="right">27</td><td align="right">55</td><td align="right">96</td><td align="right">55</td><td align="right">127</td></tr>
<tr><td><code>LOW_SHELF</code><br><code>HIGH_SHELF</code></td><td align="right">18</td><td align="right">36</td><td align="right">20</td><td align="right">41</td><td align="right">55</td><td align="right">127</td><td align="right">63</td><td align="right">127</td></tr>
<tr><td><code>LOW_PASS</code></td><td align="right">15</td><td align="right">31</td><td align="right">18</td><td align="right">36</td><td align="right">63</td><td align="right">110</td><td align="right">63</td><td align="right">127</td></tr>
<tr><td><code>HIGH_PASS</code></td><td align="right">10</td><td align="right">15</td><td align="right">10</td><td align="right">18</td><td align="right">41</td><td align="right">63</td><td align="right">41</td><td align="right">72</td></tr>
<tr><td><code>LOW_PASS_CHEBYSHEV</code></td><td align="right">18</td><td align="right">41</td><td align="right">23</td><td align="right">36</td><td align="right">83</td><td align="right">146</td><td align="right">83</td><td align="right">146</td></tr>
<tr><td><code>HIGH_PASS_CHEBYSHEV</code></td><td align="right">6</td><td align="right">6</td><td align="right">6</td><td align="right">6</td><td align="right">41</td><td align="right">41</td><td align="right">41</td><td align="right">41</td></tr>
<tr><td><code>NOTCH</code></td><td align="right">72</td><td align="right">146</td><td align="right">72</td><td align="right">146</td><td align="right">295</td><td align="right">295</td><td align="right">295</td><td align="right">295</td></tr>
<tr><td><code>NOTCH_RBJ</code></td><td align="right">72</td><td align="right">146</td><td align="right">72</td><td align="right">146</td><td align="right">295</td><td align="right">295</td><td align="right">295</td><td align="right">295</td></tr>
<tr><td><code>BAND_PASS</code></td><td align="right">36</td><td align="right">36</td><td align="right">27</td><td align="right">27</td><td align="right">83</td><td align="right">83</td><td align="right">41</td><td align="right">83</td></tr>
<tr><td><code>BAND_PASS_RBJ</code></td><td align="right">10</td><td align="right">15</td><td align="right">10</td><td align="right">18</td><td align="right">41</td><td align="right">63</td><td align="right">41</td><td align="right">55</td></tr>
<tr><td><code>LOW_PASS_FIRST_ORDER</code><br><code>HIGH_PASS_FIRST_ORDER</code><br><code>ALL_PASS_SECOND_ORDER</code><br><code>ALL_PASS_SECOND_ORDER_RBJ</code><br><code>ALL_PASS_FIRST_ORDER</code></td><td align="right">5</td><td align="right">6</td><td align="right">5</td><td align="right">5</td><td align="right">5</td><td align="right">5</td><td align="right">5</td><td align="right">5</td></tr>
</table>

The bass and treble shelf types are set by gain alone, so their typical settings differ from all settings only in
gain, or are the same. The Chebyshev types take a gain and a ripple (ripple 0.1 to 3 dB in both).

### Gains that fit without scaling

b0, b1 and b2 grow with the gain, and a fixed point coefficient holds a limited range: -16 to just under 16 in 5.27, and
-1 to just under 1 in 1.23. When one does not fit, `pack_biquad()` scales all three down together (`numerator_scale`;
the shape is kept, the level drops; see [Overflow](API.md#overflow)). The table, whose rows are the formulas of
[the table above](#lowest-frequency-limits), gives for each type the largest boost
and the largest cut in dB, up to 24, that fit without scaling for every setting: every frequency step of the test grid
(5 Hz to the top), Q 0.1 to 20 and ripple 0.1 to 3 dB. It is found by bisection on the gain, which grows b0, b1 and b2
in step with it (`test/range_tests.cpp --table`, with 100 random Q and ripples per frequency step besides the grid).
24.0 means every gain up to 24 dB fits.

- **5.27:** the high pass has b1 = -2 b0, so once its pass band gain is above about +18 dB b1 is more than 16 and
  does not fit; the high shelf, treble shelf and Chebyshev high pass reach the same limit. Cuts always fit.
- **1.23:** a peak, shelf or high pass boost has b0 above 1, so none fits unscaled (0.0). The numerator is scaled
  down, and the manufacturer's tuning software outputs the same scaled coefficients
  ([Boosts on the TAS57xx](API.md#boosts-on-the-tas57xx)). The low pass
  types start from a b0 well below 1 and fit a boost of up to about 2 dB. Cuts fit up to 24 dB, except the low, high
  and treble shelves: the treble shelf fits a cut of 11.9 dB at 48 kHz. The notch and band pass types have no gain and
  show 24.0; the last row shows the lowest of its types (the 1st order passes; the all pass types have
  no gain). Settings whose numerator is scaled even at 0 dB are left out: in 1.23, 346 of 6,600 `PEAKING` settings
  at 44.1 kHz and 319 of 6,600 at 48 kHz, and 1 of 6,240 `HIGH_PASS_CHEBYSHEV` settings at 48 kHz.

<table>
<tr><th rowspan="3">Type</th><th colspan="8" align="center" style="text-align:center">Largest gain (dB) that fits without scaling</th></tr>
<tr><th colspan="2" align="center" style="text-align:center">5.27 at 88.2 kHz</th><th colspan="2" align="center" style="text-align:center">5.27 at 96 kHz</th><th colspan="2" align="center" style="text-align:center">1.23 at 44.1 kHz</th><th colspan="2" align="center" style="text-align:center">1.23 at 48 kHz</th></tr>
<tr><th>Boost</th><th>Cut</th><th>Boost</th><th>Cut</th><th>Boost</th><th>Cut</th><th>Boost</th><th>Cut</th></tr>
<tr><td><code>EQUALIZER</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td></tr>
<tr><td><code>PEAKING</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td></tr>
<tr><td><code>PEAKING_3DB_FROM_PEAK</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td></tr>
<tr><td><code>PEAKING_ANALOG_MATCHED</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td></tr>
<tr><td><code>BASS_SHELF</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td></tr>
<tr><td><code>TREBLE_SHELF</code></td><td align="right">18.0</td><td align="right">24.0</td><td align="right">18.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">20.9</td><td align="right">0.0</td><td align="right">11.9</td></tr>
<tr><td><code>LOW_SHELF</code><br><code>HIGH_SHELF</code></td><td align="right">18.0</td><td align="right">24.0</td><td align="right">18.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">19.1</td><td align="right">0.0</td><td align="right">17.9</td></tr>
<tr><td><code>LOW_PASS</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">0.2</td><td align="right">24.0</td><td align="right">0.7</td><td align="right">24.0</td></tr>
<tr><td><code>HIGH_PASS</code></td><td align="right">18.0</td><td align="right">24.0</td><td align="right">18.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td></tr>
<tr><td><code>LOW_PASS_CHEBYSHEV</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">1.0</td><td align="right">24.0</td><td align="right">1.7</td><td align="right">24.0</td></tr>
<tr><td><code>HIGH_PASS_CHEBYSHEV</code></td><td align="right">18.1</td><td align="right">24.0</td><td align="right">18.1</td><td align="right">24.0</td><td align="right">0.1</td><td align="right">24.0</td><td align="right">0.1</td><td align="right">24.0</td></tr>
<tr><td><code>NOTCH</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td></tr>
<tr><td><code>NOTCH_RBJ</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td></tr>
<tr><td><code>BAND_PASS</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td></tr>
<tr><td><code>BAND_PASS_RBJ</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td></tr>
<tr><td><code>LOW_PASS_FIRST_ORDER</code><br><code>HIGH_PASS_FIRST_ORDER</code><br><code>ALL_PASS_SECOND_ORDER</code><br><code>ALL_PASS_SECOND_ORDER_RBJ</code><br><code>ALL_PASS_FIRST_ORDER</code></td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td><td align="right">0.0</td><td align="right">24.0</td></tr>
</table>

## Accuracy

The standard is the exact filter formula result: the response of the biquad in double precision, before rounding to
fixed point. The library is judged by how close the response of the fixed point coefficients it writes comes to that
result.

The exports of the manufacturer's tuning software are a second, test reference. Where the exported coefficients and the
library's differ, the response of the library's biquad is within 0.1 dB of the exported biquad's response, or closer to
the exact filter formula result. Using the 61 test biquads exported from the TAS58xx manufacturer's tuning software (the
device test):

- the library's fixed point coefficients are within 1 LSB of the exported coefficients;
- the response of the library's biquads is at most 0.11 dB from the exact filter formula result, and the response of
  the exported biquads is at most 0.28 dB from it.

Coefficient by coefficient, the manufacturer's tuning software rounds each coefficient to nearest, within 0.5 LSB of the
exact value. The library keeps the sums ([Fixed point](#fixed-point)), which moves a coefficient up to 1.3 LSB from the
exact value on those references. Over every TAS58xx filter type at 48 and 96 kHz (20 Hz to 20 kHz, -12 to +12 dB,
Q 0.5 to 10), it moves a coefficient up to 3.1 LSB from the exact value, so that the response comes closer to the exact
filter formula result.

The checks against the exports of the manufacturer's tuning software are as follows:

- TAS5805M and TAS5825M, checked during development: the equalizer, peaking, low and high shelf, bass and treble shelf,
  low and high pass (Butterworth, Bessel at Q 1/sqrt(3), Linkwitz-Riley), 1st order low and high pass, notch, band
  pass, all pass and Chebyshev types (at 0.5 and 1 dB ripple), including an overflowing gain. The fixed point
  coefficients are within 3 LSB of the exported coefficients (the 3 LSB are in the exports that hold Chebyshev
  filters), and the response is within 0.1 dB of the exported biquad's
  or closer to the exact filter formula result. Other sample rates follow the same formulas.
- The TAS57xx formats: checked against biquads exported from the manufacturer's tuning software for the TAS5754M, byte
  for byte.
- The TLV320AIC3xxx profile: 57 filters exported from the manufacturer's tuning software, which rounds toward zero to 16
  bits. The profile's biquads rounded that way give every exported word. The library rounds to nearest, to 24 bits, and
  the response of its fixed point coefficients is within 0.1 dB of the exported biquad's or closer to the exact filter
  formula result.
- A TAS58xx input mixer gain (9.23) is `to_fixed_word(db_to_linear(gain_db), 23)`. At -10, +8 and +18 dB, and for every
  gain from -109 dB up, it equals the value the manufacturer's tuning software outputs. At the lowest setting, -110 dB,
  the value is 0 and differs. Write the value most significant byte first. The channel volume (9.23) is the same,
  -110 dB included: +10, +8, -18 and -110 dB match exactly.
- The TAS58xx Linkwitz-Riley 2 low and high pass are `FILTER_TYPE_LINKWITZ_RILEY_LOW_PASS_2` and
  `FILTER_TYPE_LINKWITZ_RILEY_HIGH_PASS_2` (the 2nd order low and high pass at Q 0.5), with the gain as the pass band
  level (100 Hz to 10 kHz, -6 to +6 dB). The fixed point coefficients are within 1 LSB, and the response is within
  0.1 dB of the exported biquad's or closer to the exact filter formula result.
- The TAS58xx "Equalizer (Bandwidth)" is `FILTER_TYPE_EQUALIZER_BY_BANDWIDTH` on `TI_TAS58XX_PROFILE`, the Zolzer
  equalizer with Q = f / BW. Seven settings (100 Hz to 16 kHz, -10 to +12 dB) match the output of the manufacturer's
  tuning software for the TAS5805M in the same way.
