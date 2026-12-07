// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The instruments' settings (instruments.hpp). The WAV form is the RIFF WAVE format: a "fmt " chunk of
// PCM, a "data" chunk, and a "smpl" chunk whose first loop gives the loop's first and last sample.

#include "audio/instruments.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <string>

#include "demo/data_files.hpp"

namespace audio {

namespace {

// --- The table

// An instrument's remastered settings. A replacement file plays at replacementRate (samples a second) when the note is
// C-4, as the 1993 sample plays at its C2SPD, so the 1993 notes give its pitches.
struct InstrumentSettings {
    int module;
    int instrument;
    Bus bus;
    float width;
    float level;
    const char *replacement;  // in the data folder's instruments/, or null
    double replacementRate;
    float attackSeconds;
    float releaseSeconds;
};

// Instruments not listed play their 1993 sample on the wet bus at the channels' pan.
constexpr InstrumentSettings DEFAULT_SETTINGS{-1, -1, Bus::WET, 1.0f, 1.0f, nullptr, 0.0, 0.0f, 0.0f};

// The melodic instruments keep the channels' pan; the bass and the drums come towards the middle, Purple Motion's on the
// dry bus. An instrument the score also plays phase-inverted on the other side at the same moment (Skaven's "$urround"
// copies, 15 to 19 and 29, and Purple Motion's 29 and 30) keeps the full width, so the pair stays a pair. The new
// sounds' levels match the 1993 samples' (their loudness over the first 0.15 to 0.6 s, the bass's sustain), a little
// less for the brighter cymbal; their rates make the 1993 notes give the 1993 pitches (the string bass sounds 57.74 Hz
// at C-4; Purple Motion's drums were made as they sound at C-5).
constexpr std::array INSTRUMENT_SETTINGS = {
    // Skaven's module.
    InstrumentSettings{0, 2, Bus::DRY, 0.3f, 1.25f, "string_bass.wav", 47980.0, 0.01f, 0.08f},   // string bass
    InstrumentSettings{0, 3, Bus::WET, 1.0f, 1.6f, "crash.wav", 48000.0, 0.0f, 0.3f},            // big cymbal
    InstrumentSettings{0, 6, Bus::WET, 0.6f, 1.0f, nullptr, 0.0, 0.0f, 0.0f},                    // kettle drum
    InstrumentSettings{0, 10, Bus::WET, 1.0f, 1.45f, "hall_drum.wav", 48000.0, 0.0f, 0.25f},     // hall drum
    InstrumentSettings{0, 11, Bus::WET, 0.5f, 1.0f, "march_snare.wav", 48000.0, 0.0f, 0.08f},    // march snare
    InstrumentSettings{0, 18, Bus::WET, 1.0f, -1.45f, "hall_drum.wav", 48000.0, 0.0f, 0.25f},    // hall drum, inverted
    InstrumentSettings{0, 19, Bus::WET, 1.0f, -1.6f, "crash.wav", 48000.0, 0.0f, 0.3f},          // big cymbal, inverted
    // Purple Motion's module.
    InstrumentSettings{1, 1, Bus::DRY, 0.3f, 1.0f, nullptr, 0.0, 0.0f, 0.0f},                    // boom
    InstrumentSettings{1, 3, Bus::DRY, 0.3f, 1.3f, "snap_snare.wav", 24000.0, 0.0f, 0.05f},      // backbeat snare
    InstrumentSettings{1, 8, Bus::DRY, 0.5f, 1.0f, nullptr, 0.0, 0.0f, 0.0f},                    // low hit
    InstrumentSettings{1, 9, Bus::DRY, 0.5f, 1.0f, nullptr, 0.0, 0.0f, 0.0f},                    // low hit
    InstrumentSettings{1, 11, Bus::DRY, 0.15f, 1.45f, "techno_kick.wav", 24000.0, 0.0f, 0.05f},  // kick
    InstrumentSettings{1, 12, Bus::DRY, 0.3f, 1.0f, nullptr, 0.0, 0.0f, 0.0f},                   // backbeat thump
    InstrumentSettings{1, 28, Bus::DRY, 0.6f, 1.0f, "hi_hat.wav", 48000.0, 0.0f, 0.03f},         // hi-hat
    InstrumentSettings{1, 51, Bus::DRY, 0.3f, 1.0f, nullptr, 0.0, 0.0f, 0.0f},                   // bass
};

// A 1993 sample's notes start within 0.3 ms and stop within 3 ms: short enough to keep their attack, long enough not
// to click.
constexpr float SAMPLE_ATTACK_SECONDS = 0.0003f;
constexpr float SAMPLE_RELEASE_SECONDS = 0.003f;

const InstrumentSettings &FindSettings(int module, int instrument)
{
    for (const InstrumentSettings &settings : INSTRUMENT_SETTINGS) {
        if (settings.module == module && settings.instrument == instrument)
            return settings;
    }
    return DEFAULT_SETTINGS;
}

uint32_t SecondsToFrames(float seconds)
{
    return static_cast<uint32_t>(seconds * static_cast<float>(SAMPLE_RATE) + 0.5f);
}

// The replacements read so far, by file name: each read once, kept for the whole demo.
std::map<std::string, Sound, std::less<>> replacements;

// --- WAV files

uint32_t ReadWord(const uint8_t *bytes)
{
    return static_cast<uint32_t>(bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (bytes[3] << 24));
}

uint16_t ReadHalf(const uint8_t *bytes)
{
    return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
}

}  // namespace

bool ReadReplacementSound(std::string_view name, Sound &sound)
{
    const std::vector<uint8_t> &file = demo::LoadDataFile("instruments\\" + std::string(name));
    if (file.size() < 12 || std::memcmp(file.data(), "RIFF", 4) != 0 || std::memcmp(file.data() + 8, "WAVE", 4) != 0)
        return false;
    const uint8_t *samples = nullptr;
    uint32_t sampleBytes = 0;
    bool pcm16Mono = false;
    bool looped = false;
    uint32_t loopStart = 0;
    uint32_t loopEnd = 0;
    for (size_t at = 12; at + 8 <= file.size();) {
        const uint8_t *chunk = file.data() + at;
        uint32_t bytes = ReadWord(chunk + 4);
        if (bytes > file.size() - at - 8)
            return false;
        if (std::memcmp(chunk, "fmt ", 4) == 0 && bytes >= 16)
            pcm16Mono = ReadHalf(chunk + 8) == 1 && ReadHalf(chunk + 10) == 1 && ReadHalf(chunk + 22) == 16;
        if (std::memcmp(chunk, "data", 4) == 0) {
            samples = chunk + 8;
            sampleBytes = bytes;
        }
        // The sampler chunk: 36 bytes, then loops of 24 bytes each (identifier, type, first sample, last sample, ...).
        if (std::memcmp(chunk, "smpl", 4) == 0 && bytes >= 36 + 24 && ReadWord(chunk + 8 + 28) > 0) {
            looped = true;
            loopStart = ReadWord(chunk + 8 + 36 + 8);
            loopEnd = ReadWord(chunk + 8 + 36 + 12) + 1;
        }
        at += 8 + bytes + (bytes & 1);
    }
    if (samples == nullptr || !pcm16Mono)
        return false;
    uint32_t length = sampleBytes / 2;
    std::vector<int16_t> values(length);
    std::memcpy(values.data(), samples, length * 2);
    sound = MakeSound(values.data(), length, looped, loopStart, std::min(loopEnd, length));
    return true;
}

InstrumentSound GetInstrumentSound(int module, int instrument, const Sound &sound, uint32_t c2Speed)
{
    const InstrumentSettings &settings = FindSettings(module, instrument);
    InstrumentSound result;
    result.sound = &sound;
    result.bus = settings.bus;
    result.width = settings.width;
    result.level = settings.level;
    result.envelope = Envelope{SecondsToFrames(SAMPLE_ATTACK_SECONDS), SecondsToFrames(SAMPLE_RELEASE_SECONDS)};
    if (settings.replacement == nullptr)
        return result;
    auto found = replacements.find(settings.replacement);
    if (found == replacements.end()) {
        Sound replacement;
        if (!ReadReplacementSound(settings.replacement, replacement))
            return result;
        found = replacements.emplace(settings.replacement, std::move(replacement)).first;
    }
    result.sound = &found->second;
    result.rateScale = settings.replacementRate / static_cast<double>(c2Speed);
    result.envelope = Envelope{SecondsToFrames(std::max(settings.attackSeconds, SAMPLE_ATTACK_SECONDS)),
                               SecondsToFrames(std::max(settings.releaseSeconds, SAMPLE_RELEASE_SECONDS))};
    return result;
}

}  // namespace audio
