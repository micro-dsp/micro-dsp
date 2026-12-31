# Validation

This document describes the Python validation in `validation/`: what it checks, how it works, how to run it, and how to
judge the result. It checks micro-dsp a second time, in another language and by another route. The C++ tests in `test/`
compare each function with a plain C++ version ([TESTS.md](TESTS.md)). The validation compares the library's designs
with formulas written separately in Python, in mpmath at 50 digits, from the published sources named in each formula's
comment. Those formulas are in turn checked against SciPy.

## Running the validation

```sh
validation/run.sh
```

It needs python3 (3.11 or later) with `venv`, and g++ with C++20 support (`$CXX` names another compiler). The first run
makes a Python environment in `validation/.venv` and installs the packages of `requirements.txt` into it (mpmath, numpy,
SciPy and pytest, each at a pinned version). Where links cannot be made, such as `/mnt/d` in WSL on Windows,
`MICRO_DSP_VENV=<folder>` puts the environment in another folder. Any arguments are passed to pytest, for example
`validation/run.sh -s` to print the measured differences, or `validation/run.sh tests/test_scipy.py` to run one file.

A run takes under a minute.

## What it checks

| File | What it checks |
|---|---|
| `tests/test_formulas.py` | Each formula in `reference/recipes.py` has the properties its source states: the gain at DC, at Nyquist and at the centre frequency, the 3 dB edges of a band, that a boost and a cut of the same size cancel, and that the filter is stable. The properties are exact identities of the formulas, so they are held to 1e-30. |
| `tests/test_scipy.py` | Each formula agrees with the filter SciPy designs by a different route (the analog prototype and the bilinear transform, `scipy.signal.butter`, `iirnotch`, `iirpeak` and `cheby1`), to 1e-13 on each coefficient. SciPy works in double precision, so this is the limit of the comparison. |
| `tests/test_dac_filters.py` | `design_biquad()` equals the formula that [ADDING_A_DAC.md](ADDING_A_DAC.md) lists, for every `FilterType` of every DAC profile (except `PEAKING_EQ_ANALOG_MATCHED`, which is checked with the formulas), at 32, 44.1, 48, 88.2, 96 and 192 kHz, 4 frequencies, 6 gains and 3 values of Q (29,808 designs). Each coefficient is within 1e-12 of the formula's, relative to the larger of 1 and its value. Each of the sums b0 + b1 + b2 and 1 + a1 + a2, which set a low filter's response, is within 1e-12 of its own size plus 1e-15 times the larger of 1 and that side's largest coefficient, the rounding of that coefficient that stays in a sum near 0. An impossible input must give the flat biquad. The Linkwitz transform is held to the same limits, and `all_pass_frequency_from_delay()` to 1e-9. |
| `tests/test_library_functions.py` | The design code of every formula (the library's `FilterFormula`, which `design_biquad()` reaches) equals its published formula, to the same limits and with the flat biquad and `ok` false for an impossible input. `PEAKING_ANALOG_MATCHED` is held to what defines it: 0 dB at DC, the set gain at the frequency, and at Nyquist the gain of the analog RBJ peak. `design_gain_biquad()`, `db_to_linear()`, `q_from_octaves()` and `bandwidth_hz_from_octaves()` are held to 1e-13 relative, `to_fixed_word()` word for word, and `calculate_gain_db()` to 1e-6 dB against 20 log10 of the product of the biquads' |H|. |
| `tests/test_packing.py` | `pack_biquad()` writes the bytes worked out separately in Python from the rule in [FILTERS.md](FILTERS.md#fixed-point), byte for byte, in every biquad format: every `FilterType` of the DAC's profile at 48, 88.2 and 96 kHz, from 5 Hz to 20 kHz, -24 to +24 dB and Q 0.6 to 20 (19,788 biquads). It also returns the same `numerator_scale`, and `ok` false for the same filters. A coefficient within 1e-6 of a step from half way between two fixed point values can round either way in double precision, so either is accepted there. |

## How it works

`library_driver.cpp` is a C++ program that calls the library over each grid and prints the results as JSON. The first
check that needs them builds it against the `include/` and `src/` of this checkout, runs it in a temporary folder, and
removes the folder when the run ends. Nothing is kept between runs, so the validation always checks the code that is in
the checkout.

The folder `reference/` holds the Python side:

| File | What it holds |
|---|---|
| `recipes.py` | the published formulas, in mpmath at 50 digits: the RBJ cookbook, Orfanidis, Zolzer, Mitra, Linkwitz and Chebyshev |
| `profiles.py` | the formula and Q each DAC profile uses for each `FilterType` |
| `packing.py` | the biquad formats and the fixed point rule, in mpmath, which give the bytes of a biquad |
| `response.py` | the frequency response and poles of a biquad, in mpmath |
| `scipy_designs.py` | the same filters made with SciPy |
| `library.py` | builds and runs `library_driver.cpp` |

A DAC profile follows the formula that matches the manufacturer's tuning software, which can be a variation of the
published formula. The variation is named in the formula's comment in `recipes.py`.

## Judging the result

The run ends with a line from pytest and has exit status 0 only when every check passes:

```
591 passed in 38.10s
```

A run passes when it prints `passed` with no `failed` or `error` in the line. A dot is printed for each check that
passes, and an `F` for each that fails.

When a check fails, pytest prints its name, such as `test_dac_filters.py::test_library_equals_the_rule[TREBLE_SHELF-STANDARD]`,
and the first ten failing designs. Each failing design shows its inputs (profile, filter, sample rate, frequency, gain,
Q), the library's five coefficients and the formula's, to 12 digits. Compare them as follows:

- **Only the last digits differ.** The difference is rounding in the library's double precision arithmetic. The
  limit of 1e-12 is just above the worst difference measured (at 1e-13 four of the shelf checks fail), so a new failure
  is a real change. Measure it with `-s` before deciding to loosen a limit.
- **The coefficients differ in their first digits.** The library no longer designs the filter its formula describes. This
  is a fault in the library unless the change was meant, in which case the formula and the documents change with it.
- **A design that should be flat is not, or the other way round.** The library's handling of an impossible input changed
  (see [FILTERS.md](FILTERS.md#impossible-inputs)).
- **`test_formulas.py` or `test_scipy.py` fails.** The fault is in the formulas of `reference/recipes.py`, not in the
  library, because these two files do not use the library.
- **The build fails.** g++ did not compile `library_driver.cpp`; the message is the compiler's. A header or function that
  the library no longer has is the usual cause.

With `-s`, `test_packing.py` prints how many biquads were packed, and how many of them were scaled down, returned `ok`
false or had a coefficient half way between two values. Two checks print the largest differences they measured:
`test_scipy.py` prints `worst` (the largest coefficient difference from SciPy, which must stay below 1e-13) and
`test_library_functions.py` prints the largest `calculate_gain_db()` difference (which must stay below 1e-6 dB).
