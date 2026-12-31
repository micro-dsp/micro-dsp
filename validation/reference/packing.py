# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""The bytes pack_biquad() writes for a biquad, worked out in 50 digits from the rule in docs/FILTERS.md#fixed-point and
the formats listed in docs/FILTERS.md#biquad-formats, not from the library's code. tests/test_packing.py compares them
with the library's, byte for byte.
"""

from dataclasses import dataclass
from functools import cached_property

from mpmath import mp, mpf

B0, B1, B2, A1, A2 = range(5)
TIE_DISTANCE = mpf("1e-6")  # a value this close to half way between two words can round either way in a double


@dataclass(frozen=True)
class Format:
    """How a processing block stores a biquad. Every format here scales by full scale: the largest number the format
    holds is the largest word."""

    integer_bits: int  # with the sign bit
    fraction_bits: int
    factors: tuple  # b0, b1, b2, a1, a2 are multiplied by these
    write_order: tuple = (B0, B1, B2, A1, A2)
    length: int = 4  # bytes of each coefficient, the number first, then zeros

    @property
    def largest(self):
        return 2 ** (self.integer_bits + self.fraction_bits - 1) - 1

    @cached_property
    def unit(self):
        """The word for 1.0."""
        return mpf(self.largest) / 2 ** (self.integer_bits - 1)

    @property
    def keeps_sums(self):
        """b0, b1 and b2 have one factor, and a1 and a2 the same one or its negative."""
        b0, b1, b2, a1, a2 = self.factors
        return b0 == b1 == b2 and a1 == a2 and abs(a1) == abs(b0)

    def fits(self, word):
        return -self.largest - 1 <= word <= self.largest


FORMATS = {
    "TI_TAS58XX_EQ_FORMAT": Format(5, 27, (1, 1, 1, -1, -1)),
    "TI_TAS57XX_EQ_FORMAT": Format(1, 23, (1, mpf("0.5"), 1, mpf("-0.5"), -1)),
    "TI_TAS57XX_BASS_ENHANCER_FORMAT": Format(1, 23, (mpf("0.5"), mpf("0.25"), mpf("0.5"), mpf("-0.5"), -1),
                                              (A1, A2, B0, B1, B2)),
    "TI_AIC32X4_EQ_FORMAT": Format(1, 23, (1, mpf("0.5"), 1, mpf("-0.5"), -1)),
}


def round_half_away(x):
    word = int(mp.floor(abs(x) + mpf("0.5")))
    return word if x >= 0 else -word


def is_tie(x):
    return abs(x - mp.floor(x) - mpf("0.5")) < TIE_DISTANCE


def pack(form, values):
    """(words, scale, ties) of a0-normalised (b0, b1, b2, a1, a2), standard sign, high precision. words: the five as
    stored, signed, in the order b0, b1, b2, a1, a2. scale: what b0, b1 and b2 were multiplied by to fit, 1 when they
    fit. ties: the coefficients rounded to nearest that are too near half way between two words to be sure of.
    ValueError where pack_biquad() returns ok false."""
    exact = [mpf(value) * factor * form.unit for value, factor in zip(values, form.factors)]
    largest = max(abs(x) for x in exact[:3])
    scale = form.largest / largest if largest > form.largest else mpf(1)
    exact = [x * scale for x in exact[:3]] + exact[3:]
    words = [round_half_away(x) for x in exact]
    if not all(form.fits(word) for word in words):
        raise ValueError("a1 or a2 does not fit the format")
    rounded = (B0, B1, B2, A1, A2)
    if form.keeps_sums:
        rounded = (B0, B2, A2)
        _keep_sums(form, values, scale, words)
    a1, a2 = (words[i] / mpf(form.factors[i]) for i in (A1, A2))
    if not (abs(a2) < form.unit and abs(a1) < form.unit + a2):
        raise ValueError("not stable as written")
    return words, scale, [i for i in rounded if is_tie(exact[i])]


def _keep_sums(form, values, scale, words):
    """a1 makes 1 + a1 + a2 nearest its exact value, then b1 the gain at 0 Hz times that sum as written. A word stays as
    rounded where the new one, or its side's sum, does not fit."""
    b0, b1, b2, a1, a2 = (mpf(value) for value in values)
    b_factor, a_factor = form.factors[B0], form.factors[A1]

    def set_from_sum(index, total, other):
        if form.fits(total) and form.fits(total - other):
            words[index] = total - other

    set_from_sum(A1, round_half_away((a1 + a2) * a_factor * form.unit), words[A2])
    if 1 + a1 + a2 > 0:
        gain = (b0 + b1 + b2) * scale / (1 + a1 + a2)
        written = form.unit + mpf(words[A1] + words[A2]) / a_factor
        set_from_sum(B1, round_half_away(gain * written * b_factor), words[B0] + words[B2])


def to_bytes(form, words):
    """The bytes of the five words, in the order they are written: big endian, the spare bytes after the number."""
    size = (form.integer_bits + form.fraction_bits + 7) // 8
    return b"".join(words[i].to_bytes(size, "big", signed=True) + bytes(form.length - size) for i in form.write_order)
