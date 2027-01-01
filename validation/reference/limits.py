# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""How close a design of the library must be to its formula at 50 digits."""

FLAT = [1, 0, 0, 0, 0]  # the flat biquad, what an impossible input gives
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
