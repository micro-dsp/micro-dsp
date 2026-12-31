# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""pack_biquad() against reference/packing.py, byte for byte, in every biquad format: every FilterType of the DAC's
profile over a grid of 5 Hz to 20 kHz, -24 to 24 dB and Q 0.6 to 20 at 48, 88.2 and 96 kHz (library_driver.cpp). The
Python side starts from the filter's settings, not from the library's design.

The one exception is a tie: a coefficient within 1e-6 of a step from half way between two words, which a double can round
either way. The case is then compared again with that coefficient moved to the other side.
"""

import itertools
from collections import Counter, defaultdict
from typing import NamedTuple

import pytest
from mpmath import mpf

from reference import library, packing, profiles


class Case(NamedTuple):
    format: str
    profile: str
    filter: str
    fs: float
    frequency_hz: float
    gain_db: float
    q: float
    ripple_db: float
    ok: bool
    numerator_scale: float
    bytes: str


CASES = defaultdict(list)
for _row in library.outputs()["pack_biquad"]:
    _case = Case(*_row)
    CASES[_case.format, _case.filter].append(_case)
COUNTS = Counter()


def design(case):
    return profiles.design(case.profile, case.filter, case.fs, case.frequency_hz, case.gain_db, mpf(case.q),
                           case.ripple_db)


def with_ties_moved(form, values, scale, ties):
    """The bytes with the ties rounded the other way, in every combination."""
    for sides in itertools.product((-1, 1), repeat=len(ties)):
        moved = list(values)
        for index, side in zip(ties, sides):
            factor = form.factors[index] * form.unit * (scale if index <= packing.B2 else 1)
            moved[index] += side * 2 * packing.TIE_DISTANCE / factor
        yield packing.to_bytes(form, packing.pack(form, moved)[0]).hex()


def difference(case):
    """None when the library's result is the one worked out here, otherwise the text."""
    form, values = packing.FORMATS[case.format], design(case)
    try:
        words, scale, ties = packing.pack(form, values)
    except ValueError as reason:
        COUNTS["ok false"] += 1
        return None if not case.ok and case.bytes == "" else f"{case}: {reason}"
    if not case.ok:
        return f"{case}: expected {words}"
    COUNTS["scaled"] += scale != 1
    if abs(case.numerator_scale - scale) > 1e-12:
        return f"{case}: numerator_scale {scale}"
    if packing.to_bytes(form, words).hex() == case.bytes:
        return None
    if ties and case.bytes in with_ties_moved(form, values, scale, ties):
        COUNTS["ties"] += 1
        return None
    return f"{case}: expected {packing.to_bytes(form, words).hex()}, ties {ties}"


def test_every_format_and_filter_is_in_the_outputs():
    assert set(CASES) == {(form, name) for form in packing.FORMATS for name in profiles.FILTERS}


@pytest.mark.parametrize("form", packing.FORMATS)
@pytest.mark.parametrize("filter_name", profiles.FILTERS)
def test_same_bytes(form, filter_name):
    differ = [text for case in CASES[form, filter_name] if (text := difference(case))]
    assert not differ, f"{len(differ)} differ\n" + "\n".join(differ[:10])


def test_the_sums_are_kept_where_the_factors_allow_it():
    assert [name for name, form in packing.FORMATS.items() if form.keeps_sums] == ["TI_TAS58XX_EQ_FORMAT"]


def test_an_unstable_filter_does_not_pack():
    for form in packing.FORMATS.values():
        with pytest.raises(ValueError):
            packing.pack(form, (1, 0, 0, -2, 1))


def test_report():
    """pytest -s: how many cases took each path."""
    print(f"\n{sum(map(len, CASES.values()))} biquads packed: {COUNTS['scaled']} with a scaled numerator, "
          f"{COUNTS['ok false']} with ok false, {COUNTS['ties']} ties")
