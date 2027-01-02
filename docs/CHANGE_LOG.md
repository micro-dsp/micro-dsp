# Changes

This document lists what changed in each release of micro-dsp that needs a change in the code of a caller, and what was
added. The newest release is first. The release's own documents ([API.md](API.md), [API_MAP.md](API_MAP.md)) describe
the interface as it is and do not mention earlier names.

## Next release (from 0.5.1)

A caller's code builds and gives the same results without a change.

- `TI_PCM512X_PROFILE` and `TI_PCM512X_EQ_FORMAT`: the biquads of the TI PCM5121 and PCM5122's fixed audio processing
  flow, with the filter choices and the biquad format of the TLV320AIC3204
  ([ADDING_A_DAC.md](ADDING_A_DAC.md#ti-pcm512x-pcm5121-pcm5122)). The C handles are `micro_dsp_ti_pcm512x_profile` and
  `micro_dsp_ti_pcm512x_eq_format`, and the build option is `MICRO_DSP_WITH_PROFILE_TI_PCM512X`.

## 0.5.1 (from 0.5.0)

Documents only: the code is the same as in 0.5.0, apart from the version number.

- The TLV320AIC3xxx profile is checked against 24 bit exports of the manufacturer's tuning software; the documents said
  16 bit.
- The reason for double precision is given for each DAC family ([README](../README.md)).

## 0.5.0 (from 0.4.2)

Every design and every packed byte is the same as in 0.4.2. A caller's code needs a change only where it uses one of the
names in the table, or stores filter types as numbers:

| 0.4.2 | 0.5.0 |
|---|---|
| `FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED`, `MICRO_DSP_FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED`, `MICRO_DSP_WITH_PEAKING_EQ_ANALOG_MATCHED` | removed; `FILTER_TYPE_PEAKING_EQ` is the RBJ peak with the same gain and Q |
| the enumeration values from `FILTER_TYPE_BASS_SHELF` (4) to `FILTER_TYPE_ALL_PASS_2` (23) | each is one lower: 3 to 22 |
| `DacProfile::name` | removed: leave it out of a profile of your own |
| `DacProfile::q_linkwitz_riley` | removed: Linkwitz-Riley is Q 0.5 on every profile |
| `BiquadFormat::chip_family`, `BiquadFormat::processing_block` | removed: a format of your own starts with its integer bits |
| `const auto [biquad, ok] = design_biquad(...)` | a third name: `const auto [biquad, ok, validated]` |
| `FormatConstants::big_endian`, `FormatConstants::full_scale` | `BiquadFormat::endian`, `BiquadFormat::scale` |

Added:

- `DesignResult::validated`, and `validated` in `micro_dsp_design_result`: whether the design is confirmed against its
  primary source: the manufacturer's tuning software for a DAC's profile, the published formulas for
  `STANDARD_PROFILE`, the gain biquad and the Linkwitz transform ([validated](API.md#validated)).
  `DacProfile::validated_types` holds the filter types, and `filter_type_mask()` or
  `all_filter_types_except()` makes its value.
- The TAS58xx's Variable Q low and high pass are confirmed by exports ([ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tas58xx-tas5805m-tas5825m)).
- How to define a DAC in your own project ([ADDING_A_DAC.md](ADDING_A_DAC.md#a-dac-defined-in-your-own-project)).

## 0.4.2 (from 0.4.1)

A caller's code builds and gives the same results without a change. A firmware that defines
`MICRO_DSP_WITH_FORMAT_TI_TAS58XX_EQ` names the format in the call instead, to keep `pack_biquad()` as small as in 0.4.1.

- `TI_AIC3XXX_PROFILE` and `TI_AIC32X4_EQ_FORMAT`: the TI TLV320AIC3204 codec's DAC biquads
  ([ADDING_A_DAC.md](ADDING_A_DAC.md#ti-tlv320aic3xxx-tlv320aic3204)), with the C handles
  `micro_dsp_ti_aic3xxx_profile` and `micro_dsp_ti_aic32x4_eq_format`, and the build option
  `MICRO_DSP_WITH_PROFILE_TI_AIC3XXX`.
- `pack_biquad<TI_TAS58XX_EQ_FORMAT>(biquad, bytes)`: the biquad format named in the call, for each built-in format. The
  bytes are the same and the code is smaller ([pack_biquad](API.md#pack_biquad)). It replaces the build options
  `MICRO_DSP_WITH_FORMAT_TI_TAS58XX_EQ` and `MICRO_DSP_WITH_FORMAT_TI_TAS57XX_EQ`, which now have no effect.
- A build that selects its filter types without `EQUALIZER_BY_BANDWIDTH` also leaves out the conversion of a bandwidth to
  a Q, about 300 bytes.
- The Python validation checks the bytes that `pack_biquad()` writes in every biquad format
  ([VALIDATION.md](VALIDATION.md#what-it-checks)).

## 0.4.1 (from 0.4.0)

No change is needed in a caller's code.

- An ESP-IDF build needs ESP-IDF 5.5.4 or later; 0.4.0 needed 6.1.
- The new build option `MICRO_DSP_WITH_FORMAT_TI_TAS58XX_EQ` builds `pack_biquad()` for the TAS58xx EQ format only,
  which is smaller. `MICRO_DSP_WITH_FORMAT_TI_TAS57XX_EQ` keeps every format where a firmware also holds a
  component for the TAS57xx ([build options](API.md#build-options)).

## 0.4.0 (from 0.3.0)

The two all pass filter types are named all pass, the common term; their designs and enumeration values are unchanged:

| 0.3.0 | 0.4.0 |
|---|---|
| `FILTER_TYPE_PHASE_SHIFT_1`, `MICRO_DSP_FILTER_TYPE_PHASE_SHIFT_1` | `FILTER_TYPE_ALL_PASS_1`, `MICRO_DSP_FILTER_TYPE_ALL_PASS_1` |
| `FILTER_TYPE_PHASE_SHIFT_2`, `MICRO_DSP_FILTER_TYPE_PHASE_SHIFT_2` | `FILTER_TYPE_ALL_PASS_2`, `MICRO_DSP_FILTER_TYPE_ALL_PASS_2` |
| `MICRO_DSP_WITH_PHASE_SHIFT_1`, `MICRO_DSP_WITH_PHASE_SHIFT_2` | `MICRO_DSP_WITH_ALL_PASS_1`, `MICRO_DSP_WITH_ALL_PASS_2` |

## 0.3.0 (from 0.1.0)

0.1.0 was the first release, and this entry is everything that changed since it. The tables give the 0.1.0 name or
signature on the left and its replacement on the right. The C twins change in the same way: each C name is the C++ name
with the prefix `micro_dsp_` (and a C enumeration value is the C++ one in capitals with the prefix `MICRO_DSP_`).

### Building

- The library needs C++20. 0.1.0 needed C++17: `cxx_std_20` in `CMakeLists.txt`, `-std=gnu++20` for PlatformIO.
- An ESP-IDF build needs ESP-IDF 6.1 or later (`idf: ">=6.1"` in `idf_component.yml`); 0.1.0 named no version.
- `include/micro_dsp_biquad.h` is a new header: the `Biquad` and `FilterSettings` types that C and C++ share. The list
  of sources to build is the same.
- The build options select filter types and profiles, not formulas:

| 0.1.0 | 0.3.0 |
|---|---|
| `MICRO_DSP_SELECTED_FORMULAS` | `MICRO_DSP_SELECTED_FILTER_TYPES` |
| `MICRO_DSP_WITH_<FILTER_FORMULA>`, for example `MICRO_DSP_WITH_EQUALIZER` | `MICRO_DSP_WITH_<FILTER_TYPE>`, for example `MICRO_DSP_WITH_EQUALIZER_BY_Q` |
| none | `MICRO_DSP_SELECTED_PROFILES` with `MICRO_DSP_WITH_PROFILE_<PROFILE>`, for example `MICRO_DSP_WITH_PROFILE_TI_TAS58XX`: the build holds only the formulas the selected filter types use on the selected profiles |

### Designing a biquad

One function, `design_biquad(sample_rate, dac, type, frequency, settings)`, replaces `design_formula_biquad()` and
`design_dac_biquad()`. One enumeration, `FilterType`, replaces `FilterFormula` and `DacFilter`. A filter's values other
than its frequency are in a `FilterSettings` (`gain_db`, `q`, `bandwidth_hz`, `ripple_db`: [API.md](API.md#filtersettings)).
Each filter type takes one width: a Q (`q`), a bandwidth in Hz (`bandwidth_hz`), or none, and giving both gives `ok` false.
The profile picks the formula, so a request that named a formula in 0.1.0 names a filter type and a profile now.

| 0.1.0 `DacFilter` | 0.3.0 |
|---|---|
| `FLAT` | not a filter type: `FLAT_BIQUAD` |
| `EQ_Q` | `FILTER_TYPE_EQUALIZER_BY_Q`, with `q` |
| `EQ_BANDWIDTH_HZ` (the bandwidth in Hz passed as `q`) | `FILTER_TYPE_EQUALIZER_BY_BANDWIDTH`, with `bandwidth_hz` |
| `LOW_PASS`, `HIGH_PASS` | `FILTER_TYPE_VARIABLE_Q_LOW_PASS_2`, `FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2`, with `q` |
| `NOTCH`, `BAND_PASS`, `PHASE_SHIFT_2` (a Q) | the same filter types, with `bandwidth_hz` = frequency / Q |
| `PEAKING_EQ`, `LOW_SHELF`, `HIGH_SHELF`, `BASS_SHELF`, `TREBLE_SHELF`, `BUTTERWORTH_*_PASS_1`, `BUTTERWORTH_*_PASS_2`, `LINKWITZ_RILEY_*_PASS_2`, `BESSEL_*_PASS_2`, `CHEBYSHEV_*_PASS_2`, `PHASE_SHIFT_1` | the same names, with the prefix `FILTER_TYPE_` |

| 0.1.0 `FilterFormula` | 0.3.0 |
|---|---|
| `ALL_PASS` | not a filter type: `FLAT_BIQUAD` |
| `EQUALIZER` | `FILTER_TYPE_EQUALIZER_BY_Q` with `TI_TAS58XX_PROFILE` |
| `PEAKING` | `FILTER_TYPE_PEAKING_EQ` |
| `PEAKING_3DB_FROM_PEAK` | `FILTER_TYPE_EQUALIZER_BY_Q` with `TI_TAS57XX_PROFILE` |
| `PEAKING_ANALOG_MATCHED` (added after 0.1.0) | `FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED` |
| `BASS_SHELF`, `TREBLE_SHELF` | the same filter types, with `TI_TAS58XX_PROFILE` (the shelf rule `BEYOND_6DB`) |
| `LOW_SHELF`, `HIGH_SHELF` | the same filter types |
| `LOW_PASS_FIRST_ORDER`, `HIGH_PASS_FIRST_ORDER` | `FILTER_TYPE_BUTTERWORTH_LOW_PASS_1`, `FILTER_TYPE_BUTTERWORTH_HIGH_PASS_1` |
| `LOW_PASS`, `HIGH_PASS` | `FILTER_TYPE_VARIABLE_Q_LOW_PASS_2`, `FILTER_TYPE_VARIABLE_Q_HIGH_PASS_2` |
| `LOW_PASS_CHEBYSHEV`, `HIGH_PASS_CHEBYSHEV` | `FILTER_TYPE_CHEBYSHEV_LOW_PASS_2`, `FILTER_TYPE_CHEBYSHEV_HIGH_PASS_2` |
| `NOTCH`, `BAND_PASS`, `PHASE_SHIFT` (Mitra) | `FILTER_TYPE_NOTCH`, `FILTER_TYPE_BAND_PASS`, `FILTER_TYPE_PHASE_SHIFT_2` with `TI_TAS58XX_PROFILE`, and `bandwidth_hz` = frequency / Q |
| `NOTCH_RBJ`, `BAND_PASS_RBJ`, `PHASE_SHIFT_RBJ` | the same filter types with `STANDARD_PROFILE`, and `bandwidth_hz` = frequency / Q |
| `ALL_PASS_FIRST_ORDER` | `FILTER_TYPE_PHASE_SHIFT_1` |

The profile's fields are renamed, and a field is added: `eq_q` is `equalizer_by_q`, `eq_bandwidth` is
`equalizer_by_bandwidth`, `band` is `band_formula`, and `PeakFormula` is `EqualizerFormula`. `bandwidth_to_q`,
`shelf_rule` and the three fixed Qs are unchanged. `ALL_PASS_BIQUAD` is `FLAT_BIQUAD`. The C twin of `FLAT_BIQUAD` is the
constant `micro_dsp_flat_biquad`.

### Functions and types

| 0.1.0 | 0.3.0 |
|---|---|
| `design_formula_biquad`, `design_dac_biquad` | `design_biquad` ([Designing a biquad](#designing-a-biquad)) |
| `gain_biquad` | `design_gain_biquad` |
| `linkwitz_transform` | `design_linkwitz_transform` |
| `all_pass_frequency_for_delay` | `all_pass_frequency_from_delay` |
| `magnitude_db`, `chain_magnitude_db` | `calculate_gain_db`, one function: it takes a list of biquads, and an overload takes one biquad |
| `chain_peak_db` | `search_peak_gain_db` (it has no `steps_per_octave` argument: the sweep is always 24 steps to the octave) |
| `ChainPeak` | `PeakResult` (adds `ok`) |
| `to_fixed_biquad`, `FixedBiquad`, `FixedCoefficients` | removed: use `pack_biquad`, which writes the bytes the DSP reads |
| `to_fixed_value` | `to_fixed_word` (what it returns is the word a register holds; the arguments and results are the same) |
| `q_from_prewarped_bandwidth` | removed: `design_biquad` converts the bandwidth of `FILTER_TYPE_EQUALIZER_BY_BANDWIDTH` by the profile's rule |
| `micro_dsp::VERSION` | removed: use `MICRO_DSP_VERSION` |
| `micro_dsp_packed_biquad_bytes` (C) | removed: use `MICRO_DSP_MAX_PACKED_BIQUAD_BYTES` |
| `STANDARD`, `TI_TAS58XX`, `TI_TAS57XX` | `STANDARD_PROFILE`, `TI_TAS58XX_PROFILE`, `TI_TAS57XX_PROFILE` |
| `TI_TAS58XX_EQ`, `TI_TAS57XX_EQ`, `TI_TAS57XX_BASS_ENHANCER` | `TI_TAS58XX_EQ_FORMAT`, `TI_TAS57XX_EQ_FORMAT`, `TI_TAS57XX_BASS_ENHANCER_FORMAT` |
| `micro_dsp_standard`, `micro_dsp_ti_tas58xx`, `micro_dsp_ti_tas57xx` | `micro_dsp_standard_profile`, `micro_dsp_ti_tas58xx_profile`, `micro_dsp_ti_tas57xx_profile` |
| `micro_dsp_ti_tas58xx_eq`, `micro_dsp_ti_tas57xx_eq`, `micro_dsp_ti_tas57xx_bass_enhancer` | `micro_dsp_ti_tas58xx_eq_format`, `micro_dsp_ti_tas57xx_eq_format`, `micro_dsp_ti_tas57xx_bass_enhancer_format` |
| `micro_dsp_design_formula_biquad`, `micro_dsp_design_dac_biquad` (C) | `micro_dsp_design_biquad`, which takes the settings as a pointer to a `micro_dsp_filter_settings` (a NULL pointer gives `ok` false; a NULL profile is `STANDARD_PROFILE`) |

### Enumeration values

Every enumeration value now starts with its enumeration's name, because platform headers define common names as
macros. For example:

| 0.1.0 | 0.3.0 |
|---|---|
| `DacFilter::EQ_Q`, `FilterFormula::EQUALIZER` | `FilterType::FILTER_TYPE_EQUALIZER_BY_Q` ([Designing a biquad](#designing-a-biquad)) |
| `DacFilter::BUTTERWORTH_LOW_PASS_1` | `FilterType::FILTER_TYPE_BUTTERWORTH_LOW_PASS_1` |
| `Coefficient::COEFF_B0` | `Coefficient::COEFFICIENT_B0` |
| `Endian::BIG` | `Endian::ENDIAN_BIG` |
| `Padding::NONE` | `Padding::PADDING_NONE` |
| `Scale::POWER_OF_TWO`, `Scale::FULL_SCALE` | `Scale::SCALE_POWER_OF_TWO`, `Scale::SCALE_FULL_SCALE` |
| `Overflow::SCALE_NUMERATOR` | `Overflow::OVERFLOW_SCALE_NUMERATOR` |
| `ASign::STANDARD`, `ASign::NEGATED` | `ASign::A_SIGN_STANDARD`, `ASign::A_SIGN_NEGATED` |
| `PeakFormula::RBJ`, `BandwidthToQ::F_OVER_BW`, `BandFormula::MITRA`, `ShelfRule::HALF_GAIN` | `EqualizerFormula::EQUALIZER_FORMULA_RBJ`, `BANDWIDTH_TO_Q_F_OVER_BW`, `BAND_FORMULA_MITRA`, `SHELF_RULE_HALF_GAIN` |
| `MICRO_DSP_FULL_SCALE` (C) | `MICRO_DSP_SCALE_FULL_SCALE` |
| `MICRO_DSP_A_STANDARD`, `MICRO_DSP_A_NEGATED` (C) | `MICRO_DSP_A_SIGN_STANDARD`, `MICRO_DSP_A_SIGN_NEGATED` (C) |

The numeric values of `FilterType` follow the table of [API.md](API.md#filtertype), in groups by what the filters do.
Code that stored a number must use the names instead.

### Arguments and results

Every function takes its arguments in one order: the sample rate first, then the target (the DAC profile or the biquad
format), then what is designed, converted, measured or packed and its values, then inputs that are rarely needed, and
last the output buffer. The design functions return `DesignResult` (`biquad` and `ok`), the peak search returns
`PeakResult` (`gain_db`, `frequency` and `ok`), and `pack_biquad` returns `PackResult` (`numerator_scale`,
`bytes_written` and `ok`; 0.1.0 had `ok`, `numerator_scale` and `bytes`). The three result types are `[[nodiscard]]`.

| 0.1.0 | 0.3.0 |
|---|---|
| `design_formula_biquad(formula, sample_rate, frequency, gain_db, q, ripple_db = 0.5, form = ASign::STANDARD)`, `design_dac_biquad(filter, sample_rate, frequency, gain_db, q, dac = STANDARD, ripple_db = 0.5)` | `design_biquad(sample_rate, dac, type, frequency, settings)`: the profile is always passed, and there is no sign argument |
| `bandwidth_hz_from_octaves(frequency, octaves)` | `bandwidth_hz_from_octaves(octaves, center_frequency)` |
| `q_from_octaves(octaves, sample_rate, frequency)` | `q_from_octaves(sample_rate, octaves, center_frequency)` |
| `all_pass_frequency_for_delay(delay_seconds)` | `all_pass_frequency_from_delay(sample_rate, delay_seconds, at_frequency = 0)` |
| `linkwitz_transform(f0, q0, fp, qp, sample_rate)` | `design_linkwitz_transform(sample_rate, f0, q0, fp, qp)` |
| `magnitude_db(biquad, frequency, sample_rate)`, `chain_magnitude_db(biquads, count, frequency, sample_rate)` | `calculate_gain_db(sample_rate, biquad, frequency)`, `calculate_gain_db(sample_rate, biquads, frequency)` |
| `chain_peak_db(biquads, count, sample_rate, f_start, f_stop, steps_per_octave = 24)` | `search_peak_gain_db(sample_rate, biquads, f_start, f_stop)` |
| `pack_biquad(format, biquad, out, form = ASign::STANDARD)` with `uint8_t *out` | `pack_biquad(format, biquad, out)`, or `pack_biquad(format, biquad, form, out)` with the sign; `out` is a `std::span<uint8_t>` |
| `micro_dsp_pack_biquad(format, biquad, out, out_size, form)` (C) | `micro_dsp_pack_biquad(format, biquad, form, out, out_size)` |
| `micro_dsp_calculate_gain_db`, `micro_dsp_search_peak_gain_db`: the list then the sample rate | the sample rate first, then the list and its count |

### Behaviour

- Every design function says whether its input was possible: an impossible input gives `ok` false with the flat
  biquad.
- `design_biquad` gives `ok` false when both `q` and `bandwidth_hz` are given, for every filter type, and when the width
  the filter type takes is not a finite number above 0. The gain and the ripple must be finite on every call.
- `design_biquad` gives `ok` false for a filter type that is not built, and for a formula that a profile needs and the
  build leaves out.
- `design_biquad` gives `ok` false for a profile whose choices are not values of their enumerations.
- `search_peak_gain_db` gives `ok` false for a biquad that is not stable or not finite, and for a start frequency below
  1 Hz. It sweeps 24 steps to the octave and refines each peak by a golden-section search.
- `calculate_gain_db` gives "not a number" for a coefficient that is not finite, and keeps the gain of a list at or
  above -200 dB.
- `all_pass_frequency_from_delay` gives the frequency of the 1st order all pass, which is designed by the bilinear
  transform, so its phase is that of the delay at the frequency. `at_frequency` chooses the frequency at which the
  phase is matched, and with 0 it is matched at DC.
- A `BiquadFormat`'s `multiply_by` factors are each +-2^k with k from -8 to 8 (0.1.0 allowed -60 to 60).

### Added

- `FilterType::FILTER_TYPE_PEAKING_EQ_ANALOG_MATCHED`: a peak with the response of the analog peak up to Nyquist.
- `FilterSettings`, the plain data that holds a filter's settings.
- `peak_search_fits`.
- `search_peak_gain_db()`'s `along` argument (default false): the highest level along the list, at its input or after
  any biquad. `micro_dsp_search_peak_gain_db()` takes it as its last argument, always passed.
- The tests in `test/` and the Python validation in `validation/`.
- The documents [API_MAP.md](API_MAP.md), [TESTS.md](TESTS.md), [VALIDATION.md](VALIDATION.md) and this one.

## 0.1.0

The first release.
