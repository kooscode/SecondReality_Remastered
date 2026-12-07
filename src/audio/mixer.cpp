// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The mixer (mixer.hpp). Each output frame of a voice reads eight samples around its position, weighted by a Kaiser-
// windowed sinc chosen from 512 phases of the position's fraction, so a sound at any pitch is resampled without the
// grit of linear interpolation's images; the eight products are summed with SSE, which the console's Pentium III has.
// Gains and the envelope move in straight lines from frame to frame. Positions are 32.32 fixed point; a voice renders
// in runs between the events that change its course (its sample's end or loop, the end of a ramp), so the inner loop
// has no tests.

#include "audio/mixer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <xmmintrin.h>

namespace audio {

namespace {

// --- The interpolator

constexpr int TAPS = 8;
constexpr int PHASE_BITS = 9;
constexpr int PHASES = 1 << PHASE_BITS;
// The sinc's cut-off as a share of the sound's Nyquist frequency: a little below it, so the window's slope stays under it.
constexpr double CUTOFF = 0.92;
constexpr double KAISER_BETA = 7.0;

// The zeroth-order modified Bessel function of the first kind, for the Kaiser window.
double BesselI0(double x)
{
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < 30; k++) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }
    return sum;
}

// The eight weights of each phase, for the samples at -3 to +4 from the position; each phase sums to 1.
struct Kernel {
    alignas(16) std::array<std::array<float, TAPS>, PHASES> weights;

    Kernel()
    {
        for (int phase = 0; phase < PHASES; phase++) {
            double fraction = static_cast<double>(phase) / PHASES;
            std::array<double, TAPS> tap{};
            double sum = 0.0;
            for (int index = 0; index < TAPS; index++) {
                double x = static_cast<double>(index - (TAPS / 2 - 1)) - fraction;
                double sinc = x == 0.0 ? 1.0 : std::sin(std::numbers::pi * CUTOFF * x) / (std::numbers::pi * CUTOFF * x);
                double ratio = x / (TAPS / 2.0);
                double window = std::fabs(ratio) >= 1.0 ? 0.0 : BesselI0(KAISER_BETA * std::sqrt(1.0 - ratio * ratio)) / BesselI0(KAISER_BETA);
                tap[index] = sinc * window;
                sum += tap[index];
            }
            for (int index = 0; index < TAPS; index++)
                weights[phase][index] = static_cast<float>(tap[index] / sum);
        }
    }
};

const Kernel &GetKernel()
{
    static const Kernel kernel;
    return kernel;
}

constexpr uint64_t ONE = uint64_t{1} << 32;

uint64_t ToFixed(double value)
{
    return value <= 0.0 ? 0 : static_cast<uint64_t>(std::llround(value * static_cast<double>(ONE)));
}

}  // namespace

// --- Sounds

Sound MakeSound(const int16_t *samples, uint32_t length, bool looped, uint32_t loopStart, uint32_t loopEnd)
{
    Sound sound;
    sound.looped = looped && loopEnd > loopStart && loopEnd <= length;
    sound.loopStart = sound.looped ? loopStart : 0;
    sound.loopEnd = sound.looped ? loopEnd : 0;
    uint32_t played = sound.looped ? loopEnd : length;
    sound.length = length;
    sound.samples.assign(SOUND_PADDING_BEFORE + played + SOUND_PADDING_AFTER, 0.0f);
    for (uint32_t index = 0; index < played; index++)
        sound.samples[SOUND_PADDING_BEFORE + index] = static_cast<float>(samples[index]) / 32768.0f;
    if (sound.looped) {
        uint32_t loopLength = loopEnd - loopStart;
        for (uint32_t index = 0; index < SOUND_PADDING_AFTER; index++)
            sound.samples[SOUND_PADDING_BEFORE + played + index] = sound.samples[SOUND_PADDING_BEFORE + loopStart + index % loopLength];
    }
    return sound;
}

// --- Voices

Mixer::Mixer()
{
    (void)GetKernel();
}

Mixer::Voice *Mixer::Find(VoiceId voice)
{
    if (voice < 0)
        return nullptr;
    Voice &found = voices[static_cast<size_t>(voice % VOICE_COUNT)];
    if (!found.active || found.generation != static_cast<uint32_t>(voice / VOICE_COUNT))
        return nullptr;
    return &found;
}

const Mixer::Voice *Mixer::Find(VoiceId voice) const
{
    return const_cast<Mixer *>(this)->Find(voice);
}

VoiceId Mixer::StartVoice(const Sound &sound, double offset, double step, float left, float right, Envelope envelope, Bus bus)
{
    // A free voice, else the quietest one that is fading out.
    int chosen = -1;
    for (int index = 0; index < VOICE_COUNT && chosen < 0; index++) {
        if (!voices[index].active)
            chosen = index;
    }
    for (int index = 0; index < VOICE_COUNT && chosen < 0; index++) {
        if (voices[index].releasing)
            chosen = index;
    }
    if (chosen < 0)
        return NO_VOICE;
    Voice &voice = voices[static_cast<size_t>(chosen)];
    uint32_t generation = (voice.generation + 1) % (0x7FFFFFFF / VOICE_COUNT);
    voice = Voice{};
    voice.active = true;
    voice.generation = generation;
    voice.sound = &sound;
    voice.bus = bus;
    voice.position = ToFixed(offset);
    voice.step = ToFixed(step);
    voice.left = left;
    voice.right = right;
    voice.leftTarget = left;
    voice.rightTarget = right;
    voice.releaseFrames = envelope.releaseFrames;
    if (envelope.attackFrames == 0) {
        voice.envelope = 1.0f;
    } else {
        voice.envelopeStep = 1.0f / static_cast<float>(envelope.attackFrames);
        voice.envelopeFrames = envelope.attackFrames;
    }
    return static_cast<VoiceId>(generation) * VOICE_COUNT + chosen;
}

