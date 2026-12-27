# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""The rest of the library's functions against the formulas of reference/ (the library's output comes from
library_driver.cpp; test_dac_filters.py has the DAC filters):

- design_formula: every FilterFormula over the grid, against the published recipe its name gives
  (reference/recipes.py); an impossible input is the flat biquad with ok false.
  PEAKING_ANALOG_MATCHED (Orfanidis 1997) has no closed recipe here: it is held to what defines it, 0 dB at DC, the
  set gain at the frequency, and at Nyquist the gain of the analog RBJ peak there
- design_gain_biquad, db_to_linear: 10^(dB / 20), negated when inverted; a gain too large for a double is ok false
- q_from_octaves: the RBJ cookbook's 1 / (2 sinh(ln 2 / 2 N w0 / sin w0)); bandwidth_hz_from_octaves:
  f (2^(N/2) - 2^(-N/2)); both 0 for impossible inputs
- to_fixed_word: value times 1.0's word (2^bits, or (2^31 - 1) / 2^(31 - bits) at full scale), rounded half away
  from zero, saturated to 32 bits
- calculate_gain_db: 20 log10 of the product of |H(e^jw)| (reference/response.py) for chains of 0, 1, 3 and 5
  biquads. The -200 dB floor is not reached here (public/test/ holds its rule)
"""

import math

import pytest
from mpmath import mp, mpf

from reference import library, profiles, recipes as r, response

mp.dps = 50
DATA = library.outputs()
FORMULA_CASES = [k for k in DATA["cases"] if k.get("function") == "design_formula"]
FLAT = [1, 0, 0, 0, 0]
DESIGN_RELATIVE = 1e-12  # the limits of test_dac_filters.py
SUM_FLOOR = 1e-15  # times the larger of 1 and the side's largest coefficient, as test_dac_filters.py
DOUBLE_RELATIVE = 1e-13  # a double precision result against 50 digits
DOUBLE_GAIN = 1e-9  # a double precision design's |H| at a frequency against 50 digits (relative)
# calculate_gain_db against 50 digits, in dB. The library's sin^2 form (docs/FILTERS.md#magnitude) loses digits
# beside a low notch: measured 8.9e-8 dB at 49 Hz next to a 50 Hz notch at 88.2 kHz, below 1e-10 dB everywhere else
GAIN_DB = 1e-6


def _bandwidth(kind):
    return lambda fs, f, g, q, ripple: getattr(r, kind)(fs, f, mpf(f) / mpf(q))


FORMULAS = {  # FilterFormula (no prefix) -> its recipe, as include/micro_dsp.h describes each one
    "ALL_PASS": lambda fs, f, g, q, ripple: (mpf(1), mpf(0), mpf(0), mpf(1), mpf(0), mpf(0)),
    "EQUALIZER": lambda fs, f, g, q, ripple: r.zolzer_peak_no_tan(fs, f, mpf(f) / mpf(q), g),
    "PEAKING": lambda fs, f, g, q, ripple: r.rbj_peaking(fs, f, q, g),
    "LOW_SHELF": lambda fs, f, g, q, ripple: r.rbj_low_shelf(fs, f, q, g),
    "HIGH_SHELF": lambda fs, f, g, q, ripple: r.rbj_high_shelf(fs, f, q, g),
    "LOW_PASS": lambda fs, f, g, q, ripple: r.rbj_lpf(fs, f, q, g),
    "HIGH_PASS": lambda fs, f, g, q, ripple: r.rbj_hpf(fs, f, q, g),
    "NOTCH": _bandwidth("mitra_notch"),
    "BAND_PASS": _bandwidth("mitra_band_pass_centred"),
    "LOW_PASS_CHEBYSHEV": lambda fs, f, g, q, ripple: r.chebyshev_low_pass(fs, f, ripple, g, "peak_0db"),
    "HIGH_PASS_CHEBYSHEV": lambda fs, f, g, q, ripple: r.chebyshev_high_pass(fs, f, ripple, g, "peak_0db"),
    "BASS_SHELF": profiles.shelf(False, "beyond_6db"),
    "TREBLE_SHELF": profiles.shelf(True, "beyond_6db"),
    "LOW_PASS_FIRST_ORDER": lambda fs, f, g, q, ripple: r.first_order_lpf(fs, f, g),
    "HIGH_PASS_FIRST_ORDER": lambda fs, f, g, q, ripple: r.first_order_hpf(fs, f, g),
    "ALL_PASS_SECOND_ORDER": _bandwidth("mitra_allpass"),
    "PEAKING_3DB_FROM_PEAK": lambda fs, f, g, q, ripple: r.orfanidis_peak(fs, f, q, g),
    "NOTCH_RBJ": lambda fs, f, g, q, ripple: r.rbj_notch(fs, f, q),
    "ALL_PASS_SECOND_ORDER_RBJ": lambda fs, f, g, q, ripple: r.rbj_allpass(fs, f, q),
    "BAND_PASS_RBJ": lambda fs, f, g, q, ripple: r.rbj_bpf_peak_0db(fs, f, q),
    "ALL_PASS_FIRST_ORDER": lambda fs, f, g, q, ripple: r.first_order_allpass(fs, f),
}


def within_limits(ours, library):
    """As test_dac_filters.py: the coefficients, and each side's sum, within DESIGN_RELATIVE."""
    if any(abs(float(x) - y) > DESIGN_RELATIVE * max(1.0, abs(y)) for x, y in zip(ours, library)):
        return False
    sides = ((ours[:3], library[:3]), ([1, ours[3], ours[4]], [1, library[3], library[4]]))
    return all(abs(float(sum(x)) - sum(y)) <= DESIGN_RELATIVE * abs(float(sum(x))) + SUM_FLOOR * max(1.0, *map(abs, y))
               for x, y in sides)


