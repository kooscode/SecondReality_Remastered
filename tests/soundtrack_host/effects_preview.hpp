// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// A preview on the PC of the APU effects the console puts on the score (src/audio/effect_settings.hpp): a feedback-delay-
// network reverb shaped by the I3DL2 settings, peaking equalisers (the Audio EQ Cookbook's) and a feed-forward compressor. The console's DSP sounds similar, not the same: this is for listening to the
// mix on a PC and for the tests' level checks.

#pragma once

#include <array>
#include <vector>

#include "audio/effect_settings.hpp"

namespace test {

class EffectsPreview {
public:
    EffectsPreview();

    // Mixes frames of the dry and wet buses (interleaved stereo) into output (interleaved stereo), with the effects.
    void Process(const float *dry, const float *wet, float *output, int frames);

private:
    struct Biquad {
        float b0 = 1.0f;
        float b1 = 0.0f;
        float b2 = 0.0f;
        float a1 = 0.0f;
        float a2 = 0.0f;
        std::array<float, 2> x1{};
        std::array<float, 2> x2{};
        std::array<float, 2> y1{};
        std::array<float, 2> y2{};
    };

    struct DelayLine {
        std::vector<float> buffer;
        size_t at = 0;
        float feedback = 0.0f;
        float damping = 0.0f;  // one-pole low-pass coefficient for the high frequencies' faster decay
        float lowPassed = 0.0f;
    };

    static Biquad MakePeaking(const audio::EqualizerBand &band);
    static void Filter(Biquad &filter, float &left, float &right);
    void Reverb(float inputLeft, float inputRight, float &outputLeft, float &outputRight);

    std::array<Biquad, audio::REVERB_EQUALIZER.size()> reverbEqualizer;
    std::array<Biquad, audio::MASTER_EQUALIZER.size()> masterEqualizer;
    std::array<DelayLine, 8> lines;
    std::vector<float> preDelay;
    size_t preDelayAt = 0;
    std::array<size_t, 6> reflectionTaps{};
    float reflectionsLevel = 0.0f;
    float reverbLevel = 0.0f;
    float compressorEnvelope = 0.0f;
    float attackCoefficient = 0.0f;
    float releaseCoefficient = 0.0f;
};

}  // namespace test
