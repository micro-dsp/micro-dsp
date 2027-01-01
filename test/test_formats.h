// SPDX-License-Identifier: MIT
// Copyright (c) 2026 mrtoy-me

// The formats test/format_constants.cpp and test/pack_reference.cpp check: the built-in ones, and others that cover
// every byte order, padding, scale and overflow rule, with other lengths, factors and write orders.
#pragma once

#include "micro_dsp_formats.h"

namespace test_formats {

using namespace micro_dsp;

inline constexpr Coefficient ORDER_A[5] = {Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
                                           Coefficient::COEFFICIENT_B2, Coefficient::COEFFICIENT_A1,
                                           Coefficient::COEFFICIENT_A2};
inline constexpr Coefficient ORDER_B[5] = {Coefficient::COEFFICIENT_A1, Coefficient::COEFFICIENT_A2,
                                           Coefficient::COEFFICIENT_B0, Coefficient::COEFFICIENT_B1,
                                           Coefficient::COEFFICIENT_B2};

inline constexpr BiquadFormat FORMATS[] = {
    TI_TAS58XX_EQ_FORMAT,
    TI_TAS57XX_EQ_FORMAT,
    TI_TAS57XX_BASS_ENHANCER_FORMAT,
    TI_AIC32X4_EQ_FORMAT,
    BiquadFormat{2, 14, Scale::SCALE_POWER_OF_TWO, 2, Padding::PADDING_NONE, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, 1, 1}, ORDER_A},
    BiquadFormat{3, 21, Scale::SCALE_POWER_OF_TWO, 4, Padding::PADDING_BEFORE, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_STRICT, Biquad{1, 1, 1, -1, -1}, ORDER_B},
    BiquadFormat{4, 20, Scale::SCALE_FULL_SCALE, 8, Padding::PADDING_AFTER, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{.25, 4, .5, -.5, 2}, ORDER_B},
    BiquadFormat{1, 31, Scale::SCALE_POWER_OF_TWO, 4, Padding::PADDING_NONE, Endian::ENDIAN_BIG,
                 Overflow::OVERFLOW_STRICT, Biquad{-1, -.5, -1, .5, 2}, ORDER_A},
    BiquadFormat{16, 16, Scale::SCALE_FULL_SCALE, 4, Padding::PADDING_NONE, Endian::ENDIAN_BIG,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, 1, 1, -.5, -1}, ORDER_A},
    BiquadFormat{1, 15, Scale::SCALE_FULL_SCALE, 3, Padding::PADDING_BEFORE, Endian::ENDIAN_BIG,
                 Overflow::OVERFLOW_STRICT, Biquad{1, 1, 1, -1, -1}, ORDER_A},
    BiquadFormat{8, 24, Scale::SCALE_POWER_OF_TWO, 5, Padding::PADDING_AFTER, Endian::ENDIAN_LITTLE,
                 Overflow::OVERFLOW_SCALE_NUMERATOR, Biquad{1, -1, 1, 1, -1}, ORDER_B},
};

}  // namespace test_formats
