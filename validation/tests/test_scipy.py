# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""The formulas of reference/recipes.py agree with SciPy's designs (a different implementation and route) on a grid
at seven rates.

scipy is double precision, so the limit is set from the measured worst difference with a margin (see
docs/HOW_IT_WORKS.md); the largest difference per check is printed with -s.
"""

import itertools

import numpy as np
import pytest
from mpmath import mpf

from reference import recipes as r
from reference import scipy_designs as s

RATES = [32000, 44100, 48000, 88200, 96000, 176400, 192000]
FREQUENCIES = [20, 100, 1000, 5000, 10000, 16000, 20000]
QS = [0.5, 0.707, 2.144908, 10]
GAINS = [-24, -6, 0, 6, 24]
RIPPLES = [0.1, 0.5, 1, 3]
# largest |coefficient difference| allowed (a0 = 1): 10 x the measured worst, 1.07e-14 (2026-10-28, +-24 dB shelves,
# where normalised coefficients reach about 16 and one double step is 3.6e-15)
LIMIT = 1e-13


def normalised(raw):
    a0 = raw[3]
    return np.array([float(c / a0) for c in raw[:3]]), np.array([1.0] + [float(c / a0) for c in raw[4:]])


def difference(raw, scipy_ba):
    b, a = normalised(raw)
    sb, sa = (np.asarray(x, dtype=float) for x in scipy_ba)
    sb, sa = sb / sa[0], sa / sa[0]
    return float(max(np.max(np.abs(b - sb)), np.max(np.abs(a - sa))))


def frequencies(fs):
    return [f for f in FREQUENCIES if f < 0.49 * fs]


def run(cases):
    """cases: (label, raw, scipy_ba). Returns the worst difference; fails listing every case over LIMIT."""
    worst, failures = 0.0, []
    for label, raw, scipy_ba in cases:
        d = difference(raw, scipy_ba)
        worst = max(worst, d)
        if not d <= LIMIT:
            failures.append(f"{label}: {d:.3e}")
    print(f"worst {worst:.3e}")
    assert not failures, "\n".join(failures[:20])
    return worst


RBJ = ["rbj_lpf", "rbj_hpf", "rbj_bpf_peak_0db", "rbj_notch", "rbj_peaking", "rbj_low_shelf", "rbj_high_shelf"]


@pytest.mark.parametrize("fs", RATES)
@pytest.mark.parametrize("name", RBJ)
def test_rbj_vs_analog_prototype(fs, name):
    recipe = r.RECIPES[name]
    gains = GAINS if "gain_db" in recipe.params else [0]
    cases = []
    for f, q, g in itertools.product(frequencies(fs), QS, gains):
        raw = recipe.design(fs, f, q, g) if "gain_db" in recipe.params else recipe.design(fs, f, q)
        cases.append((f"f={f} q={q} g={g}", raw, s.rbj_analog(name, fs, f, q, g)))
    run(cases)


@pytest.mark.parametrize("fs", RATES)
def test_butterworth(fs):
    q = mpf(1) / mpf(2).sqrt()
    cases = []
    for f in frequencies(fs):
        cases.append((f"low f={f}", r.rbj_lpf(fs, f, q), s.butterworth(False, fs, f)))
        cases.append((f"high f={f}", r.rbj_hpf(fs, f, q), s.butterworth(True, fs, f)))
    run(cases)


@pytest.mark.parametrize("fs", RATES)
def test_mitra_vs_orfanidis(fs):
    cases = []
    for f, q in itertools.product(frequencies(fs), QS):
        bandwidth = mpf(f) / mpf(q)
        if bandwidth >= mpf(fs) / 2:
            continue
        cases.append((f"notch f={f} q={q}", r.mitra_notch(fs, f, bandwidth), s.orfanidis(True, fs, f, q)))
        cases.append((f"band pass f={f} q={q}", r.mitra_band_pass(fs, f, bandwidth), s.orfanidis(False, fs, f, q)))
    run(cases)


@pytest.mark.parametrize("fs", RATES)
def test_chebyshev(fs):
    cases = []
    for f, ripple, g in itertools.product(frequencies(fs), RIPPLES, [0, -24, 18]):
        for high in (False, True):
            raw = (r.chebyshev_high_pass if high else r.chebyshev_low_pass)(fs, f, ripple, g, "peak_0db")
            cases.append((f"{'high' if high else 'low'} f={f} ripple={ripple} g={g}", raw,
                          s.chebyshev(high, fs, f, ripple, g)))
    run(cases)


def test_dc_0db_is_peak_0db_raised_by_the_ripple():
    """dc_0db has no scipy counterpart: it is peak_0db times 10^(ripple / 20), in b only."""
    for high, f, ripple in itertools.product((False, True), [100, 1000, 10000], RIPPLES):
        design = r.chebyshev_high_pass if high else r.chebyshev_low_pass
        peak = design(96000, f, ripple, 0, "peak_0db")
        dc = design(96000, f, ripple, 0, "dc_0db")
        factor = mpf(10) ** (mpf(ripple) / 20)
        for k in range(3):
            assert abs(dc[k] - peak[k] * factor) <= mpf("1e-30") * abs(dc[k])
        assert dc[3:] == peak[3:]
