// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The score (score.cpp): the 1993 music file's two Scream Tracker 3 modules, Skaven's and Purple Motion's, played row by
// row and tick by tick as the port's player (third_party/second_reality_port/src/core/music.cpp) plays them, so every
// note starts on the same sample as in the 1993 demo; the notes sound through the mixer (mixer.hpp) with the
// instruments' remastered settings and sounds (instruments.hpp). Runs on the console and on the PC alike.

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "audio/instruments.hpp"
#include "audio/mixer.hpp"

namespace audio {

// The first frame at or after seconds of the score, at SAMPLE_RATE.
[[nodiscard]] uint64_t SecondsToFrame(double seconds);

class Score {
public:
    // Reads REALITY.FC and the instruments' new sounds from the data folder; false when the music file is missing or
    // not as expected.
    [[nodiscard]] bool Load();

    // Starts module (0 Skaven, 1 Purple Motion) at order from the next frame rendered. The first start is the score's
    // frame 0.
    void PlayModule(int module, int order);

    // Starts module at order on the score's frame scoreFrame (counted from its first start), or on the next frame
    // rendered once that has passed: scheduled before it is due, the start lands on its exact sample.
    void ScheduleModule(int module, int order, uint64_t scoreFrame);

    // The global volume from the next frame rendered: 0 to 64, as the 1993 player's.
    void SetVolume(int volume);

    // Renders frames into each bus's interleaved stereo buffer (overwritten), at SAMPLE_RATE.
    void Render(std::array<float *, BUS_COUNT> buses, int frames);

    // Frames rendered so far, and the frame of the first module's start (NOT_STARTED before it).
    [[nodiscard]] uint64_t GetFramesRendered() const;
    [[nodiscard]] uint64_t GetStartFrame() const;
    static constexpr uint64_t NOT_STARTED = ~uint64_t{0};

    // A note that starts a sound, for the tests that compare the score with the 1993 player.
    struct NoteStart {
        uint64_t frame;
        uint8_t channel;
        uint8_t instrument;
        uint32_t offset;
    };
    // Starts recording every note start into notes (null stops).
    void RecordNotes(std::vector<NoteStart> *notes);

private:
    static constexpr int MAX_CHANNELS = 32;

    struct Sample {
        uint32_t length = 0;
        uint32_t loopStart = 0;
        uint32_t loopEnd = 0;
        bool looped = false;
        int volume = 0;
        uint32_t c2Speed = 8363;
        Sound sound;              // the 1993 sample
        InstrumentSound playing;  // how it sounds: the 1993 sample or its replacement, and its mix
    };

    struct Cell {
        uint8_t note;
        uint8_t instrument;
        uint8_t volume;
        uint8_t command;
        uint8_t info;
    };

    struct Module {
        bool loaded = false;
        int orderCount = 0;
        int instrumentCount = 0;
        int patternCount = 0;
        uint16_t flags = 0;
        uint16_t trackerVersion = 0;
        uint8_t initialSpeed = 6;
        uint8_t initialTempo = 125;
        uint8_t masterVolume = 0x30;
        bool stereo = true;
        std::array<uint8_t, 32> channelSettings{};
        std::array<uint8_t, 256> orders{};
        std::vector<Sample> samples;
        std::vector<Cell> cells;  // patternCount x 64 rows x 32 channels
    };

    struct Channel {
        bool enabled = false;
        int pan = 8;  // 0 to 15
        const Sample *sample = nullptr;
        int instrument = 0;  // 1-based, the last one given
        bool playing = false;
        double position = 0.0;  // in the 1993 sample, as the 1993 player kept it (whether it has ended)
        double step = 0.0;
        int volume = 0;
        int outputVolume = 0;  // after tremolo and tremor; -1: volume
        int period = 0;
        int outputPeriod = 0;
        int portamentoTarget = 0;
        int portamentoSpeed = 0;
        int lastInfo = 0;
        int vibratoSpeed = 0;
        int vibratoDepth = 0;
        int vibratoPosition = 0;
        int vibratoWave = 0;
        int tremoloPosition = 0;
        int tremoloWave = 0;
        int tremorCount = 0;
        bool tremorOn = true;
        int retriggerCount = 0;
        int offsetMemory = 0;
        int note = 255;
        Cell current{};
        int delayTick = -1;
        int cutTick = -1;
        int loopStartRow = 0;
        int loopCount = 0;
        bool reachedEnd = false;  // the note ended at its 1993 sample's end
        VoiceId voice = NO_VOICE;
        const Sample *voiceSample = nullptr;  // the sample the voice plays
        bool voiceStarting = false;           // the voice has not sounded yet
    };

    enum class CommandType : uint8_t {
        PLAY,
        VOLUME,
    };

    struct Command {
        CommandType type;
        int module;  // or the volume
        int order;
        bool scheduled;
        uint64_t scoreFrame;  // when scheduled
    };

    bool LoadModule(Module &module, const uint8_t *data, uint32_t size, int moduleIndex);
    [[nodiscard]] uint64_t GetCommandFrame(const Command &command) const;
    void ApplyCommands();

    // The 1993 player.
    void StartSong(int module, int order);
    void ResetChannels();
    void NextOrder();
    void Trigger(Channel &channel, int offset);
    void VolumeSlide(Channel &channel, int info, bool firstTick);
    void ProcessCell(Channel &channel, const Cell &cell);
    void EffectTick(Channel &channel);
    void ProcessRow();
    void AdvanceRow();
    void Tick();
    [[nodiscard]] int WaveValue(int wave, int position);

    // The sound.
    void StartVoice(Channel &channel);
    void UpdateVoice(Channel &channel);
    void AdvanceChannels(int frames);

    std::array<Module, 2> modules;
    Mixer mixer;

    std::mutex commandLock;
    std::vector<Command> commands;
    int volumeSetting = 64;

    Module *module = nullptr;
    bool songPlaying = false;
    int order = 0;
    int row = 0;
    int pattern = 0;
    int tick = 0;
    int speed = 6;
    int tempo = 125;
    int globalVolume = 64;
    int framesLeftInTick = 0;
    int breakOrder = -1;
    int breakRow = -1;
    int patternDelay = 0;
    int patternDelayCount = 0;
    std::array<Channel, MAX_CHANNELS> channels;
    uint32_t randomState = 1;

    std::atomic<uint64_t> framesRendered{0};
    std::atomic<uint64_t> startFrame{NOT_STARTED};
    std::vector<NoteStart> *recordedNotes = nullptr;
};

}  // namespace audio