def impossible(case):
    """The documented impossible inputs (docs/FILTERS.md) that occur in the grid: a bandwidth formula's
    half bandwidth of 90 degrees or more, and the centred band pass reaching 0 Hz or Nyquist."""
    name, fs, f, q = case["formula"], case["fs"], case["frequency_hz"], case["q"]
    if name in ("NOTCH", "BAND_PASS", "ALL_PASS_SECOND_ORDER", "PEAKING_3DB_FROM_PEAK"):
        bandwidth = f / q
        if bandwidth >= fs / 2:
            return True
        if name == "BAND_PASS" and (f - bandwidth / 2 <= 0 or f + bandwidth / 2 >= fs / 2):
            return True
    return False


def close(ours, library, relative=DOUBLE_RELATIVE):
    return abs(mpf(library) - ours) <= relative * abs(ours)


ANALOG_MATCHED = "PEAKING_ANALOG_MATCHED"


def test_every_formula_is_in_the_outputs():
    assert {k["formula"] for k in FORMULA_CASES} == set(FORMULAS) | {ANALOG_MATCHED}


def _gain(coefficients, fs, f):
    b0, b1, b2, a1, a2 = (mpf(x) for x in coefficients)
    return response.magnitude((b0, b1, b2, mpf(1), a1, a2), response.w_of(fs, f))


def test_peaking_analog_matched():
    """0 dB at DC, 10^(gain / 20) at the frequency, and at Nyquist the analog RBJ peak's gain there:
    |H(j W)|^2 = ((1 - W^2)^2 + G W^2 / Q^2) / ((1 - W^2)^2 + W^2 / (G Q^2)), W = pi / w0, G = 10^(|gain| / 20)
    (inverted for a cut)."""
    failures, refused = [], 0
    for case in (k for k in FORMULA_CASES if k["formula"] == ANALOG_MATCHED):
        fs, f, g, q = case["fs"], case["frequency_hz"], mpf(case["gain_db"]), mpf(case["q"])
        library = case["coefficients"]
        if not case["ok"]:
            refused += 1
            if library != FLAT:
                failures.append(f"ok false but not flat: {case}")
            continue
        big_g = mp.power(10, abs(g) / 20)
        w2 = (mp.pi / response.w_of(fs, f)) ** 2
        y = (1 - w2) ** 2
        nyquist = mp.sqrt((y + big_g * w2 / q**2) / (y + w2 / (big_g * q**2)))
        if g < 0:
            nyquist = 1 / nyquist
        for at, want in ((0, mpf(1)), (f, mp.power(10, g / 20)), (fs / 2, nyquist)):
            got = _gain(library, fs, at)
            if abs(got - want) > DOUBLE_GAIN * want:
                failures.append(f"{case}: at {at} Hz {mp.nstr(got, 12)}, want {mp.nstr(want, 12)}")
    print(f"\n{ANALOG_MATCHED}: {refused} settings refused (ok false)")
    assert not failures, "\n".join(failures[:10])


