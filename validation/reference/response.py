# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""Frequency response and poles of raw coefficients (b0, b1, b2, a0, a1, a2), in mpmath."""

from mpmath import mp, mpf


def response(raw, w):
    """H(e^jw) for w in rad/sample."""
    b0, b1, b2, a0, a1, a2 = raw
    z1 = mp.expj(-mpf(w))
    z2 = z1 * z1
    return (b0 + b1 * z1 + b2 * z2) / (a0 + a1 * z1 + a2 * z2)


def magnitude(raw, w):
    return abs(response(raw, w))


def poles(raw):
    """Roots of a0 z^2 + a1 z + a2."""
    _, _, _, a0, a1, a2 = raw
    return mp.polyroots([a2, a1, a0], maxsteps=200, extraprec=200, asc=True)


def is_stable(raw):
    return all(abs(p) < 1 for p in poles(raw))


def w_of(fs, f):
    return 2 * mp.pi * mpf(f) / mpf(fs)
