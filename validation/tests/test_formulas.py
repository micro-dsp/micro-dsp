# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""Every formula of reference/recipes.py has the analytic properties its source states, at every sample rate.

Properties are exact identities of the formulas (gain at DC, Nyquist and f0, 3 dB band edges, boost/cut inverse,
the Chebyshev magnitude through the bilinear transform), so they are checked to 1e-30 at 50 digits. A failure means
the recipe is not the published formula.
"""

import itertools

import pytest
from mpmath import mp, mpf

from reference import recipes as r
from reference.response import is_stable, magnitude, w_of

RATES = [32000, 44100, 48000, 88200, 96000, 176400, 192000]
FREQUENCIES = [20, 100, 1000, 5000, 10000, 16000, 20000]
QS = [0.5, 0.707, 2.144908, 10]
GAINS = [-24, -6, 6, 24]
RIPPLES = [0.1, 0.5, 1, 3]
TOLERANCE = mpf("1e-30")
PROBES = [mpf(k) / 7 * mp.pi for k in range(1, 7)]  # frequencies (rad) for whole-response checks


def close(actual, expected):
    return abs(actual - expected) <= TOLERANCE * max(1, abs(expected))


def frequencies(fs):
    return [f for f in FREQUENCIES if f < 0.49 * fs]


def db(gain_db, divisor=20):
    return mp.power(10, mpf(gain_db) / divisor)


def check(results):
    failures = [f"{what}: got {mp.nstr(got, 20)}, expected {mp.nstr(want, 20)}" for what, got, want in results
                if not close(got, want)]
    assert not failures, "\n".join(failures[:20])


def common(raw, fs, f, dc, nyquist, at_f0):
    w0 = w_of(fs, f)
    assert is_stable(raw), f"unstable at f={f}"
    return [(f"f={f} DC", magnitude(raw, 0), dc), (f"f={f} Nyquist", magnitude(raw, mp.pi), nyquist),
            (f"f={f} |H(f0)|", magnitude(raw, w0), at_f0)]


@pytest.mark.parametrize("fs", RATES)
def test_rbj_pass(fs):
    results = []
    for f, q, g in itertools.product(frequencies(fs), QS, [0, *GAINS]):
        gain = db(g)
        results += common(r.rbj_lpf(fs, f, q, g), fs, f, gain, 0, mpf(q) * gain)
        results += common(r.rbj_hpf(fs, f, q, g), fs, f, 0, gain, mpf(q) * gain)
    check(results)


@pytest.mark.parametrize("fs", RATES)
def test_rbj_bandwidth_types(fs):
    results = []
    for f, q in itertools.product(frequencies(fs), QS):
        results += common(r.rbj_bpf_peak_0db(fs, f, q), fs, f, 0, 0, 1)
        results += common(r.rbj_notch(fs, f, q), fs, f, 1, 1, 0)
        allpass = r.rbj_allpass(fs, f, q)
        results += [(f"allpass f={f} w={mp.nstr(w, 5)}", magnitude(allpass, w), 1) for w in PROBES]
    check(results)


def inverse(boost, cut, label):
    """Boost and cut of the same size multiply to 1 at every frequency."""
    return [(f"{label} boost x cut w={mp.nstr(w, 5)}", magnitude(boost, w) * magnitude(cut, w), 1) for w in PROBES]


@pytest.mark.parametrize("fs", RATES)
def test_rbj_peaking_and_shelves(fs):
    results = []
    for f, q, g in itertools.product(frequencies(fs), QS, GAINS):
        results += common(r.rbj_peaking(fs, f, q, g), fs, f, 1, 1, db(g))
        results += common(r.rbj_low_shelf(fs, f, q, g), fs, f, db(g), 1, db(g, 40))
        results += common(r.rbj_high_shelf(fs, f, q, g), fs, f, 1, db(g), db(g, 40))
        if g > 0:
            for name in ("rbj_peaking", "rbj_low_shelf", "rbj_high_shelf"):
                design = r.RECIPES[name].design
                results += inverse(design(fs, f, q, g), design(fs, f, q, -g), f"{name} f={f} q={q} g={g}")
    check(results)


@pytest.mark.parametrize("fs", RATES)
@pytest.mark.parametrize("name", ["zolzer_peak", "zolzer_peak_no_tan"])
def test_zolzer(fs, name):
    design = r.RECIPES[name].design
    results = []
    for f, q, g in itertools.product(frequencies(fs), QS, GAINS):
        bandwidth = mpf(f) / mpf(q)
        if name == "zolzer_peak" and bandwidth >= mpf(fs) / 2:
            continue  # tan(pi fb / fs) is defined for fb < fs / 2
        results += common(design(fs, f, bandwidth, g), fs, f, 1, 1, db(g))
        if g > 0:
            results += inverse(design(fs, f, bandwidth, g), design(fs, f, bandwidth, -g), f"{name} f={f} q={q} g={g}")
    check(results)


@pytest.mark.parametrize("fs", RATES)
def test_orfanidis(fs):
    """DC and Nyquist at 0 dB, G at w0, and |H| = GB at the band edges w1 < w0 < w2 with w2 - w1 = w0 / Q and
    tan(w1 / 2) tan(w2 / 2) = tan(w0 / 2)^2 (the bilinear transform's geometric symmetry, Orfanidis 11.4)."""
    results = []
    for f, q, g in itertools.product(frequencies(fs), QS, [-24, -6, -2, 2, 6, 24]):
        w0 = w_of(fs, f)
        dw = w0 / mpf(q)
        if dw >= mp.pi:
            continue  # tan(Dw / 2) is defined for a bandwidth below pi
        raw = r.orfanidis_peak(fs, f, q, g)
        results += common(raw, fs, f, 1, 1, db(g))
        t0 = mp.tan(w0 / 2) ** 2
        try:
            w1 = mp.findroot(lambda w: mp.tan(w / 2) * mp.tan((w + dw) / 2) - t0, w0 - dw / 2)
        except (ValueError, ZeroDivisionError):
            continue
        if not (0 < w1 < w0 < w1 + dw < mp.pi):
            continue
        gb = r.orfanidis_bandwidth_level(g)
        results += [(f"f={f} q={q} g={g} |H(w1)|", magnitude(raw, w1), gb),
                    (f"f={f} q={q} g={g} |H(w2)|", magnitude(raw, w1 + dw), gb)]
    check(results)


def half_power(raw, edges, label):
    return [(f"{label} |H|^2 at edge {mp.nstr(w, 8)}", magnitude(raw, w) ** 2, mpf(1) / 2) for w in edges]


@pytest.mark.parametrize("fs", RATES)
def test_mitra(fs):
    results = []
    for f, q in itertools.product(frequencies(fs), QS):
        bandwidth = mpf(f) / mpf(q)
        half_width = mp.pi * bandwidth / fs  # Bw / 2 in rad
        if half_width >= mp.pi / 2:
            continue  # tan(Bw / 2) is defined for Bw < pi
        w0 = w_of(fs, f)
        # with b = cos(w0) the edges w1, w2 satisfy cos(w0) = cos((w1 + w2) / 2) / cos((w2 - w1) / 2)
        middle = mp.acos(mp.cos(w0) * mp.cos(half_width))
        edges = [middle - half_width, middle + half_width]
        label = f"f={f} q={q}"
        notch = r.mitra_notch(fs, f, bandwidth)
        band_pass = r.mitra_band_pass(fs, f, bandwidth)
        results += common(notch, fs, f, 1, 1, 0) + half_power(notch, edges, "notch " + label)
        results += common(band_pass, fs, f, 0, 0, 1) + half_power(band_pass, edges, "band pass " + label)
        if w0 - half_width > 0 and w0 + half_width < mp.pi:
            centred = r.mitra_band_pass_centred(fs, f, bandwidth)
            assert is_stable(centred), label
            peak = mp.acos(mp.cos(w0) / mp.cos(half_width))
            results += [("centred DC " + label, magnitude(centred, 0), 0),
                        ("centred Nyquist " + label, magnitude(centred, mp.pi), 0),
                        ("centred peak " + label, magnitude(centred, peak), 1)]
            results += half_power(centred, [w0 - half_width, w0 + half_width], "centred " + label)
    check(results)


def phase(raw, w):
    """Angle of H(e^jw), in rad."""
    z = mp.expj(-w)
    num = raw[0] + raw[1] * z + raw[2] * z**2
    den = raw[3] + raw[4] * z + raw[5] * z**2
    return mp.arg(num / den)


@pytest.mark.parametrize("fs", RATES)
def test_mitra_allpass(fs):
    results = []
    for f, q in itertools.product(frequencies(fs), QS):
        bandwidth = mpf(f) / mpf(q)
        if mp.pi * bandwidth / fs >= mp.pi / 2:
            continue
        raw = r.mitra_allpass(fs, f, bandwidth)
        assert is_stable(raw), f"f={f} q={q}"
        results += [(f"allpass f={f} q={q} w={mp.nstr(w, 5)}", magnitude(raw, w), 1) for w in PROBES]
        results += [(f"allpass f={f} q={q} |phase(f0)|", abs(phase(raw, w_of(fs, f))), mp.pi)]
    check(results)


@pytest.mark.parametrize("fs", RATES)
def test_first_order(fs):
    results = []
    for f, g in itertools.product(frequencies(fs), [0, *GAINS]):
        gain, w0 = db(g), w_of(fs, f)
        results += common(r.first_order_lpf(fs, f, g), fs, f, gain, 0, gain / mp.sqrt(2))
        results += common(r.first_order_hpf(fs, f, g), fs, f, 0, gain, gain / mp.sqrt(2))
        allpass = r.first_order_allpass(fs, f)
        results += [(f"allpass f={f} w={mp.nstr(w, 5)}", magnitude(allpass, w), 1) for w in PROBES]
        results += [(f"allpass f={f} phase(f0)", phase(allpass, w0), -mp.pi / 2)]
    check(results)


@pytest.mark.parametrize("fs", RATES)
def test_linkwitz_transform(fs):
    """DC gain (f0 / fp)^2, unity at Nyquist, and at the prewarp frequency fc the analog response exactly."""
    results = []
    for f0, q0, fp, qp in itertools.product([30, 50, 80], [0.5, 0.707, 1.2], [20, 35, 60], [0.5, 0.707]):
        raw = r.linkwitz_transform(fs, f0, q0, fp, qp)
        assert is_stable(raw), (f0, q0, fp, qp)
        fc = (mpf(f0) + fp) / 2
        s = 1j * 2 * mp.pi * fc
        w0, wp = 2 * mp.pi * f0, 2 * mp.pi * fp
        analog = abs((s**2 + w0 / q0 * s + w0**2) / (s**2 + wp / qp * s + wp**2))
        label = f"f0={f0} q0={q0} fp={fp} qp={qp}"
        results += [(label + " DC", magnitude(raw, 0), (mpf(f0) / fp) ** 2),
                    (label + " Nyquist", magnitude(raw, mp.pi), 1),
                    (label + " |H(fc)|", magnitude(raw, w_of(fs, fc)), analog)]
    check(results)


def chebyshev_magnitude(high, fs, f, ripple_db, gain_db, normalisation, w):
    """|H| of the analog prototype |H(j Omega)|^2 = K / (1 + eps^2 T2(Omega)^2), T2(x) = 2 x^2 - 1, at the analog
    frequency the bilinear transform maps w to."""
    epsilon2 = mp.power(10, mpf(ripple_db) / 10) - 1
    t = mp.tan(mp.pi * mpf(f) / fs)
    omega = t / mp.tan(w / 2) if high else mp.tan(w / 2) / t
    k = 1 if normalisation == "peak_0db" else 1 + epsilon2
    return mp.sqrt(k / (1 + epsilon2 * (2 * omega**2 - 1) ** 2)) * db(gain_db)


@pytest.mark.parametrize("fs", RATES)
@pytest.mark.parametrize("normalisation", ["peak_0db", "dc_0db"])
def test_chebyshev(fs, normalisation):
    results = []
    for f, ripple, g in itertools.product(frequencies(fs), RIPPLES, [0, -24, 18]):
        edge = mpf(1) / mp.sqrt(mp.power(10, mpf(ripple) / 10)) if normalisation == "peak_0db" else mpf(1)
        dc_level = edge  # even order: DC sits at the bottom of the ripple (peak_0db) or at 0 dB (dc_0db)
        for high in (False, True):
            raw = (r.chebyshev_high_pass if high else r.chebyshev_low_pass)(fs, f, ripple, g, normalisation)
            name = f"{'high' if high else 'low'} f={f} ripple={ripple} g={g}"
            assert is_stable(raw), name
            passband_end = mp.pi if high else 0
            stopband_end = 0 if high else mp.pi
            results += [(name + " passband end", magnitude(raw, passband_end), dc_level * db(g)),
                        (name + " stopband end", magnitude(raw, stopband_end), 0),
                        (name + " ripple band edge", magnitude(raw, w_of(fs, f)), edge * db(g))]
            results += [(f"{name} w={mp.nstr(w, 5)}", magnitude(raw, w),
                         chebyshev_magnitude(high, fs, f, ripple, g, normalisation, w)) for w in PROBES]
    check(results)


def test_every_recipe_is_tested():
    tested = {"rbj_lpf", "rbj_hpf", "rbj_bpf_peak_0db", "rbj_notch", "rbj_allpass", "rbj_peaking", "rbj_low_shelf",
              "rbj_high_shelf", "orfanidis_peak", "zolzer_peak", "zolzer_peak_no_tan", "mitra_notch", "mitra_band_pass",
              "mitra_band_pass_centred", "mitra_allpass", "first_order_lpf", "first_order_hpf", "first_order_allpass",
              "linkwitz_transform", "chebyshev_low_pass", "chebyshev_high_pass"}
    assert set(r.RECIPES) == tested