void Mixer::SetStep(VoiceId voice, double step)
{
    Voice *found = Find(voice);
    if (found != nullptr)
        found->step = ToFixed(step);
}

void Mixer::SetGains(VoiceId voice, float left, float right, uint32_t rampFrames)
{
    Voice *found = Find(voice);
    if (found == nullptr)
        return;
    found->leftTarget = left;
    found->rightTarget = right;
    found->gainRampFrames = rampFrames;
    if (rampFrames == 0) {
        found->left = left;
        found->right = right;
    }
}

void Mixer::SwitchSound(VoiceId voice, const Sound &sound, double offset)
{
    Voice *found = Find(voice);
    if (found == nullptr)
        return;
    found->sound = &sound;
    found->position = ToFixed(offset);
}

void Mixer::ReleaseVoice(VoiceId voice)
{
    Voice *found = Find(voice);
    if (found == nullptr || found->releasing)
        return;
    found->releasing = true;
    if (found->releaseFrames == 0) {
        found->active = false;
        return;
    }
    found->envelopeStep = -found->envelope / static_cast<float>(found->releaseFrames);
    found->envelopeFrames = found->releaseFrames;
}

void Mixer::ReleaseAll(uint32_t releaseFrames)
{
    for (Voice &voice : voices) {
        if (!voice.active)
            continue;
        voice.releasing = true;
        voice.envelopeStep = -voice.envelope / static_cast<float>(std::max(releaseFrames, 1u));
        voice.envelopeFrames = std::max(releaseFrames, 1u);
    }
}

bool Mixer::IsPlaying(VoiceId voice) const
{
    return Find(voice) != nullptr;
}

// --- Rendering

void Mixer::RenderVoice(Voice &voice, float *output, int frames)
{
    const Kernel &kernel = GetKernel();
    while (frames > 0) {
        const Sound &sound = *voice.sound;
        uint32_t end = sound.looped ? sound.loopEnd : sound.length;
        while (voice.position >> 32 >= end) {
            if (!sound.looped) {
                voice.active = false;
                return;
            }
            voice.position -= static_cast<uint64_t>(sound.loopEnd - sound.loopStart) << 32;
        }
        // The run: up to the sample's end and the end of a ramp, whichever comes first.
        uint64_t run = static_cast<uint64_t>(frames);
        if (voice.step != 0)
            run = std::min(run, ((static_cast<uint64_t>(end) << 32) - voice.position + voice.step - 1) / voice.step);
        if (voice.gainRampFrames > 0)
            run = std::min<uint64_t>(run, voice.gainRampFrames);
        if (voice.envelopeFrames > 0)
            run = std::min<uint64_t>(run, voice.envelopeFrames);
        int count = static_cast<int>(run);
        float leftStep = 0.0f;
        float rightStep = 0.0f;
        if (voice.gainRampFrames > 0) {
            leftStep = (voice.leftTarget - voice.left) / static_cast<float>(voice.gainRampFrames);
            rightStep = (voice.rightTarget - voice.right) / static_cast<float>(voice.gainRampFrames);
        }
        float envelopeStep = voice.envelopeFrames > 0 ? voice.envelopeStep : 0.0f;

        const float *samples = sound.samples.data();
        uint64_t position = voice.position;
        uint64_t step = voice.step;
        float left = voice.left;
        float right = voice.right;
        float envelope = voice.envelope;
        for (int frame = 0; frame < count; frame++) {
            const float *at = samples + (position >> 32);
            const float *weights = kernel.weights[(position >> (32 - PHASE_BITS)) & (PHASES - 1)].data();
            __m128 sum = _mm_add_ps(_mm_mul_ps(_mm_loadu_ps(at), _mm_load_ps(weights)), _mm_mul_ps(_mm_loadu_ps(at + 4), _mm_load_ps(weights + 4)));
            sum = _mm_add_ps(sum, _mm_movehl_ps(sum, sum));
            sum = _mm_add_ss(sum, _mm_shuffle_ps(sum, sum, 1));
            float value = _mm_cvtss_f32(sum) * envelope;
            output[0] += value * left;
            output[1] += value * right;
            output += 2;
            left += leftStep;
            right += rightStep;
            envelope += envelopeStep;
            position += step;
        }
        voice.position = position;
        voice.left = left;
        voice.right = right;
        voice.envelope = envelope;
        frames -= count;

        if (voice.gainRampFrames > 0) {
            voice.gainRampFrames -= static_cast<uint32_t>(count);
            if (voice.gainRampFrames == 0) {
                voice.left = voice.leftTarget;
                voice.right = voice.rightTarget;
            }
        }
        if (voice.envelopeFrames > 0) {
            voice.envelopeFrames -= static_cast<uint32_t>(count);
            if (voice.envelopeFrames == 0) {
                if (voice.releasing) {
                    voice.active = false;
                    return;
                }
                voice.envelope = 1.0f;
            }
        }
    }
}

void Mixer::Render(std::array<float *, BUS_COUNT> buses, int frames)
{
    for (Voice &voice : voices) {
        if (voice.active)
            RenderVoice(voice, buses[static_cast<size_t>(voice.bus)], frames);
    }
}

}  // namespace audio