@pytest.mark.parametrize("formula", sorted(FORMULAS))
def test_design_formula(formula):
    failures = []
    for case in (k for k in FORMULA_CASES if k["formula"] == formula):
        library = case["coefficients"]
        if impossible(case):
            if library != FLAT or case["ok"]:
                failures.append(f"impossible input not flat with ok false: {case}")
            continue
        if not case["ok"]:
            failures.append(f"ok false: {case}")
            continue
        raw = FORMULAS[formula](case["fs"], case["frequency_hz"], mpf(case["gain_db"]), mpf(case["q"]),
                                case["ripple_db"])
        ours = [x / raw[3] for x in raw[:3]] + [x / raw[3] for x in raw[4:]]
        if not within_limits(ours, library):
            failures.append(f"{case}: formula {[mp.nstr(x, 12) for x in ours]}")
    assert not failures, "\n".join(failures[:10])


def test_design_gain_biquad():
    for gain_db, invert, ok, b0, b1, b2, a1, a2 in DATA["design_gain_biquad"]:
        linear = mp.power(10, mpf(gain_db) / 20)
        if linear > mpf(1.7976931348623157e308):  # beyond a double: the flat biquad's 1.0, the polarity kept
            assert not ok and b0 == (-1.0 if invert else 1.0), gain_db
        else:
            assert ok and close(-linear if invert else linear, b0), (gain_db, invert, b0)
        assert (b1, b2, a1, a2) == (0, 0, 0, 0)


def test_db_to_linear():
    for gain_db, value in DATA["db_to_linear"]:
        assert close(mp.power(10, mpf(gain_db) / 20), value), (gain_db, value)


def test_q_from_octaves():
    for octaves, fs, f, q in DATA["q_from_octaves"]:
        if octaves <= 0 or f >= fs / 2:
            assert q == 0, (octaves, fs, f, q)
            continue
        w0 = response.w_of(fs, f)
        assert close(1 / (2 * mp.sinh(mp.log(2) / 2 * mpf(octaves) * w0 / mp.sin(w0))), q), (octaves, fs, f, q)


def test_bandwidth_hz_from_octaves():
    for f, octaves, bandwidth in DATA["bandwidth_hz_from_octaves"]:
        if octaves <= 0:
            assert bandwidth == 0, (f, octaves)
            continue
        half = mp.power(2, mpf(octaves) / 2)
        assert close(mpf(f) * (half - 1 / half), bandwidth), (f, octaves, bandwidth)


def test_to_fixed_word():
    largest, smallest = 2**31 - 1, -(2**31)
    for value, bits, full_scale, word in DATA["to_fixed_word"]:
        unit = mpf(largest) / 2 ** (31 - bits) if full_scale else mpf(2) ** bits
        scaled = mpf(value) * unit
        if scaled >= largest:
            expected = largest
        elif scaled <= smallest:
            expected = smallest
        else:
            expected = int(mp.floor(scaled + mpf("0.5"))) if scaled >= 0 else -int(mp.floor(-scaled + mpf("0.5")))
            # the library multiplies in double: an exact half could round either way (none is in the grid now)
            if abs(abs(scaled - int(scaled)) - mpf("0.5")) < mpf("1e-6"):
                assert abs(word - expected) <= 1, (value, bits, full_scale, word)
                continue
        assert word == expected, (value, bits, full_scale, word, expected)


def test_calculate_gain_db():
    worst = 0.0
    for fs, biquads, gains in DATA["calculate_gain_db"]:
        for f, gain_db in gains:
            w = response.w_of(fs, f)
            product = mpf(1)
            for b0, b1, b2, a1, a2 in biquads:
                product *= response.magnitude((mpf(b0), mpf(b1), mpf(b2), mpf(1), mpf(a1), mpf(a2)), w)
            ours = 20 * mp.log10(product)
            worst = max(worst, abs(float(ours) - gain_db))
            assert abs(ours - gain_db) <= GAIN_DB, (fs, len(biquads), f, gain_db, mp.nstr(ours, 15))
    print(f"\ncalculate_gain_db: largest difference {worst:.1e} dB (allowed {GAIN_DB:g})")
    assert not math.isnan(worst)
