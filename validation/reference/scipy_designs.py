# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""Second opinion for the recipes : the same filters built with scipy, by a different route.

- RBJ filters: the cookbook's ANALOG prototypes H(s), frequency prewarped, then scipy.signal.bilinear. The recipes
  use the cookbook's digital formulas, so agreement shows the digital formulas are the bilinear transform of the
  analog ones.
- Butterworth: scipy.signal.butter (its own design, N = 2), against the RBJ LPF/HPF at Q = 1/sqrt(2).
- Mitra notch and band pass: scipy.signal.iirnotch / iirpeak (Orfanidis' formulas), bandwidth f/Q.
- Chebyshev: scipy.signal.cheby1 (N = 2), whose passband peak is 0 dB (the recipes' "peak_0db").

All return (b, a) as float64 arrays with a[0] = 1. scipy works in double precision, so it agrees with the 50-digit
recipes only to double rounding; the test reports the largest difference.
Recipes with no scipy counterpart: Zolzer peak (both forms), the centred Mitra band pass, rbj_allpass (scipy has
no all pass design); the exact identities of test_formulas.py cover them.
"""

import numpy as np
from scipy import signal

SQRT_HALF = 1 / np.sqrt(2)


def _bilinear_prewarped(b_s, a_s, fs, f):
    """b_s, a_s: analog coefficients of H(s) in s normalised to the centre frequency (s = 1 at f), highest power
    first. Prewarps so f maps exactly to f."""
    omega0 = 2 * fs * np.tan(np.pi * f / fs)
    order = len(a_s) - 1
    b = [c / omega0 ** (order - k) for k, c in enumerate(b_s)]
    a = [c / omega0 ** (order - k) for k, c in enumerate(a_s)]
    return signal.bilinear(b, a, fs=fs)


def rbj_analog(name, fs, f, q, gain_db=0.0):
    a = 10 ** (gain_db / 40)
    g = 10 ** (gain_db / 20)
    den = [1, 1 / q, 1]
    prototypes = {
        "rbj_lpf": ([0, 0, g], den),
        "rbj_hpf": ([g, 0, 0], den),
        "rbj_bpf_peak_0db": ([0, 1 / q, 0], den),
        "rbj_notch": ([1, 0, 1], den),
        "rbj_peaking": ([1, a / q, 1], [1, 1 / (a * q), 1]),
        "rbj_low_shelf": ([a, a * np.sqrt(a) / q, a * a], [a, np.sqrt(a) / q, 1]),
        "rbj_high_shelf": ([a * a, a * np.sqrt(a) / q, a], [1, np.sqrt(a) / q, a]),
    }
    b_s, a_s = prototypes[name]
    return _bilinear_prewarped(b_s, a_s, fs, f)


def butterworth(high, fs, f):
    return signal.butter(2, f, btype="highpass" if high else "lowpass", fs=fs)


def orfanidis(notch, fs, f, q):
    return (signal.iirnotch if notch else signal.iirpeak)(f, q, fs=fs)


def chebyshev(high, fs, f, ripple_db, gain_db=0.0):
    b, a = signal.cheby1(2, ripple_db, f, btype="highpass" if high else "lowpass", fs=fs)
    return b * 10 ** (gain_db / 20), a
