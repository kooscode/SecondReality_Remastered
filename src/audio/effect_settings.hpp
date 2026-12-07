// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The APU effects on the score, as numbers: soundtrack.cpp gives them to the console's DSP (XODK's effects API, whose
// reverb parameters follow the I3DL2 guideline), and tests/soundtrack_host previews them on the PC. A large
// hall that the strings and leads sing into while the drums and bass stay close; a master equaliser for warmth and a
// little air, and a gentle compressor that glues the mix and lifts its level.

#pragma once

#include <array>
#include <cstdint>

#include "audio/mixer.hpp"

namespace audio {

// Each bus's send into the reverb (dry, wet).
inline constexpr std::array<float, BUS_COUNT> REVERB_SENDS = {0.12f, 0.42f};

// The reverb, in the I3DL2 guideline's units (levels in millibels, times in seconds).
struct ReverbSettings {
    int32_t room;
    int32_t roomHf;
    float decayTime;
    float decayHfRatio;
    int32_t reflections;
    float reflectionsDelay;
    int32_t reverb;
    float reverbDelay;
    float diffusion;
    float density;
    float hfReference;
};

inline constexpr ReverbSettings REVERB = {-900, -700, 2.3f, 0.62f, -1500, 0.022f, -500, 0.034f, 100.0f, 100.0f, 5000.0f};

// One band of a parametric equaliser: its centre (Hz), width (semitones) and gain (dB).
struct EqualizerBand {
    float center;
    float bandwidth;
    float gain;
};

// On the reverb's return: less of its low end, so it does not cloud the bass.
inline constexpr std::array<EqualizerBand, 1> REVERB_EQUALIZER = {EqualizerBand{110.0f, 24.0f, -10.0f}};

// On the whole mix: weight in the low end, less boxiness, a little presence and air.
inline constexpr std::array<EqualizerBand, 3> MASTER_EQUALIZER = {EqualizerBand{60.0f, 12.0f, 2.5f}, EqualizerBand{330.0f, 12.0f, -2.0f},
                                                                  EqualizerBand{9000.0f, 24.0f, 1.5f}};

// The master compressor: gain after it (dB), attack and release (ms), threshold (dB) and ratio.
struct CompressorSettings {
    float gain;
    float attack;
    float release;
    float threshold;
    float ratio;
};

inline constexpr CompressorSettings MASTER_COMPRESSOR = {4.0f, 5.0f, 250.0f, -18.0f, 2.5f};

}  // namespace audio
