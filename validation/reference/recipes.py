# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""Reference recipes: published biquad formulas, written from their sources, in mpmath at high precision.

Each recipe returns the RAW coefficients (b0, b1, b2, a0, a1, a2), not normalised, in the standard sign convention:
    H(z) = (b0 + b1 z^-1 + b2 z^-2) / (a0 + a1 z^-1 + a2 z^-2)
Inputs are the parameters the source uses (Q, or a bandwidth in Hz, or a ripple), not a DAC's: mapping a DAC's
inputs onto a recipe is a convention, which profiles.py holds.

These are an independent implementation: written from the papers, not from the C++ library. Recipes marked
"variant" are a published formula with one documented change seen in the manufacturer's tuning software; the
change is named.
"""

from dataclasses import dataclass, field
from typing import Callable

from mpmath import mp, mpf

mp.dps = 50  # 50 significant digits: far beyond double precision (16), so reference rounding never matters


def _w0(fs, f):
    return 2 * mp.pi * mpf(f) / mpf(fs)


def _db_to_amplitude(gain_db):
    return mp.power(10, mpf(gain_db) / 20)


# R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter coefficients" (Audio EQ Cookbook).
# alpha = sin(w0) / (2 Q); A = 10^(dBgain / 40). The LPF and HPF have no gain in the cookbook; "gain" here
# multiplies b0, b1, b2 (a plain output gain).

def rbj_lpf(fs, f, q, gain_db=0):
    w0 = _w0(fs, f)
    cos, alpha, g = mp.cos(w0), mp.sin(w0) / (2 * mpf(q)), _db_to_amplitude(gain_db)
    return ((1 - cos) / 2 * g, (1 - cos) * g, (1 - cos) / 2 * g, 1 + alpha, -2 * cos, 1 - alpha)


def rbj_hpf(fs, f, q, gain_db=0):
    w0 = _w0(fs, f)
    cos, alpha, g = mp.cos(w0), mp.sin(w0) / (2 * mpf(q)), _db_to_amplitude(gain_db)
    return ((1 + cos) / 2 * g, -(1 + cos) * g, (1 + cos) / 2 * g, 1 + alpha, -2 * cos, 1 - alpha)


def rbj_bpf_peak_0db(fs, f, q):
    """Cookbook BPF with constant 0 dB peak gain."""
    w0 = _w0(fs, f)
    cos, alpha = mp.cos(w0), mp.sin(w0) / (2 * mpf(q))
    return (alpha, mpf(0), -alpha, 1 + alpha, -2 * cos, 1 - alpha)


def rbj_notch(fs, f, q):
    w0 = _w0(fs, f)
    cos, alpha = mp.cos(w0), mp.sin(w0) / (2 * mpf(q))
    return (mpf(1), -2 * cos, mpf(1), 1 + alpha, -2 * cos, 1 - alpha)


def rbj_allpass(fs, f, q):
    w0 = _w0(fs, f)
    cos, alpha = mp.cos(w0), mp.sin(w0) / (2 * mpf(q))
    return (1 - alpha, -2 * cos, 1 + alpha, 1 + alpha, -2 * cos, 1 - alpha)


def rbj_peaking(fs, f, q, gain_db):
    w0 = _w0(fs, f)
    cos, alpha, a = mp.cos(w0), mp.sin(w0) / (2 * mpf(q)), mp.power(10, mpf(gain_db) / 40)
    return (1 + alpha * a, -2 * cos, 1 - alpha * a, 1 + alpha / a, -2 * cos, 1 - alpha / a)


def rbj_low_shelf(fs, f, q, gain_db):
    w0 = _w0(fs, f)
    cos, alpha, a = mp.cos(w0), mp.sin(w0) / (2 * mpf(q)), mp.power(10, mpf(gain_db) / 40)
    s = 2 * mp.sqrt(a) * alpha
    return (
        a * ((a + 1) - (a - 1) * cos + s),
        2 * a * ((a - 1) - (a + 1) * cos),
        a * ((a + 1) - (a - 1) * cos - s),
        (a + 1) + (a - 1) * cos + s,
        -2 * ((a - 1) + (a + 1) * cos),
        (a + 1) + (a - 1) * cos - s,
    )


def rbj_high_shelf(fs, f, q, gain_db):
    w0 = _w0(fs, f)
    cos, alpha, a = mp.cos(w0), mp.sin(w0) / (2 * mpf(q)), mp.power(10, mpf(gain_db) / 40)
    s = 2 * mp.sqrt(a) * alpha
    return (
        a * ((a + 1) + (a - 1) * cos + s),
        -2 * a * ((a - 1) + (a + 1) * cos),
        a * ((a + 1) + (a - 1) * cos - s),
        (a + 1) - (a - 1) * cos + s,
        2 * ((a - 1) - (a + 1) * cos),
        (a + 1) - (a - 1) * cos - s,
    )


# S. J. Orfanidis, "Introduction to Signal Processing", 1996, section 11.4 "Parametric Equalizer Filters", eq.
# (11.4.6), reference gain G0 = 1, peak gain G at w0, bandwidth Dw = w0 / Q measured at the level GB:
#   H(z) = ((1 + G beta) - 2 cos(w0) z^-1 + (1 - G beta) z^-2) / ((1 + beta) - 2 cos(w0) z^-1 + (1 - beta) z^-2)
#   beta = tan(Dw / 2) sqrt((GB^2 - 1) / (G^2 - GB^2))
# GB 3 dB back from the peak when |gain| > 3 dB, else GB^2 = (1 + G^2) / 2 (the arithmetic mean, problem 11.4).

def orfanidis_bandwidth_level(gain_db):
    g = _db_to_amplitude(gain_db)
    if abs(mpf(gain_db)) > 3:
        return g * _db_to_amplitude(-3 if gain_db > 0 else 3)
    return mp.sqrt((1 + g**2) / 2)


def orfanidis_peak(fs, f, q, gain_db):
    """At 0 dB the square root is 0 / 0; the filter is flat whatever beta is, and the factor is taken as 1."""
    w0 = _w0(fs, f)
    g = _db_to_amplitude(gain_db)
    factor = mpf(1)
    if gain_db != 0:
        gb = orfanidis_bandwidth_level(gain_db)
        factor = mp.sqrt((gb**2 - 1) / (g**2 - gb**2))
    beta = mp.tan(w0 / mpf(q) / 2) * factor
    cos = mp.cos(w0)
    return (1 + g * beta, -2 * cos, 1 - g * beta, 1 + beta, -2 * cos, 1 - beta)


# U. Zolzer (ed.), "DAFX: Digital Audio Effects", section 2.3.2 "Peak Filters":
#   H(z) = 1 + (V0 - 1) / 2 * (1 - A(z)),  A(z) = (-a + d (1 - a) z^-1 + z^-2) / (1 + d (1 - a) z^-1 - a z^-2)
#   d = -cos(w0); boost a = (t - 1) / (t + 1), cut a = (t - V0) / (t + V0); t = tan(pi fb / fs), fb = bandwidth.

def _zolzer(fs, f, bandwidth_hz, gain_db, t):
    v0 = _db_to_amplitude(gain_db)
    a = (t - v0) / (t + v0) if gain_db < 0 else (t - 1) / (t + 1)
    d = -mp.cos(_w0(fs, f))
    h = (v0 - 1) / 2
    # numerator: (1 - h) * den + h * (... ) written out from H = 1 + h (1 - A) = ((1 + h) den - h num_A) / den
    den = (mpf(1), d * (1 - a), -a)
    num_a = (-a, d * (1 - a), mpf(1))
    num = tuple((1 + h) * dn - h * na for dn, na in zip(den, num_a))
    return num + den


def zolzer_peak(fs, f, bandwidth_hz, gain_db):
    return _zolzer(fs, f, bandwidth_hz, gain_db, mp.tan(mp.pi * mpf(bandwidth_hz) / mpf(fs)))


def zolzer_peak_no_tan(fs, f, bandwidth_hz, gain_db):
    """variant: t = pi fb / fs without the tan (seen in the exports of the manufacturer's tuning software)."""
    return _zolzer(fs, f, bandwidth_hz, gain_db, mp.pi * mpf(bandwidth_hz) / mpf(fs))


# S. K. Mitra, "Digital Signal Processing: A Computer-Based Approach", section 4.5 "Simple Digital Filters":
#   band pass: (1 - k) / 2 * (1 - z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
#   notch:     (1 + k) / 2 * (1 - 2 b z^-1 + z^-2) / (1 - b (1 + k) z^-1 + k z^-2)
#   k = (1 - tan(Bw / 2)) / (1 + tan(Bw / 2)), Bw = 3 dB bandwidth in rad (2 pi bandwidth_hz / fs), b = cos(w0)

def _mitra(notch, bandwidth_hz, fs, b):
    t = mp.tan(mp.pi * mpf(bandwidth_hz) / mpf(fs))
    k = (1 - t) / (1 + t)
    den = (mpf(1), -b * (1 + k), k)
    if notch:
        return ((1 + k) / 2, -(1 + k) * b, (1 + k) / 2) + den
    return ((1 - k) / 2, mpf(0), -(1 - k) / 2) + den


def mitra_notch(fs, f, bandwidth_hz):
    return _mitra(True, bandwidth_hz, fs, mp.cos(_w0(fs, f)))


def mitra_band_pass(fs, f, bandwidth_hz):
    return _mitra(False, bandwidth_hz, fs, mp.cos(_w0(fs, f)))


def mitra_band_pass_centred(fs, f, bandwidth_hz):
    """variant: f is the arithmetic centre of the band edges, w1, w2 = w0 -+ pi bandwidth / fs, so
    b = cos((w2 + w1) / 2) / cos((w2 - w1) / 2) = cos(w0) / cos(pi bandwidth / fs) (A. G. Constantinides,
    "Spectral transformations for digital filters", Proc. IEE 117, 1970); seen in the exports of the manufacturer's
    tuning software."""
    return _mitra(False, bandwidth_hz, fs, mp.cos(_w0(fs, f)) / mp.cos(mp.pi * mpf(bandwidth_hz) / mpf(fs)))


def _mitra_allpass(fs, f, bandwidth_hz):
    t = mp.tan(mp.pi * mpf(bandwidth_hz) / mpf(fs))
    k = (1 - t) / (1 + t)
    b = mp.cos(_w0(fs, f))
    return (k, -b * (1 + k), mpf(1), mpf(1), -b * (1 + k), k)


def mitra_allpass(fs, f, bandwidth_hz):
    """Mitra DSP 4.6 "Allpass Transfer Function", 2nd order: A(z) = (k - b (1 + k) z^-1 + z^-2) /
    (1 - b (1 + k) z^-1 + k z^-2), k and b as the notch above (phase -180 degrees at f0)."""
    return _mitra_allpass(fs, f, bandwidth_hz)


# S. K. Mitra, section 4.5 "Simple Digital Filters", first order (the bilinear transform of 1 / (1 + s), s / (1 + s)):
#   low pass  (1 - a) / 2 (1 + z^-1) / (1 - a z^-1), high pass (1 + a) / 2 (1 - z^-1) / (1 - a z^-1),
#   a = (1 - sin(wc)) / cos(wc) = (1 - t) / (1 + t), t = tan(wc / 2), wc the -3 dB frequency.
#   all pass (the low pass minus the high pass): A(z) = (-a + z^-1) / (1 - a z^-1), phase -90 degrees at wc.
#   "gain" multiplies the numerator (a plain output gain), as for the RBJ LPF / HPF above.

def _first_order_a(fs, f):
    t = mp.tan(mp.pi * mpf(f) / mpf(fs))
    return (1 - t) / (1 + t)


def first_order_lpf(fs, f, gain_db=0):
    a, g = _first_order_a(fs, f), _db_to_amplitude(gain_db)
    return ((1 - a) / 2 * g, (1 - a) / 2 * g, mpf(0), mpf(1), -a, mpf(0))


def first_order_hpf(fs, f, gain_db=0):
    a, g = _first_order_a(fs, f), _db_to_amplitude(gain_db)
    return ((1 + a) / 2 * g, -(1 + a) / 2 * g, mpf(0), mpf(1), -a, mpf(0))


def first_order_allpass(fs, f):
    a = _first_order_a(fs, f)
    return (-a, mpf(1), mpf(0), mpf(1), -a, mpf(0))


# S. Linkwitz, "Linkwitz Transform" (linkwitzlab.com): the analog section that moves a closed box's low frequency
# response from its resonance f0, Q q0 to a target fp, Q qp:
#   H(s) = (s^2 + (w0 / q0) s + w0^2) / (s^2 + (wp / qp) s + wp^2),  w0 = 2 pi f0,  wp = 2 pi fp
# by the bilinear transform s = k (1 - z^-1) / (1 + z^-1), k = wc / tan(wc / (2 fs)), prewarped at fc = (f0 + fp) / 2
# (as in the miniDSP and CamillaDSP implementations). DC gain (f0 / fp)^2, unity at Nyquist.

def linkwitz_transform(fs, f0, q0, fp, qp):
    w0, wp = 2 * mp.pi * mpf(f0), 2 * mp.pi * mpf(fp)
    fc = (mpf(f0) + mpf(fp)) / 2
    k = 2 * mp.pi * fc / mp.tan(mp.pi * fc / mpf(fs))

    def side(w, q):
        return (w**2 + k * w / mpf(q) + k**2, 2 * (w**2 - k**2), w**2 - k * w / mpf(q) + k**2)

    return side(w0, q0) + side(wp, qp)


# Second order Chebyshev type I, from its analog prototype poles and the bilinear transform (e.g. A. V. Oppenheim,
# R. W. Schafer, "Discrete-Time Signal Processing", Chebyshev filters and the bilinear transformation):
#   epsilon = sqrt(10^(ripple/10) - 1), v = asinh(1 / epsilon) / N, poles s_k = -sinh(v) sin(theta_k) +
#   j cosh(v) cos(theta_k), theta_k = (2k - 1) pi / (2N); N = 2. The ripple band edge maps to f via
#   s = (1 - z^-1) / ((1 + z^-1) T), T = tan(pi f / fs) (low pass); high pass: s -> 1 / s.
# Normalisation "peak_0db": passband ripples between -ripple dB and 0 dB (even order: DC at -ripple dB).
# Normalisation "dc_0db": DC at 0 dB, passband ripples up to +ripple dB.

def _chebyshev(high, fs, f, ripple_db, gain_db, normalisation):
    ripple = mpf(ripple_db)
    epsilon = mp.sqrt(mp.power(10, ripple / 10) - 1)
    v = mp.asinh(1 / epsilon) / 2
    theta = mp.pi / 4  # k = 1 of N = 2; the other pole is its conjugate
    sigma, omega = mp.sinh(v) * mp.sin(theta), mp.cosh(v) * mp.cos(theta)
    pole_product, pole_sum = sigma**2 + omega**2, 2 * sigma
    # analog H(s) = c / (s^2 + pole_sum s + pole_product); DC gain c / pole_product
    dc = 1 / mp.sqrt(1 + epsilon**2) if normalisation == "peak_0db" else mpf(1)
    c = dc * pole_product * _db_to_amplitude(gain_db)
    t = mp.tan(mp.pi * mpf(f) / mpf(fs))
    if not high:
        # s = (1 - z^-1) / ((1 + z^-1) t): multiply through by t^2 (1 + z^-1)^2
        num = (c * t**2, 2 * c * t**2, c * t**2)
        den = (1 + pole_sum * t + pole_product * t**2, 2 * pole_product * t**2 - 2, 1 - pole_sum * t + pole_product * t**2)
        return num + den
    # high pass s -> 1 / s: H(s) = c s^2 / (pole_product s^2 + pole_sum s + 1), then the same bilinear transform
    num = (c, -2 * c, c)
    den = (pole_product + pole_sum * t + t**2, 2 * t**2 - 2 * pole_product, pole_product - pole_sum * t + t**2)
    return num + den


def chebyshev_low_pass(fs, f, ripple_db, gain_db=0, normalisation="peak_0db"):
    return _chebyshev(False, fs, f, ripple_db, gain_db, normalisation)


def chebyshev_high_pass(fs, f, ripple_db, gain_db=0, normalisation="peak_0db"):
    return _chebyshev(True, fs, f, ripple_db, gain_db, normalisation)


@dataclass(frozen=True)
class Recipe:
    name: str
    design: Callable
    params: tuple[str, ...]  # keyword parameters besides fs and f
    source: str
    variant: str | None = None
    tags: frozenset = field(default_factory=frozenset)


RECIPES = {
    r.name: r
    for r in (
        Recipe("rbj_lpf", rbj_lpf, ("q", "gain_db"), "RBJ Audio EQ Cookbook LPF"),
        Recipe("rbj_hpf", rbj_hpf, ("q", "gain_db"), "RBJ Audio EQ Cookbook HPF"),
        Recipe("rbj_bpf_peak_0db", rbj_bpf_peak_0db, ("q",), "RBJ Audio EQ Cookbook BPF (0 dB peak)"),
        Recipe("rbj_notch", rbj_notch, ("q",), "RBJ Audio EQ Cookbook notch"),
        Recipe("rbj_allpass", rbj_allpass, ("q",), "RBJ Audio EQ Cookbook APF"),
        Recipe("rbj_peaking", rbj_peaking, ("q", "gain_db"), "RBJ Audio EQ Cookbook peakingEQ"),
        Recipe("rbj_low_shelf", rbj_low_shelf, ("q", "gain_db"), "RBJ Audio EQ Cookbook lowShelf"),
        Recipe("rbj_high_shelf", rbj_high_shelf, ("q", "gain_db"), "RBJ Audio EQ Cookbook highShelf"),
        Recipe("orfanidis_peak", orfanidis_peak, ("q", "gain_db"),
               "Orfanidis, Introduction to Signal Processing 11.4, eq. 11.4.6 (bandwidth 3 dB from the peak)"),
        Recipe("zolzer_peak", zolzer_peak, ("bandwidth_hz", "gain_db"), "Zolzer DAFX 2.3.2 peak filter"),
        Recipe("zolzer_peak_no_tan", zolzer_peak_no_tan, ("bandwidth_hz", "gain_db"), "Zolzer DAFX 2.3.2 peak filter",
               variant="t = pi fb / fs without tan"),
        Recipe("mitra_notch", mitra_notch, ("bandwidth_hz",), "Mitra DSP 4.5 notch"),
        Recipe("mitra_band_pass", mitra_band_pass, ("bandwidth_hz",), "Mitra DSP 4.5 band pass"),
        Recipe("mitra_band_pass_centred", mitra_band_pass_centred, ("bandwidth_hz",),
               "Mitra DSP 4.5 band pass + Constantinides 1970",
               variant="f = arithmetic centre of the band edges"),
        Recipe("mitra_allpass", mitra_allpass, ("bandwidth_hz",), "Mitra DSP 4.6 2nd order all pass"),
        Recipe("first_order_lpf", first_order_lpf, ("gain_db",), "Mitra DSP 4.5 first order low pass"),
        Recipe("first_order_hpf", first_order_hpf, ("gain_db",), "Mitra DSP 4.5 first order high pass"),
        Recipe("first_order_allpass", first_order_allpass, (),
               "Mitra DSP 4.5 first order all pass (low pass - high pass)"),
        Recipe("linkwitz_transform", linkwitz_transform, ("q0", "fp", "qp"),
               "Linkwitz transform (linkwitzlab.com), bilinear prewarped at (f0 + fp) / 2"),
        Recipe("chebyshev_low_pass", chebyshev_low_pass, ("ripple_db", "gain_db", "normalisation"),
               "Chebyshev I N=2 analog prototype + bilinear transform"),
        Recipe("chebyshev_high_pass", chebyshev_high_pass, ("ripple_db", "gain_db", "normalisation"),
               "Chebyshev I N=2 analog prototype + bilinear transform (s -> 1/s)"),
    )
}
