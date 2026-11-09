# Filters and transforms

The following describes how each filter type, transform and conversion in the library is calculated: the formula, its
published source, the convention chosen and why, and some implementation notes. The short comments in the code point
here. The functions themselves, their inputs and results, are in [API.md](API.md).

The library is written from published formulas. Each convention was established by testing published formulas, and
the common variations of them, against reference coefficients from manufacturer's tuning software; for each
filter type exactly one combination reproduced every coefficient.

Calculation optimizations speed up the double precision arithmetic where the gain is significant and the effect on
memory use is small.

## Contents

- [Conventions](#conventions), [how a DAC's filters are chosen](#how-a-dacs-filters-are-chosen)
- Filter types: [equalizer](#equalizer), [peaking](#peaking), [low and high shelf](#low-and-high-shelf),
  [low and high pass](#low-and-high-pass), [notch, band pass and phase shift](#notch-band-pass-and-phase-shift),
  [RBJ notch, all pass and band pass](#rbj-notch-all-pass-and-band-pass),
  [peaking measured 3 dB from the peak](#peaking-measured-3-db-from-the-peak),
  [Chebyshev low and high pass](#chebyshev-low-and-high-pass), [bass and treble shelf](#bass-and-treble-shelf),
  [1st order filters](#1st-order-filters), [impossible inputs](#impossible-inputs)
- Transforms and helpers: [Linkwitz transform](#linkwitz-transform), [gain and delay](#gain-and-delay),
  [Q from octaves](#q-from-octaves)
- Response: [magnitude](#magnitude), [peak search](#peak-search)
- Implementation: [sine and cosine](#sine-and-cosine), [fixed point](#fixed-point), [formats](#formats),
  [build options](#build-options)
- [Ranges](#ranges), [accuracy](#accuracy)

## Conventions

Every filter is returned in the textbook form, normalised so a0 = 1:

    H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2)

w0 = 2 pi f0 / Fs is the frequency in radians per sample. Double precision is used throughout: a 5.27 coefficient has
27 fraction bits, more than a float's 24 bit mantissa. A DSP's own storage (signs, scaling, order, number format) is
applied afterwards by `to_fixed_biquad()` or `pack_biquad()`; code that holds a1 and a2 is negated with
`ASign::NEGATED`.

The labels O1 to O4 (speed) and S1 to S8 (flash size) mark the optimizations for microcontrollers without double
precision hardware. Each gives exactly the same fixed point coefficients as the plain formula.

Summary of the filter types:

| DacFilter type | Published source | Convention chosen |
|---|---|---|
| `EQUALIZER` | U. Zolzer (ed.), *DAFX: Digital Audio Effects*, section 2.3.2 "Peak Filters" | bandwidth term t = pi fb / Fs, not prewarped; fb = f0 / Q; a cut uses V0 in the all pass coefficient |
| `PEAKING` | R. Bristow-Johnson, *Cookbook formulae for audio EQ biquad filter coefficients* (the "RBJ cookbook"), peakingEQ | as published |
| `LOW_SHELF`, `HIGH_SHELF` | RBJ cookbook, lowShelf / highShelf, Q form | as published |
| `LOW_PASS`, `HIGH_PASS` | RBJ cookbook, LPF / HPF | the gain multiplies b0, b1, b2; Q = 1/sqrt(2) is Butterworth, Q = 0.5 Linkwitz-Riley |
| `NOTCH`, `BAND_PASS` | S. K. Mitra, *Digital Signal Processing: A Computer-Based Approach*, 2nd edition, section 4.5 | bandwidth = f0 / Q; the band pass centred between its band edges |
| `PHASE_SHIFT` | Mitra, sections 4.5 and 4.6: the all pass the notch is built from | bandwidth = f0 / Q; -180 degrees at f0 |
| `NOTCH_RBJ`, `PHASE_SHIFT_RBJ`, `BAND_PASS_RBJ` | RBJ cookbook notch, APF, BPF (0 dB peak) | Q as RBJ defines it; the band pass not centred |
| `PEAKING_3DB_FROM_PEAK` | S. J. Orfanidis, *Introduction to Signal Processing*, 1996, section 11.4, eq. (11.4.6) | bandwidth f0 / Q measured 3 dB back from the peak |
| `LOW_PASS_CHEBYSHEV`, `HIGH_PASS_CHEBYSHEV` | S. J. Orfanidis, *Introduction to Signal Processing*, 1996, section 11.6.6 "Chebyshev DacFilter Design": the type I analog prototype at order 2, bilinear transform | the frequency is the ripple band edge; ripple > 0 puts the ripple peaks at 0 dB |
| `BASS_SHELF`, `TREBLE_SHELF` | RBJ cookbook analog shelf at Q = 1/sqrt(2), bilinear frequency mapping | the frequency is the half gain point up to +-6 dB, the point 3 dB short of the full gain beyond |
| `LOW_PASS_FIRST_ORDER`, `HIGH_PASS_FIRST_ORDER` | Mitra, section 4.5 | the frequency is the -3 dB point |
| `ALL_PASS_FIRST_ORDER` | Mitra, section 4.5: the low pass minus the high pass of the same pair | -90 degrees at the frequency |

Examples of alternatives searched before these were chosen: RBJ or Zolzer peak filters, with or without prewarping the
bandwidth and with a symmetric or V0 based cut; shelves with Q or slope S; low and high pass with or without prewarping;
notch and band pass after Mitra or the RBJ cookbook, with or without prewarping and band pass centring; Chebyshev
frequency at the ripple edge or -3 dB, with the ripple peaks or the pass band start at 0 dB.

## How a DAC's filters are chosen

A caller asks for a `DacFilter` (an equalizer by Q, a Butterworth high pass, a bass shelf) and a DAC profile decides how
that DAC calculates it ([API.md](API.md#dacprofile)). Every profile covers every filter, and each filter is calculated
from the strongest evidence:

1. Reference coefficients from the manufacturer's tuning software, reproduced exactly.
2. Where there are none, a named reference implementation for that DAC (an existing open source driver).
3. Where there is neither, the `STANDARD` profile below.

The source of each filter is recorded with the DAC ([ADDING_A_DAC.md](ADDING_A_DAC.md)). When stronger evidence
arrives for a filter, the library is updated to follow the stronger evidence.

### The STANDARD profile

`STANDARD` is the default profile and every DAC's fallback: the industry conventions of the RBJ cookbook, as the Web
Audio API specification, Room EQ Wizard, Equalizer APO, miniDSP and CamillaDSP use them. Where the industry has no
single convention, the most common one is used:

| DacFilter | `STANDARD` |
|---|---|
| Equalizer by Q, peaking EQ | RBJ peakingEQ: Q at the half gain (dB) points, a boost and an equal cut cancel |
| Equalizer by bandwidth in Hz | RBJ peakingEQ with Q = f / BW, the bandwidth between the half gain points |
| Low and high shelf | RBJ shelf with Q; the frequency is the midpoint, where the gain is half the set value in dB |
| Bass and treble shelf | RBJ shelf at S = 1 (Q = 1/sqrt(2) at any gain), frequency at the midpoint, no 6 dB rule |
| Butterworth, Linkwitz-Riley | Q = 1/sqrt(2) and 0.5 respectively |
| Bessel | Q = 1/sqrt(3) with the frequency at the pole frequency, so low and high pass are phase matched |
| Notch, band pass, 2nd order phase shift | RBJ notch, band pass (0 dB peak) and all pass, Q from the -3 dB points |
| Chebyshev, 1st order filters | as the formula level: the frequency at the ripple band edge, and at -3 dB or -90 degrees |

A bandwidth in octaves converts to Hz with `bandwidth_hz_from_octaves()`, the analog relation most hardware
equalizers use; `q_from_octaves()` gives the cookbook's digital relation.

## Equalizer

A second order peak filter built from an all pass section, from Zolzer, *DAFX*, section 2.3.2 "Peak Filters" (the same
section number in the 2002 and 2011 editions):

    H(z) = 1 + (V0 - 1) / 2 * (1 - A(z))
    A(z) = (-a + d (1 - a) z^-1 + z^-2) / (1 + d (1 - a) z^-1 - a z^-2)
    d = -cos(w0),  V0 = 10^(gain / 20)
    boost: a = (t - 1) / (t + 1),  cut: a = (t - V0) / (t + V0)

Zolzer has t = tan(pi fb / Fs) with the bandwidth fb = f0 / Q. Comparing against the manufacturer's tuning software
output gives a match for use of t = pi fb / Fs, the small-angle form without the tan. The library follows this
convention so its coefficients reproduce exactly. The published, prewarped form is the same filter with a different Q,
so a caller holding a bandwidth converts it to a Q first: `q_from_prewarped_bandwidth()` gives Q = pi f0 / (Fs tan(pi fb
/ Fs)), so that t = tan(pi fb / Fs). For example the TAS57xx profile uses this for its equalizer by bandwidth, which
matches the manufacturer's tuning software for TAS5754M exactly.

## Peaking

The RBJ cookbook peakingEQ, as published:

    b0 = (1 + alpha A) / a0,  b1 = a1 = -2 cos(w0) / a0,  b2 = (1 - alpha A) / a0,  a2 = (1 - alpha / A) / a0
    a0 = 1 + alpha / A,  alpha = sin(w0) / (2 Q),  A = 10^(gain / 40)

As an optimization, 1 / a0 is calculated once and multiplied. At 0 dB the numerator equals the denominator: the response
is flat, though the coefficients are not 1, 0, 0, 0, 0.

## Low and high shelf

The RBJ cookbook lowShelf and highShelf in the Q form. The high shelf is the low shelf with cos(w0) and the signs of b1
and a1 negated, so one function gives both filters. With s = 2 sqrt(A) alpha, x = (A + 1) + (A - 1) cos(w0),
y = (A + 1) - (A - 1) cos(w0):

    low shelf: b0 = A (y + s) / a0,  b1 = 2 A ((A - 1) - (A + 1) cos(w0)) / a0,  b2 = A (y - s) / a0
               a0 = x + s,  a1 = -2 ((A - 1) + (A + 1) cos(w0)) / a0,  a2 = (x - s) / a0

sqrt(A) = 10^(gain / 80) is calculated with one exp and squared for A, which avoids a sqrt (optimization O2); the bass
and treble shelf reuse that optimization.

## Low and high pass

The RBJ cookbook LPF and HPF, with the gain applied to the numerator:

    b0 = b2 = (1 -/+ cos(w0)) / 2 / a0,  b1 = +/-2 b0,  a0 = 1 + alpha,  a1 = -2 cos(w0) / a0,  a2 = (1 - alpha) / a0

Q = 1/sqrt(2) is the 2nd order Butterworth and Q 0.5 is the 2nd order Linkwitz-Riley; two Butterworth sections in
series give the 4th order Linkwitz-Riley. Bessel is Q 1/sqrt(3) based on manufacturer's tuning software coefficients
for TAS58xx, and 0.58 in the TAS57xx.

## Notch, band pass and phase shift

From Mitra, section 4.5 "Simple Digital Filters":

    band pass: (1 - k) / 2 * (1 - z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
    notch:     (1 + k) / 2 * (1 - 2 b z^-1 + z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
    k = (1 - t) / (1 + t),  t = tan(pi BW / Fs),  bandwidth BW = f0 / Q

The notch uses b = cos(w0). The band pass places w0 midway between the band edges w1, w2 = w0 -+ pi BW / Fs, as the
manufacturer's tool coefficients indicate, with b = cos((w2 + w1) / 2) / cos((w2 - w1) / 2) = cos(w0) / cos(pi BW /
Fs), the lowpass to bandpass relation of A. G. Constantinides, "Spectral transformations for digital filters", Proc.
IEE, vol. 117, 1970, pp. 1585-1590. 1 / cos(x) = sqrt(1 + tan(x)^2) reuses t instead of calculating a cos.

The phase shift is the 2nd order all pass the notch is built from (Mitra section 4.6, "Allpass Transfer Function"):
notch = (1 + A(z)) / 2, so

    A(z) = (k - b (1 + k) z^-1 + z^-2) / (1 - b (1 + k) z^-1 + k z^-2),  b = cos(w0)

Its phase is -180 degrees at f0, and the bandwidth sets how fast the phase turns. Since (1 + k) / 2 = 1 / (1 + t) and
(1 - k) / 2 = t / (1 + t), one divide gives every coefficient of all three (O3).

The half bandwidth w0 / (2 Q) comes from sin and cos as tan = sin / cos (optimization S5). A half bandwidth of pi / 2 or
more (a band wider than everything up to Nyquist) has no tan or a negative one and gives an unstable filter, so it is an
impossible input. The centred band pass also needs both band edges between 0 and Nyquist: otherwise its centring factor
is above 1 and the filter is unstable (always so below Q 0.5).

## RBJ notch, all pass and band pass

The RBJ cookbook notch, APF and BPF (constant 0 dB peak gain) are the same three filters with RBJ's
alpha = sin(w0) / (2 Q) in place of t, and the band pass not centred (b = cos(w0)). With t = alpha, 1 / (1 + t) = 1 / a0
and k = (1 - alpha) / a0.

## Peaking measured 3 dB from the peak

A peaking filter whose Q is measured 3 dB back from the peak, as the manufacturer's tuning software coefficients for
TAS57xx indicates. Derived from Orfanidis, *Introduction to Signal Processing*, Prentice Hall 1996, section 11.4
"Parametric Equalizer Filters", with reference gain G0 = 1, peak gain G and bandwidth Dw = w0 / Q measured at the
level GB:

    H(z) = ((1 + G beta) - 2 cos(w0) z^-1 + (1 - G beta) z^-2) / ((1 + beta) - 2 cos(w0) z^-1 + (1 - beta) z^-2)
    beta = tan(Dw / 2) sqrt((GB^2 - 1) / (G^2 - GB^2))                                        (eq. 11.4.6)

GB is 3 dB back from the peak (G x 10^(-+3 / 20)) when the gain is more than 3 dB, else the arithmetic mean
GB^2 = (1 + G^2) / 2 (Orfanidis problem 11.4), as a tool that measures Q this way must when the peak is under 3 dB. At
0 dB the square root is 0 / 0 and the filter is flat whatever beta is; 1 is used, so b = a.

## Chebyshev low and high pass

2nd order Chebyshev type I, from Orfanidis, *Introduction to Signal Processing*, Prentice Hall 1996, section 11.6.6
"Chebyshev DacFilter Design": the analog prototype's poles at order 2, then the bilinear transform. With ripple r dB,
u = 10^(|r| / 20), epsilon = sqrt(u^2 - 1) and a = asinh(1 / epsilon) / 2, the poles are
-sinh(a) sin(pi / 4) +- j cosh(a) cos(pi / 4), so their product is cosh(2 a) / 2 = u / (2 epsilon) and their sum
sqrt(2) sinh(a) = sqrt(2 b - 1). With s in units of the ripple band edge:

    H(s) = c / (s^2 + p s + b)
    b = u / (2 epsilon) (pole product),  p = sqrt(2 b - 1) (pole sum)
    c = b / u for r > 0 (DC gain 1 / u, ripple peaks at 0 dB, as Orfanidis), else c = b (0 dB at DC, peaks at +|r|)

The high pass is the low pass with s replaced by 1 / s. The bilinear transform with T = tan(pi f / Fs) maps the band
edge to f:

    low pass:  D = 1 + p T + b T^2,  b0 = c T^2 / D,  a1 = (2 b T^2 - 2) / D,  a2 = (1 - p T + b T^2) / D
    high pass: D = b + p T + T^2,    b0 = c / D,      a1 = (2 T^2 - 2 b) / D,  a2 = (b - p T + T^2) / D

b1 = +/-2 b0 and b2 = b0; the gain scales b0, b1, b2. T = tan(w0 / 2) is given as sin(w0) / (1 + cos(w0)) (S5). The
frequency is the ripple band edge, not the -3 dB point. Ripple 0 gives the flat biquad.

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

A DAC profile's `ShelfRule` says when step 2 applies (the formula level, `FilterFormula::BASS_SHELF` and `TREBLE_SHELF`,
is `BEYOND_6DB`):

| `ShelfRule` | f names the half gain point | f names the point 3 dB short of the full gain |
|---|---|---|
| `HALF_GAIN` (`STANDARD`) | at every gain | never |
| `BEYOND_6DB` (TAS58xx) | up to +-6 dB | beyond +-6 dB |
| `FROM_6DB` (TAS57xx) | below +-6 dB | from +-6 dB |

r exists only when V > sqrt(2) (|gain| above 3.01 dB), so a rule can switch to step 2 no lower than that.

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

## Impossible inputs

`design_formula_biquad()` returns the flat biquad, never a broken filter, when: a) the sample rate is not a finite
positive number; b) the frequency is not above 0 and below Nyquist; c) the gain or ripple is not a finite number; d) for
the types with a Q, the Q is not a finite positive number; e) for the notch, band pass, phase shift and 3 dB peaking,
the half bandwidth is 90 degrees or more; f) for the centred band pass, the band reaches below 0 Hz or above Nyquist.
Whether a value is finite is tested with x - x == 0 (infinity and NaN give NaN), which on the ESP32 is smaller than
`std::isfinite`.

## Linkwitz transform

From S. Linkwitz (linkwitzlab.com): the analog section that moves a sealed box's low frequency response from its
resonance f0, Q q0 to a target fp, Q qp:

    H(s) = (s^2 + (w0 / q0) s + w0^2) / (s^2 + (wp / qp) s + wp^2),  w0 = 2 pi f0,  wp = 2 pi fp

by the bilinear transform s = k (1 - z^-1) / (1 + z^-1), k = wc / tan(wc / (2 Fs)), prewarped at fc = (f0 + fp) / 2, the
point the miniDSP and CamillaDSP implementations use too. Written in x = w / k = (f / fc) tan(pi fc / Fs), each side of
the section is x^2 + x / q + 1, 2 (x^2 - 1), x^2 - x / q + 1 before division by a0, so one function gives the numerator
and the denominator. The low frequency gain is (f0 / fp)^2 and high frequencies are unchanged. At the frequencies it is
used at (below a few hundred Hz) the choice of fc moves the result far less than the rounding to 5.27, and the digital
response is within 0.0001 dB of the analog one. Matched-z alternatives (for example Gunness and Chauhan, 2007) improve
the response near Nyquist, where a Linkwitz transform is not used.

## Gain and delay

`gain_biquad()` returns a biquad that only scales: b0 = 10^(gain / 20), negated for polarity, the rest 0.

`all_pass_frequency_for_delay()` returns 1 / (pi T), the frequency at which `ALL_PASS_FIRST_ORDER` delays low
frequencies by about T: the analog 1st order all pass (w - s) / (w + s) has a group delay of 2 / w at DC. The digital
all pass's delay at DC is 1 / (Fs tan(pi f / Fs)), within 1 % of T for delays of 6 samples or more (at 96 kHz, 63 us or
about 21 mm of sound) and shorter for shorter delays, as the frequency nears Nyquist. An all pass is not a true delay:
its delay falls off above about that frequency.

## Q from octaves

The RBJ cookbook's relation between a bandwidth BW in octaves and Q:

    1 / Q = 2 sinh(ln(2) / 2 x BW x w0 / sin(w0))

As an optimization, sinh is derived from exp.

## Magnitude

The gain at w = 2 pi f / Fs uses the RBJ cookbook's form in phi = sin^2(w / 2), which keeps its precision at low
frequencies where the cos(w) form cancels:

    |N|^2 = (b0 + b1 + b2)^2 - 4 (b0 b1 + 4 b0 b2 + b1 b2) phi + 16 b0 b2 phi^2

and the same for the denominator with (1, a1, a2); one function gives both sides. Each biquad's |H|^2 is kept at or
above 1e-20 (-200 dB), as rounding can take the value at a zero of the response slightly below 0. A chain multiplies the
biquads' |H|^2 and takes one logarithm: 10 log10(x) is worked out as (10 / ln 10) ln(x), so only `log` is linked, not
also `log10`. The tests check it against the transfer function evaluated directly (within 1e-6 dB per dB of level).

## Peak search

`chain_peak_db()` sweeps the chain steps_per_octave to an octave apart, multiplying the frequency by a step ratio from
one exp. A sharp peak (high Q, or near Nyquist, where the bilinear transform narrows it) can lie between two steps: a
plain sweep at 24 steps per octave reads a Q 10, +15 dB peak near 18.5 kHz at 48 kHz up to 7.9 dB low (2 dB at 96
steps). So at every local maximum of the sweep (a step at least as high as both neighbours, or the last step when it is
the higher), the search goes back to the step before it and scans again with steps half as wide, 6 levels deep (64 times
finer). Every second point of a level is a point of the level before (the point before its peak, the peak, the point
after), so its value is taken from there: a level after the first costs one or two evaluations. Single peaks are found
within about 0.01 dB. A peak narrower than a step that also makes no local maximum of the
sweep could still be missed (Q 100 near 27 Hz at 96 kHz: 1.3 dB low).

For a chain of up to 16 biquads that are not flat the sweep is in single precision (the ESP32 has a single precision
FPU, and does double precision in software, about 100 times slower), and only the rescans are in double. A sweep point
counts as a peak if it rises by 1e-5 over the one before it (single precision noise on a flat top is not a peak), is not
lower than the one after it, and is within 20 dB of the highest sweep point; the highest sweep point is always
rescanned. The peaks wait for their rescan until the sweep is done (up to 4; one more is rescanned at once), so the 20
dB count from the highest point of the whole sweep. The result comes from the rescans in double precision, so it differs
from a double precision sweep only where the sweep picks another point near a flat top: by under 2e-8 dB on the test
chains (driver chains and sharp bands up to Q 50). Two sharp bands side by side (Q above 50) can be rescanned to
different tops by the two precisions, 0.08 dB apart in the worst chain found. A biquad with b0 = 1, b1 = a1 and b2 = a2
has the same numerator and denominator, its gain is exactly 1 at every frequency, and it is left out of the search
without changing a bit of the result (a DAC has more biquads than a setting uses). A longer chain is swept in double
precision. On the ESP32 a driver chain of 15 biquads takes about 4.3 ms (including designing its biquads) against 36 ms
for the double precision sweep.

## Sine and cosine

The library's angles are all between 0 and pi (w0 below Nyquist, half bandwidths below pi / 2). The maths library's sin
and cos handle any argument, and most of their flash (on the ESP32 about 3.4 KB of 5.7 KB) is the reduction of large
arguments (`__kernel_rem_pio2`, floor, scalbn), which this range never needs. `src/trig.h` is fdlibm's sin and cos
(k_sin.c, k_cos.c, e_rem_pio2.c, s_sin.c, s_cos.c, Sun Microsystems 1993, used under its notice) with only the reduction
paths for positive arguments up to pi: the same polynomial kernels, constants and operations as the newlib the ESP32
uses, so on the ESP32 the results are those of `std::sin` and `std::cos` bit for bit. One call gives both and shares the
reduction; with want_sin false only cos is given and the kernel it does not need is left out (optimizations S6, S8).
`design_formula_biquad()` calculates w0, cos(w0) and sin(w0) once for every type (S4); tan is made from sin and cos
(S5).

## Fixed point

`Scale::POWER_OF_TWO` multiplies by 2^fraction_bits, the exact fixed point value. `Scale::FULL_SCALE` multiplies by
(2^31 - 1) / 2^(31 - fraction_bits) instead (0x7FFFFFFF / 16 for 5.27), slightly smaller, so that full scale maps
exactly onto INT32_MAX; this is the scaling of the TAS58xx tool. Both round to nearest, half away from zero. Against
reference coefficients the exact 2^27 scale was 1 LSB out in about 8 % of them (those near a rounding boundary) and the
scale (2^31 - 1) / 16 in none; rounding to nearest matched where truncating toward zero did not.

Rounding: the conversion to an integer truncates toward zero, and x minus its integer part is exact in double, so
comparing the fraction with 0.5 is exact. The conversion uses only arithmetic, which the ESP32 has in ROM; ldexp, round
and fmax would add about 680 bytes of flash (optimizations S1 to S3). Every step is exact, so the results are bit for
bit those of ldexp, round and fmax.

Overflow (`Overflow::SCALE_NUMERATOR`, the default): when b0, b1 or b2 would not fit (for example a high pass with a
large boost has b1 = -2 b0 beyond -16 in 5.27), all three are scaled down together so the largest fits: the response
keeps its shape at a lower level, as the reference tool does, and the factor is reported. Clipping one coefficient would
change the shape. a1 or a2 not fitting, and any coefficient with `Overflow::STRICT`, fails. More than 31 fraction bits
is not a 32 bit format and fails.

Stability: a filter whose rounded a1 and a2 would be unstable fails, so an unstable filter never reaches a DSP. At very
low frequencies relative to the sample rate the poles sit so close to z = 1 that rounding a1 and a2 can put them on or
outside the unit circle. The test is the stability triangle |a2| < 1 and |a1| < 1 + a2, made on the rounded words in
the standard form's signs and compared without dividing: the words are whole numbers, and once |a2 x unit| < unit the
sum unit + a2 x unit needs no more bits than unit has, so every step is exact.

## Formats

`pack_biquad()` applies a format's `multiply_by` (each coefficient's sign and scaling), its write order, the fixed point
conversion above, padding and byte order. The library's formats:

- `TI_TAS58XX_EQ`: TAS5805M datasheet (SLASEH5D) section 7.5.2.5 and TAS5825M datasheet (SLASEH7H) section 9.5.2.5:
  the biquad coefficients are in book 0xAA, the five of a biquad written in order; 5.27, b0 b1 b2 a1 a2 with a1 and a2
  negated, 4 bytes, most significant byte first, as TI's process-flow application notes for the TAS5805M (SLOA263A)
  and the TAS5825M. The scaling was derived by examining the coefficients exported from the manufacturer's tuning
  software: they are rounded with 1.0 = (2^31 - 1) / 16.
- `TI_TAS57XX_EQ` and `TI_TAS57XX_BASS_ENHANCER`: TAS5754M datasheet (SLAS987), coefficient RAM of the miniDSP; TI
  document SLAU577A (TAS5754M process flows): 1.23 in the top 3 bytes of a 4 byte word, most significant byte first.
  The EQ blocks store b0, b1 / 2, b2, -a1 / 2, -a2; the bass enhancer's sections -a1 / 2, -a2, b0 / 2, b1 / 4, b2 / 2
  (the DSP doubles the stored values). The same packing was observed in airplay-esp32's
  `components/dac_tas57xx/tas57xx_cram.c`.

NOTE: The coefficient names are `COEFF_B0` to `COEFF_A2` because `B0` is a macro in ESP-IDF's `sys/termios.h` and
Arduino's `binary.h`; `Endian::BIG` is not `BIG_ENDIAN` for the same reason. Adding a DAC:
[ADDING_A_DAC.md](ADDING_A_DAC.md).

## Build options

Every filter type is built by default. A build that uses only some defines `MICRO_DSP_SELECTED_FORMULAS` and one
`MICRO_DSP_WITH_<NAME>` per type it keeps (the `FilterFormula` name, for example `MICRO_DSP_WITH_EQUALIZER`); every
other type is left out of the code and gives the flat biquad. `src/selected_types.h` turns these into
`MICRO_DSP_HAS_<NAME>` for each built type and for each group of types that share code; they are defined or not, with no
value. From ESPHome's code generation they are build flags (`cg.add_build_flag()`), as the library takes its options
from the compiler's flags:

    cg.add_build_flag("-DMICRO_DSP_SELECTED_FORMULAS")
    cg.add_build_flag("-DMICRO_DSP_WITH_EQUALIZER")

## Ranges

Every type is stable and has its defining property within 0.001 dB (a peaking filter's level at f0 equals its gain, a
shelf's two plateaus, a notch 0 at f0, the all passes flat, and so on) for sample rates 32 to 192 kHz, frequencies from
5 Hz to the lower of 20 kHz and 0.49 of the sample rate, gains -24 to +24 dB, Q 0.1 to 20 and Chebyshev ripples 0.1 to
3 dB.

### Low frequency limit from rounding

A DSP stores the coefficients in its own fixed point format, and rounding to it limits how low a filter can go. The
table below gives, for each type, the lowest frequency at which the filter still matches its design within 0.1 dB
once rounded. Above that frequency every setting stays within 0.1 dB up to the top of the test (the
lower of 20 kHz and 0.49 of the sample rate); there is no limit at the top.

What sets these frequencies:

- **The DSP's format, not the formulas.** At a low frequency relative to the sample rate, a filter's poles sit very
  close to z = 1, and the smallest step of a1 and a2 (2^-27 in 5.27, 2^-23 in 1.23, 16 times coarser) is no longer
  small beside that distance: rounding moves the filter's frequency, Q or gain a little. Any program that writes these
  coefficients to the same DSP rounds the same way; the TAS58xx tool's own coefficients are the library's byte for
  byte. Below the lowest frequency the filter still works and is still written: it differs from its design by more
  than 0.1 dB, growing as the frequency falls. A filter is refused when rounding would make it unstable.
- **The ratio to the sample rate.** What counts is f / Fs: 31 Hz at 96 kHz is as hard as 15.5 Hz at 48 kHz. The
  TAS58xx is assumed to be running its DSP at 96 kHz, which doubles every frequency against a 48 kHz DSP of the same
  format, and the TAS57xx at the input rate.
- **The settings.** The "All Settings" columns are set by the settings at the ends of the ranges: Q 20 for the peaking
  types, the shelves and the band filters (the narrowest filters, whose poles are closest to the unit circle), Q 0.1
  to 0.3 for the low pass, and mostly a gain of +-18 to +-24 dB. For example the equalizer at 96 kHz is 31 Hz in
  the "All Settings" column (set by Q 20 at -24 dB) and 15 Hz in the "Typical Settings" column.
- **The 5.27 high pass.** 5.27 stores b1 = -2 b0 rounded on its own, so b0 + b1 + b2 is no longer exactly 0 and a little
  DC leaks through. The difference is in the stop band, where the response is already 30 to 40 dB down (the test
  counts every frequency within 40 dB of the filter's peak), not in the pass band. 1.23 stores b1 / 2, which keeps
  the sum at 0. With typical settings at 96 kHz every 5.27 type is within 0.1 dB above 223 Hz, set by the high pass;
  without the high pass, above 72 Hz.
- **Notches.** Near the dip the response is so steep that the small shift of the notch frequency from rounding reads
  as a large difference in dB.
- **The test grid.** The frequencies are 60 steps from 5 Hz to the top, each about 15 % above the last, so each
  frequency in the tables is a step of that grid: the true one lies between it and the step below. 5 Hz means every
  step passed.

### Lowest Frequency Limits

#### Typical settings: gains -12 to +12 dB and Q 0.5 to 5

#### All settings: gains -24 to +24 dB and Q 0.1 to 20

<table>
<tr><th rowspan="3">Type</th><th colspan="6" align="center" style="text-align:center">Lowest frequency (Hz) within 0.1 dB</th></tr>
<tr><th colspan="2" align="center" style="text-align:center">5.27 at 96 kHz</th><th colspan="2" align="center" style="text-align:center">1.23 at 44.1 kHz</th><th colspan="2" align="center" style="text-align:center">1.23 at 48 kHz</th></tr>
<tr><th>Typical Settings</th><th>All Settings</th><th>Typical Settings</th><th>All Settings</th><th>Typical Settings</th><th>All Settings</th></tr>
<tr><td><code>EQUALIZER</code></td><td align="right">15</td><td align="right">31</td><td align="right">36</td><td align="right">72</td><td align="right">41</td><td align="right">83</td></tr>
<tr><td><code>PEAKING_3DB_FROM_PEAK</code></td><td align="right">18</td><td align="right">31</td><td align="right">41</td><td align="right">72</td><td align="right">36</td><td align="right">83</td></tr>
<tr><td><code>PEAKING</code></td><td align="right">18</td><td align="right">55</td><td align="right">41</td><td align="right">110</td><td align="right">63</td><td align="right">110</td></tr>
<tr><td><code>LOW_SHELF</code><br><code>HIGH_SHELF</code></td><td align="right">23</td><td align="right">47</td><td align="right">55</td><td align="right">96</td><td align="right">47</td><td align="right">110</td></tr>
<tr><td><code>BASS_SHELF</code></td><td align="right">5</td><td align="right">5</td><td align="right">31</td><td align="right">31</td><td align="right">27</td><td align="right">27</td></tr>
<tr><td><code>TREBLE_SHELF</code></td><td align="right">10</td><td align="right">41</td><td align="right">36</td><td align="right">72</td><td align="right">41</td><td align="right">83</td></tr>
<tr><td><code>LOW_PASS</code></td><td align="right">20</td><td align="right">41</td><td align="right">55</td><td align="right">110</td><td align="right">63</td><td align="right">127</td></tr>
<tr><td><code>HIGH_PASS</code></td><td align="right">223</td><td align="right">449</td><td align="right">36</td><td align="right">47</td><td align="right">36</td><td align="right">55</td></tr>
<tr><td><code>LOW_PASS_CHEBYSHEV</code></td><td align="right">18</td><td align="right">18</td><td align="right">31</td><td align="right">31</td><td align="right">55</td><td align="right">55</td></tr>
<tr><td><code>HIGH_PASS_CHEBYSHEV</code></td><td align="right">193</td><td align="right">193</td><td align="right">20</td><td align="right">20</td><td align="right">23</td><td align="right">23</td></tr>
<tr><td><code>NOTCH</code></td><td align="right">72</td><td align="right">146</td><td align="right">110</td><td align="right">146</td><td align="right">127</td><td align="right">193</td></tr>
<tr><td><code>NOTCH_RBJ</code></td><td align="right">72</td><td align="right">146</td><td align="right">127</td><td align="right">295</td><td align="right">193</td><td align="right">193</td></tr>
<tr><td><code>BAND_PASS</code></td><td align="right">9</td><td align="right">23</td><td align="right">36</td><td align="right">63</td><td align="right">36</td><td align="right">83</td></tr>
<tr><td><code>BAND_PASS_RBJ</code></td><td align="right">15</td><td align="right">31</td><td align="right">36</td><td align="right">47</td><td align="right">36</td><td align="right">55</td></tr>
<tr><td><code>LOW_PASS_FIRST_ORDER</code><br><code>HIGH_PASS_FIRST_ORDER</code><br><code>PHASE_SHIFT</code><br><code>PHASE_SHIFT_RBJ</code><br><code>ALL_PASS_FIRST_ORDER</code></td><td align="right">5</td><td align="right">5</td><td align="right">5</td><td align="right">5</td><td align="right">5</td><td align="right">5</td></tr>
</table>

Chebyshev ripple range is 0.1 to 3 dB for both Typical and All settings.

The bass and treble shelf types are set by gain alone and the Chebyshev types by ripple alone, so their typical
settings differ from all settings only in gain, or are the same.

## Accuracy

- Checked during development against reference coefficients from the manufacturer's tuning software for TAS5805M and
  TAS5825M: the equalizer, peaking, low and high shelf, bass and treble shelf, low and high pass (Butterworth, Bessel at
  Q 1/sqrt(3), Linkwitz-Riley), 1st order low and high pass, notch, band pass, phase shift and Chebyshev types (at 0.5
  and 1 dB ripple), including an overflowing gain, byte for byte as stored on the DAC. Other sample rates follow the
  same formulas.
- The TAS57xx formats were checked against biquads produced by the manufacturer's tuning software for TAS5754M, byte
  for byte.
- A TAS58xx input mixer gain (9.23) is `to_fixed_value(db_to_linear(gain_db), 23)`: at -10, +8 and +18 dB this equals
  the manufacturer's tuning software word for word, from -109 dB up. Its lowest setting, -110 dB, is off: the word is 0.
  Write the word most significant byte first. The channel volume (9.23) is the same, -110 dB included: +10, +8, -18 and
  -110 dB match word for word.
- The TAS58xx Linkwitz-Riley 2 low and high pass are `LOW_PASS` / `HIGH_PASS` at Q 0.5 with the gain as the pass band
  level (100 Hz to 10 kHz, -6 to +6 dB): byte for byte.
- The TAS58xx "Equalizer (Bandwidth)" is `EQUALIZER` with Q = f / BW: seven settings (100 Hz to 16 kHz, -10 to
  +12 dB) match the manufacturer's tuning software for TAS5805M byte for byte.
