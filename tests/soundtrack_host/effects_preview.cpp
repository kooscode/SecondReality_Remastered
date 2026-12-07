// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The effects' preview (effects_preview.hpp). The equaliser is the Audio EQ Cookbook's peaking filter (R. Bristow-
// Johnson); the reverb a Householder feedback delay network of eight lines after a few early reflections, each line's
// feedback set for the decay time and its high frequencies damped for the HF ratio.

#include "effects_preview.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace test {

namespace {

constexpr float RATE = static_cast<float>(audio::SAMPLE_RATE);

float MillibelsToGain(int32_t millibels)
{
    return std::pow(10.0f, static_cast<float>(millibels) / 2000.0f);
}

// The delay lines' lengths in samples at 48 kHz: mutually prime, 29 to 61 ms.
constexpr std::array<size_t, 8> LINE_LENGTHS = {1399, 1601, 1867, 2053, 2251, 2447, 2689, 2927};

}  // namespace

// --- Equaliser

EffectsPreview::Biquad EffectsPreview::MakePeaking(const audio::EqualizerBand &band)
{
    float amplitude = std::pow(10.0f, band.gain / 40.0f);
    float omega = 2.0f * std::numbers::pi_v<float> * band.center / RATE;
    float octaves = band.bandwidth / 12.0f;
    float alpha = std::sin(omega) * std::sinh(std::log(2.0f) / 2.0f * octaves * omega / std::sin(omega));
    float a0 = 1.0f + alpha / amplitude;
    Biquad filter;
    filter.b0 = (1.0f + alpha * amplitude) / a0;
    filter.b1 = -2.0f * std::cos(omega) / a0;
    filter.b2 = (1.0f - alpha * amplitude) / a0;
    filter.a1 = -2.0f * std::cos(omega) / a0;
    filter.a2 = (1.0f - alpha / amplitude) / a0;
    return filter;
}

void EffectsPreview::Filter(Biquad &filter, float &left, float &right)
{
    std::array<float *, 2> sides = {&left, &right};
    for (size_t side = 0; side < 2; side++) {
        float x = *sides[side];
        float y = filter.b0 * x + filter.b1 * filter.x1[side] + filter.b2 * filter.x2[side] - filter.a1 * filter.y1[side] - filter.a2 * filter.y2[side];
        filter.x2[side] = filter.x1[side];
        filter.x1[side] = x;
        filter.y2[side] = filter.y1[side];
        filter.y1[side] = y;
        *sides[side] = y;
    }
}

// --- Reverb

EffectsPreview::EffectsPreview()
{
    const audio::ReverbSettings &settings = audio::REVERB;
    for (size_t index = 0; index < lines.size(); index++) {
        DelayLine &line = lines[index];
        line.buffer.assign(LINE_LENGTHS[index], 0.0f);
        float seconds = static_cast<float>(LINE_LENGTHS[index]) / RATE;
        line.feedback = std::pow(10.0f, -3.0f * seconds / settings.decayTime);
        // The high frequencies decay in decayTime * decayHfRatio: a low-pass in the loop takes the difference.
        float highFeedback = std::pow(10.0f, -3.0f * seconds / (settings.decayTime * settings.decayHfRatio));
        line.damping = std::clamp(1.0f - highFeedback / line.feedback, 0.0f, 0.95f);
    }
    preDelay.assign(static_cast<size_t>((settings.reflectionsDelay + settings.reverbDelay) * RATE) + 1, 0.0f);
    size_t first = static_cast<size_t>(settings.reflectionsDelay * RATE);
    for (size_t index = 0; index < reflectionTaps.size(); index++)
        reflectionTaps[index] = std::min(first + index * 157, preDelay.size() - 1);
    float room = MillibelsToGain(settings.room);
    reflectionsLevel = room * MillibelsToGain(settings.reflections) / std::sqrt(static_cast<float>(reflectionTaps.size()));
    reverbLevel = room * MillibelsToGain(settings.reverb) * 0.5f;
    for (size_t index = 0; index < reverbEqualizer.size(); index++)
        reverbEqualizer[index] = MakePeaking(audio::REVERB_EQUALIZER[index]);
    for (size_t index = 0; index < masterEqualizer.size(); index++)
        masterEqualizer[index] = MakePeaking(audio::MASTER_EQUALIZER[index]);
    attackCoefficient = std::exp(-1.0f / (audio::MASTER_COMPRESSOR.attack * 0.001f * RATE));
    releaseCoefficient = std::exp(-1.0f / (audio::MASTER_COMPRESSOR.release * 0.001f * RATE));
}

