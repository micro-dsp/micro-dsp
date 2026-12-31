# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""The formula and Q each DAC profile uses for each FilterType (docs/ADDING_A_DAC.md), as designs in the published
formulas of recipes.py. DESIGNS[profile][filter](fs, f, gain_db, q, ripple_db) returns the raw coefficients
(b0, b1, b2, a0, a1, a2); q is a bandwidth in Hz for EQUALIZER_BY_BANDWIDTH. The profiles are STANDARD, TI_TAS58XX,
TI_TAS57XX and TI_AIC3XXX (the library's STANDARD_PROFILE, TI_TAS58XX_PROFILE and so on). The names are the FilterType
values without FILTER_TYPE_; PEAKING_EQ_ANALOG_MATCHED is checked with the formulas (test_library_functions.py).

The notch, band pass and all pass take a bandwidth in Hz in the library; here their q is a Q and the bandwidth is
f / Q, as the library's own conversion has it.
"""

from mpmath import mp, mpf

from reference import recipes as r

SQRT1_2 = 1 / mp.sqrt(2)
SQRT1_3 = 1 / mp.sqrt(3)

FILTERS = ("EQUALIZER_BY_Q", "EQUALIZER_BY_BANDWIDTH", "PEAKING_EQ", "BASS_SHELF", "TREBLE_SHELF", "LOW_SHELF",
           "HIGH_SHELF", "BUTTERWORTH_LOW_PASS_1", "BUTTERWORTH_HIGH_PASS_1", "VARIABLE_Q_LOW_PASS_2",
           "VARIABLE_Q_HIGH_PASS_2", "BUTTERWORTH_LOW_PASS_2", "BUTTERWORTH_HIGH_PASS_2", "LINKWITZ_RILEY_LOW_PASS_2",
           "LINKWITZ_RILEY_HIGH_PASS_2", "BESSEL_LOW_PASS_2", "BESSEL_HIGH_PASS_2", "CHEBYSHEV_LOW_PASS_2",
           "CHEBYSHEV_HIGH_PASS_2", "NOTCH", "BAND_PASS", "ALL_PASS_1", "ALL_PASS_2")

# Bass and treble shelf: the RBJ shelf at Q 1/sqrt(2), with f either the midpoint (half the gain in dB) or, under a
# rule, the point 3 dB short of the full gain, reached by moving the design frequency:
#   tan(pi f' / fs) = r tan(pi f / fs) (bass), tan(pi f / fs) / r (treble), r = (V - 2 / V)^(1/4), V = 10^(|g| / 20)
# r exists for V > sqrt(2) (|g| > 3.01 dB). The rules differ only in where they switch to the moved frequency.
SHELF_RULES = {
    "half_gain": lambda g: False,
    "beyond_6db": lambda g: abs(g) > 6,
    "from_6db": lambda g: abs(g) >= 6,
    "from_3db": lambda g: mp.power(10, abs(mpf(g)) / 20) > mp.sqrt(2),
}


def moved_shelf_frequency(fs, f, g, treble):
    v = mp.power(10, abs(mpf(g)) / 20)
    r_ = mp.power(v - 2 / v, mpf(1) / 4)
    t = mp.tan(mp.pi * mpf(f) / fs)
    return mp.atan(t / r_ if treble else t * r_) * fs / mp.pi


def flat(fs, f, g, q, ripple):  # a shelf of 0 dB
    return (mpf(1), mpf(0), mpf(0), mpf(1), mpf(0), mpf(0))


def shelf(treble, rule):
    def design(fs, f, g, q, ripple):
        if g == 0:
            return flat(fs, f, g, q, ripple)
        if SHELF_RULES[rule](g):
            f = moved_shelf_frequency(fs, f, g, treble)
        return (r.rbj_high_shelf if treble else r.rbj_low_shelf)(fs, f, SQRT1_2, g)

    return design


def _pass(high, fixed_q=None):
    def design(fs, f, g, q, ripple):
        return (r.rbj_hpf if high else r.rbj_lpf)(fs, f, fixed_q if fixed_q is not None else q, g)

    return design


def _first_order(high):
    def design(fs, f, g, q, ripple):
        return (r.first_order_hpf if high else r.first_order_lpf)(fs, f, g)

    return design


def _chebyshev(high):
    def design(fs, f, g, q, ripple):
        return (r.chebyshev_high_pass if high else r.chebyshev_low_pass)(fs, f, ripple, g, "peak_0db")

    return design


def _bandwidth(kind):
    """A recipe of a bandwidth in Hz, given the Q: the bandwidth is f / Q."""

    def design(fs, f, g, q, ripple):
        return getattr(r, kind)(fs, f, mpf(f) / mpf(q))

    return design


def all_pass_1(fs, f, g, q, ripple):
    return r.first_order_allpass(fs, f)


def _rbj_peaking(fs, f, g, q, ripple):
    return r.rbj_peaking(fs, f, q, g)


def _rbj_low_shelf(fs, f, g, q, ripple):
    return r.rbj_low_shelf(fs, f, q, g)


def _rbj_high_shelf(fs, f, g, q, ripple):
    return r.rbj_high_shelf(fs, f, q, g)


COMMON = {  # the same in every profile
    "PEAKING_EQ": _rbj_peaking,
    "LOW_SHELF": _rbj_low_shelf,
    "HIGH_SHELF": _rbj_high_shelf,
    "VARIABLE_Q_LOW_PASS_2": _pass(False),
    "VARIABLE_Q_HIGH_PASS_2": _pass(True),
    "BUTTERWORTH_LOW_PASS_1": _first_order(False),
    "BUTTERWORTH_HIGH_PASS_1": _first_order(True),
    "LINKWITZ_RILEY_LOW_PASS_2": _pass(False, mpf("0.5")),
    "LINKWITZ_RILEY_HIGH_PASS_2": _pass(True, mpf("0.5")),
    "CHEBYSHEV_LOW_PASS_2": _chebyshev(False),
    "CHEBYSHEV_HIGH_PASS_2": _chebyshev(True),
    "ALL_PASS_1": all_pass_1,
}

STANDARD = {
    **COMMON,
    "EQUALIZER_BY_Q": _rbj_peaking,
    "EQUALIZER_BY_BANDWIDTH": lambda fs, f, g, bw, ripple: r.rbj_peaking(fs, f, mpf(f) / mpf(bw), g),
    "BASS_SHELF": shelf(False, "half_gain"),
    "TREBLE_SHELF": shelf(True, "half_gain"),
    "BUTTERWORTH_LOW_PASS_2": _pass(False, SQRT1_2),
    "BUTTERWORTH_HIGH_PASS_2": _pass(True, SQRT1_2),
    "BESSEL_LOW_PASS_2": _pass(False, SQRT1_3),
    "BESSEL_HIGH_PASS_2": _pass(True, SQRT1_3),
    "NOTCH": lambda fs, f, g, q, ripple: r.rbj_notch(fs, f, q),
    "BAND_PASS": lambda fs, f, g, q, ripple: r.rbj_bpf_peak_0db(fs, f, q),
    "ALL_PASS_2": lambda fs, f, g, q, ripple: r.rbj_allpass(fs, f, q),
}

TI_TAS58XX = {
    **COMMON,
    "EQUALIZER_BY_Q": lambda fs, f, g, q, ripple: r.zolzer_peak_no_tan(fs, f, mpf(f) / mpf(q), g),
    "EQUALIZER_BY_BANDWIDTH": lambda fs, f, g, bw, ripple: r.zolzer_peak_no_tan(fs, f, bw, g),
    "BASS_SHELF": shelf(False, "beyond_6db"),
    "TREBLE_SHELF": shelf(True, "beyond_6db"),
    "BUTTERWORTH_LOW_PASS_2": _pass(False, SQRT1_2),
    "BUTTERWORTH_HIGH_PASS_2": _pass(True, SQRT1_2),
    "BESSEL_LOW_PASS_2": _pass(False, SQRT1_3),
    "BESSEL_HIGH_PASS_2": _pass(True, SQRT1_3),
    "NOTCH": _bandwidth("mitra_notch"),
    "BAND_PASS": _bandwidth("mitra_band_pass_centred"),
    "ALL_PASS_2": _bandwidth("mitra_allpass"),
}

TI_TAS57XX = {
    **COMMON,
    "EQUALIZER_BY_Q": lambda fs, f, g, q, ripple: r.orfanidis_peak(fs, f, q, g),
    "EQUALIZER_BY_BANDWIDTH": lambda fs, f, g, bw, ripple: r.zolzer_peak(fs, f, bw, g),
    "BASS_SHELF": shelf(False, "from_6db"),
    "TREBLE_SHELF": shelf(True, "from_6db"),
    "BUTTERWORTH_LOW_PASS_2": _pass(False, mpf("0.707")),
    "BUTTERWORTH_HIGH_PASS_2": _pass(True, mpf("0.707")),
    "BESSEL_LOW_PASS_2": _pass(False, mpf("0.58")),
    "BESSEL_HIGH_PASS_2": _pass(True, mpf("0.58")),
    "NOTCH": _bandwidth("mitra_notch"),
    "BAND_PASS": _bandwidth("mitra_band_pass_centred"),
    "ALL_PASS_2": _bandwidth("mitra_allpass"),
}

# The TAS57xx's formulas and Qs, except the equalizer by Q
TI_AIC3XXX = {**TI_TAS57XX, "EQUALIZER_BY_Q": _rbj_peaking}

DESIGNS = {"STANDARD": STANDARD, "TI_TAS58XX": TI_TAS58XX, "TI_TAS57XX": TI_TAS57XX, "TI_AIC3XXX": TI_AIC3XXX}


def design(profile, filter_name, fs, f, gain_db, q, ripple_db):
    """a0-normalised (b0, b1, b2, a1, a2) of the profile's design, standard sign, 50 digits."""
    raw = DESIGNS[profile][filter_name](fs, f, mpf(gain_db), q, ripple_db)
    return [x / raw[3] for x in raw[:3]] + [x / raw[3] for x in raw[4:]]
