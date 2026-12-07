// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The soundtrack's mixer (mixer.cpp): voices that play sounds at any pitch through an eight-tap windowed-sinc
// interpolator, with ramped volume and pan (no clicks), an attack and release envelope each, into two stereo buses at
// 48 kHz: a dry one (drums and bass, little reverb) and a wet one (the rest), which the console plays on two APU voices
// with different reverb sends. It runs on the console and on the PC alike (tests/soundtrack_host).

#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace audio {

inline constexpr int SAMPLE_RATE = 48000;

// The samples a sound keeps before its first and after its last (or its loop's end) for the interpolator.
inline constexpr int SOUND_PADDING_BEFORE = 3;
inline constexpr int SOUND_PADDING_AFTER = 8;

// A sound: mono samples (full scale 1) with the interpolator's padding (the loop's start repeated after its end), and
// its loop.
struct Sound {
    std::vector<float> samples;  // SOUND_PADDING_BEFORE, then length samples, then SOUND_PADDING_AFTER
    uint32_t length = 0;
    bool looped = false;
    uint32_t loopStart = 0;
    uint32_t loopEnd = 0;
};

// Makes a sound from 16-bit samples; a loop when loopEnd > loopStart.
[[nodiscard]] Sound MakeSound(const int16_t *samples, uint32_t length, bool looped, uint32_t loopStart, uint32_t loopEnd);

enum class Bus : uint8_t {
    DRY,
    WET,
};

inline constexpr int BUS_COUNT = 2;

// How a voice starts and ends: its attack and release in frames.
struct Envelope {
    uint32_t attackFrames;
    uint32_t releaseFrames;
};

// A voice's handle; NO_VOICE when none.
using VoiceId = int;
inline constexpr VoiceId NO_VOICE = -1;

class Mixer {
public:
    Mixer();

    // Starts sound at sample offset (a fraction of a sample allowed), stepping step samples a frame, with gains left
    // and right (applied from the first frame) and envelope, into bus. NO_VOICE when every voice is busy.
    VoiceId StartVoice(const Sound &sound, double offset, double step, float left, float right, Envelope envelope, Bus bus);

    // The voice's pitch from now on (samples a frame).
    void SetStep(VoiceId voice, double step);

    // Moves the voice's gains to left and right over rampFrames frames.
    void SetGains(VoiceId voice, float left, float right, uint32_t rampFrames);

    // Plays another sound from the same moment (offset), as a tracker does when an instrument changes under a note.
    void SwitchSound(VoiceId voice, const Sound &sound, double offset);

    // Ends the voice over its release.
    void ReleaseVoice(VoiceId voice);

    // Ends every voice over releaseFrames.
    void ReleaseAll(uint32_t releaseFrames);

    [[nodiscard]] bool IsPlaying(VoiceId voice) const;

    // Adds frames of every voice into the buses' interleaved stereo buffers.
    void Render(std::array<float *, BUS_COUNT> buses, int frames);

private:
    static constexpr int VOICE_COUNT = 40;

    struct Voice {
        bool active = false;
        uint32_t generation = 0;  // grows on each start, so a stale handle no longer matches
        const Sound *sound = nullptr;
        Bus bus = Bus::WET;
        uint64_t position = 0;  // 32.32 fixed point, in samples
        uint64_t step = 0;
        float left = 0.0f;
        float right = 0.0f;
        float leftTarget = 0.0f;
        float rightTarget = 0.0f;
        uint32_t gainRampFrames = 0;
        float envelope = 0.0f;
        float envelopeStep = 0.0f;
        uint32_t envelopeFrames = 0;
        uint32_t releaseFrames = 0;
        bool releasing = false;
    };

    Voice *Find(VoiceId voice);
    [[nodiscard]] const Voice *Find(VoiceId voice) const;
    void RenderVoice(Voice &voice, float *output, int frames);

    std::array<Voice, VOICE_COUNT> voices;
};

}  // namespace audio