void EffectsPreview::Reverb(float inputLeft, float inputRight, float &outputLeft, float &outputRight)
{
    float input = 0.5f * (inputLeft + inputRight);
    preDelay[preDelayAt] = input;
    auto delayed = [&](size_t samples) {
        return preDelay[(preDelayAt + preDelay.size() - samples) % preDelay.size()];
    };
    float reflectionsLeft = 0.0f;
    float reflectionsRight = 0.0f;
    for (size_t index = 0; index < reflectionTaps.size(); index++) {
        float tap = delayed(reflectionTaps[index]);
        if (index % 2 == 0)
            reflectionsLeft += tap;
        else
            reflectionsRight += tap;
    }
    float late = delayed(preDelay.size() - 1);
    preDelayAt = (preDelayAt + 1) % preDelay.size();

    // The network: each line's output, damped, mixed by a Householder matrix (x - 2/N * sum) and fed back with the input.
    std::array<float, 8> outputs{};
    float sum = 0.0f;
    for (size_t index = 0; index < lines.size(); index++) {
        DelayLine &line = lines[index];
        float value = line.buffer[line.at];
        line.lowPassed += (value - line.lowPassed) * (1.0f - line.damping);
        outputs[index] = line.lowPassed;
        sum += outputs[index];
    }
    float mix = sum * 2.0f / static_cast<float>(lines.size());
    float left = 0.0f;
    float right = 0.0f;
    for (size_t index = 0; index < lines.size(); index++) {
        DelayLine &line = lines[index];
        line.buffer[line.at] = (outputs[index] - mix) * line.feedback + late;
        line.at = (line.at + 1) % line.buffer.size();
        if (index % 2 == 0)
            left += outputs[index];
        else
            right += outputs[index];
    }
    outputLeft = reflectionsLeft * reflectionsLevel + left * reverbLevel;
    outputRight = reflectionsRight * reflectionsLevel + right * reverbLevel;
}

// --- The chain

void EffectsPreview::Process(const float *dry, const float *wet, float *output, int frames)
{
    const audio::CompressorSettings &compressor = audio::MASTER_COMPRESSOR;
    float makeUp = std::pow(10.0f, compressor.gain / 20.0f);
    for (int frame = 0; frame < frames; frame++) {
        float sendLeft = dry[0] * audio::REVERB_SENDS[0] + wet[0] * audio::REVERB_SENDS[1];
        float sendRight = dry[1] * audio::REVERB_SENDS[0] + wet[1] * audio::REVERB_SENDS[1];
        float reverbLeft = 0.0f;
        float reverbRight = 0.0f;
        Reverb(sendLeft, sendRight, reverbLeft, reverbRight);
        for (Biquad &filter : reverbEqualizer)
            Filter(filter, reverbLeft, reverbRight);
        float left = dry[0] + wet[0] + reverbLeft;
        float right = dry[1] + wet[1] + reverbRight;
        for (Biquad &filter : masterEqualizer)
            Filter(filter, left, right);

        // The compressor follows the louder side's level in decibels.
        float level = std::max(std::fabs(left), std::fabs(right));
        float coefficient = level > compressorEnvelope ? attackCoefficient : releaseCoefficient;
        compressorEnvelope = level + (compressorEnvelope - level) * coefficient;
        float decibels = 20.0f * std::log10(std::max(compressorEnvelope, 1e-6f));
        float reduction = decibels > compressor.threshold ? (decibels - compressor.threshold) * (1.0f - 1.0f / compressor.ratio) : 0.0f;
        float gain = std::pow(10.0f, -reduction / 20.0f) * makeUp;
        output[0] = left * gain;
        output[1] = right * gain;
        dry += 2;
        wet += 2;
        output += 2;
    }
}

}  // namespace test
