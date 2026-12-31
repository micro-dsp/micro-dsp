# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""micro-dsp's filter types against the formulas of reference/. The library's design_biquad(FilterType, ...) is run
for every FilterType in every DAC profile over a grid (library_driver.cpp, built and run for each test run, with the
Linkwitz transform and all_pass_frequency_from_delay). Each design must equal the profile's design in
reference/profiles.py to DESIGN_RELATIVE: each coefficient within it of the larger of 1 and its value, and each side's
sum (b0 + b1 + b2, 1 + a1 + a2: what sets a low filter's response) within it of its own size plus SUM_FLOOR; or be
the flat biquad exactly where docs/FILTERS.md lists an impossible input ("Impossible inputs"). The delay helper is
held to 1e-9.
"""

import pytest
from mpmath import mp, mpf

from reference import library, profiles, recipes as r

DATA = library.outputs()
CASES = [k for k in DATA["cases"] if "profile" in k]
LINKWITZ = [k for k in DATA["cases"] if k.get("function") == "linkwitz_transform"]
FLAT = [1, 0, 0, 0, 0]
TOLERANCE = 1e-9  # double precision against 50 digits
DESIGN_RELATIVE = 1e-12  # a design against 50 digits (a coefficient, and each side's sum)
# A sum near 0 (a high pass's numerator) is held to this times the larger of 1 and the side's largest coefficient:
# the rounding of that coefficient is what remains in the sum
SUM_FLOOR = 1e-15


def within_limits(ours, library):
    """The library's design against the formula's: the coefficients, and each side's sum."""
    if any(abs(float(x) - y) > DESIGN_RELATIVE * max(1.0, abs(y)) for x, y in zip(ours, library)):
        return False
    sides = ((ours[:3], library[:3]), ([1, ours[3], ours[4]], [1, library[3], library[4]]))
    return all(abs(float(sum(x)) - sum(y)) <= DESIGN_RELATIVE * abs(float(sum(x))) + SUM_FLOOR * max(1.0, *map(abs, y))
               for x, y in sides)


def impossible(case):
    """The library's documented impossible inputs that occur in the grid."""
    profile, name, fs, f, q = case["profile"], case["filter"], case["fs"], case["frequency_hz"], case["q"]
    mitra = profile in ("TI_TAS58XX", "TI_TAS57XX", "TI_AIC3XXX")
    if mitra and name in ("NOTCH", "BAND_PASS", "ALL_PASS_2"):
        bandwidth = f / q
        if bandwidth >= fs / 2:  # half bandwidth of 90 degrees or more
            return True
        if name == "BAND_PASS" and (f - bandwidth / 2 <= 0 or f + bandwidth / 2 >= fs / 2):
            return True  # the centred band pass reaches below 0 Hz or above Nyquist
    if profile == "TI_TAS57XX" and name == "EQUALIZER_BY_Q" and f / q >= fs / 2:
        return True  # 3 dB peaking: bandwidth w0 / Q of pi or more
    if profile in ("TI_TAS57XX", "TI_AIC3XXX") and name == "EQUALIZER_BY_BANDWIDTH" and q >= fs / 2:
        return True  # prewarped bandwidth: tan(pi BW / fs) needs BW below fs / 2
    return False


def test_every_filter_and_profile_is_in_the_outputs():
    assert {(k["profile"], k["filter"]) for k in CASES} == {(p, f) for p in profiles.DESIGNS for f in profiles.FILTERS}


@pytest.mark.parametrize("profile", sorted(profiles.DESIGNS))
@pytest.mark.parametrize("filter_name", profiles.FILTERS)
def test_library_equals_the_rule(profile, filter_name):
    failures = []
    for case in (k for k in CASES if k["profile"] == profile and k["filter"] == filter_name):
        library = case["coefficients"]
        if impossible(case):
            if library != FLAT:
                failures.append(f"impossible input not flat: {case}")
            continue
        ours = profiles.design(profile, filter_name, case["fs"], case["frequency_hz"], case["gain_db"], mpf(case["q"]),
                           case["ripple_db"])
        if not within_limits(ours, library):
            failures.append(f"{case}: formula {[mp.nstr(x, 12) for x in ours]}")
    assert not failures, "\n".join(failures[:10])


@pytest.mark.parametrize("case", LINKWITZ, ids=lambda k: f"{k['fs']} {k['f0']} {k['q0']} {k['fp']} {k['qp']}")
def test_linkwitz_transform(case):
    raw = r.linkwitz_transform(case["fs"], case["f0"], case["q0"], case["fp"], case["qp"])
    ours = [x / raw[3] for x in raw[:3]] + [x / raw[3] for x in raw[4:]]
    assert within_limits(ours, case["coefficients"])


def test_all_pass_frequency_for_delay():
    # all_pass_frequency_from_delay(fs, seconds): tan(pi fc / Fs) = 1 / (Fs T), the delay at DC
    for fs, seconds, frequency in DATA["all_pass_frequency_for_delay"]:
        expected = fs / mp.pi * mp.atan(1 / (fs * seconds))
        assert abs(expected - frequency) <= TOLERANCE * frequency, (fs, seconds, frequency)
