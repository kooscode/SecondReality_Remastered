// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The soundtrack (soundtrack.hpp). A thread renders the score (score.hpp) ahead into a ring of buffers, 1024 frames of
// each bus at a time; two stream voices of the APU play them, the dry bus and the wet one, each sending its own share to
// the DSP's I3DL2 reverb, and the master chain equalises and compresses the whole mix (effect_settings.hpp).
//
// A stream voice holds two buffers: when one has played, its callback (in the APU's DPC) queues the next. Both voices
// play the same stretch of the score in the same slot: the first callback to reach a slot decides what it plays, the
// next ready stretch or, when the thread is late, silence, and the other voice follows the decision. The clock is the
// dry voice's: the first frame of the stretch it plays, and the wall clock since that stretch began.

#include "audio/soundtrack.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <xodk.hpp>

#include "audio/effect_settings.hpp"
#include "audio/score.hpp"

namespace audio {

namespace {

namespace apu = xodk::audio::apu;

constexpr uint32_t BUFFER_FRAMES = 1024;
constexpr uint32_t BUFFER_BYTES = BUFFER_FRAMES * 4;
// The stretches rendered ahead: 128 ms, room for the thread to wait behind a long frame.
constexpr int ENTRY_COUNT = 6;
constexpr int SILENCE = -1;

Score score;

// Whether the sound plays, and the wall clock's start when it does not.
bool soundOpen = false;
bool clockStarted = false;
Uint64 wallStartNanoseconds = 0;

// --- The stretches of mixed sound

enum class EntryState : uint32_t {
    FREE,     // the thread may render into it
    READY,    // rendered, waiting for its slot
    PLAYING,  // queued on the voices until both have played it
};

struct Entry {
    std::array<int16_t *, BUS_COUNT> samples{};  // contiguous, write-combined: the APU reads them
    std::atomic<EntryState> state{EntryState::FREE};
    std::atomic<uint64_t> firstFrame{0};  // the score's output frame of its first sample
    int busesPlayed = 0;                  // the DPC's count of the voices done with it
};

std::array<Entry, ENTRY_COUNT> entries;
int16_t *silence = nullptr;

// --- The voices (their state changes in the APU's DPC)

struct Output {
    apu::Voice voice{};
    size_t bus = 0;
    uint32_t nextSlot = 0;
    std::array<apu::Buffer, 4> buffers{};  // the buffers of the last slots, kept until played
    std::array<int, 4> slotEntries{};      // what each played: an entry, or SILENCE
};

std::array<Output, BUS_COUNT> outputs;

// What each slot plays, decided by the first voice to reach it.
struct SlotDecision {
    uint32_t slot = ~0u;
    int entry = SILENCE;
};

std::array<SlotDecision, 8> decisions;
int nextEntryToPlay = 0;
std::atomic<uint32_t> lateSlots{0};

// The clock, written in the DPC and read by the demo: the frame of the score's output the dry voice plays from, since
// when, and whether it plays music (a late slot's silence holds the clock). A sequence count, odd while the DPC
// writes, lets a reader see the three together.
std::atomic<uint32_t> clockSequence{0};
std::atomic<uint64_t> heardFrame{0};
std::atomic<uint64_t> heardSinceNanoseconds{0};
std::atomic<bool> heardIsMusic{false};
uint64_t lastMusicEnd = 0;
// The clock's last answer, so it never goes back.
double lastSeconds = 0.0;

int DecideSlot(uint32_t slot)
{
    SlotDecision &decision = decisions[slot % decisions.size()];
    if (decision.slot == slot)
        return decision.entry;
    int entry = SILENCE;
    Entry &next = entries[static_cast<size_t>(nextEntryToPlay)];
    if (next.state.load() == EntryState::READY) {
        entry = nextEntryToPlay;
        next.busesPlayed = 0;
        next.state = EntryState::PLAYING;
        nextEntryToPlay = (nextEntryToPlay + 1) % ENTRY_COUNT;
    } else if (score.GetStartFrame() != Score::NOT_STARTED) {
        lateSlots++;
    }
    decision.slot = slot;
    decision.entry = entry;
    return entry;
}

void QueueNext(Output &output)
{
    uint32_t slot = output.nextSlot++;
    int entry = DecideSlot(slot);
    output.slotEntries[slot % 4] = entry;
    apu::Buffer &buffer = output.buffers[slot % 4];
    buffer = apu::Buffer{entry == SILENCE ? silence : entries[static_cast<size_t>(entry)].samples[output.bus], BUFFER_BYTES};
    (void)apu::QueueBuffer(output.voice, buffer);
}

// Runs in the APU's DPC when one of a voice's buffers has played: the next one is already playing; this queues the one
// after it.
void OnBufferPlayed(apu::Voice *, void *context)
{
    Output &output = *static_cast<Output *>(context);
    uint32_t finished = output.nextSlot - 2;
    int finishedEntry = output.slotEntries[finished % 4];
    if (output.bus == static_cast<size_t>(Bus::DRY)) {
        if (finishedEntry != SILENCE)
            lastMusicEnd = entries[static_cast<size_t>(finishedEntry)].firstFrame.load() + BUFFER_FRAMES;
        int playing = output.slotEntries[(finished + 1) % 4];
        clockSequence++;
        heardIsMusic = playing != SILENCE;
        heardFrame = playing != SILENCE ? entries[static_cast<size_t>(playing)].firstFrame.load() : lastMusicEnd;
        heardSinceNanoseconds = SDL_GetTicksNS();
        clockSequence++;
    }
    if (finishedEntry != SILENCE) {
        Entry &entry = entries[static_cast<size_t>(finishedEntry)];
        if (++entry.busesPlayed == BUS_COUNT)
            entry.state = EntryState::FREE;
    }
    QueueNext(output);
}

// --- The mixing thread

// Converts a bus's frames to the voices' 16-bit samples.
void Convert(const float *from, int16_t *to)
{
    for (uint32_t index = 0; index < BUFFER_FRAMES * 2; index++) {
        float value = std::clamp(from[index] * 32768.0f, -32768.0f, 32767.0f);
        to[index] = static_cast<int16_t>(std::lrint(value));
    }
}

// Renders each free entry in turn, forever; reports its cost and any late slots every ten seconds of score.
void MixSound()
{
    if (!xodk::runtime::threads::SetCurrentThreadPriority(xodk::runtime::threads::Priority::HIGHEST))
        xodk::debug::output::Print("soundtrack: the mixing thread keeps its priority\n");
    static std::array<float, BUFFER_FRAMES * 2> dry;
    static std::array<float, BUFFER_FRAMES * 2> wet;
    Uint64 frequency = SDL_GetPerformanceFrequency();
    Uint64 busy = 0;
    uint32_t rendered = 0;
    uint32_t reportedLate = 0;
    int next = 0;
    for (;;) {
        Entry &entry = entries[static_cast<size_t>(next)];
        if (entry.state.load() != EntryState::FREE) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        Uint64 begin = SDL_GetPerformanceCounter();
        entry.firstFrame = score.GetFramesRendered();
        score.Render({dry.data(), wet.data()}, BUFFER_FRAMES);
        Convert(dry.data(), entry.samples[static_cast<size_t>(Bus::DRY)]);
        Convert(wet.data(), entry.samples[static_cast<size_t>(Bus::WET)]);
        busy += SDL_GetPerformanceCounter() - begin;
        entry.state = EntryState::READY;
        next = (next + 1) % ENTRY_COUNT;

        if (++rendered * BUFFER_FRAMES >= 10u * SAMPLE_RATE) {
            // Microseconds of mixing for each second of score: a thousandth of it is the share of the CPU in percent.
            double scoreSeconds = static_cast<double>(rendered * BUFFER_FRAMES) / SAMPLE_RATE;
            auto microseconds = static_cast<unsigned long>(static_cast<double>(busy) * 1e6 / static_cast<double>(frequency) / scoreSeconds);
            uint32_t late = lateSlots.load();
            xodk::debug::output::Print("soundtrack: mixing %lu us a second (%lu.%lu %% of the CPU), %lu late buffers\n", microseconds,
                                       microseconds / 10000, microseconds / 1000 % 10, static_cast<unsigned long>(late - reportedLate));
            reportedLate = late;
            busy = 0;
            rendered = 0;
        }
    }
}

// --- The APU's effects

void Check(const char *what, apu::Result result)
{
    if (result != apu::Result::SUCCESS)
        xodk::debug::output::Print("soundtrack: %s: %s\n", what, apu::DescribeResult(result));
}

apu::EffectParameters Equalizer(const EqualizerBand &band)
{
    apu::EffectParameters parameters = apu::DefaultEffectParameters(apu::EffectType::PARAMETRIC_EQUALIZER);
    parameters.equalizer = apu::ParametricEqualizerParameters{band.center, band.bandwidth, band.gain};
    return parameters;
}

// The reverb, its return's equaliser, the master equaliser and compressor, and each voice's reverb send. Without the
// DSP program (xemu without "Use DSP") the calls fail and the mix plays dry.
void SetUpEffects()
{
    apu::I3DL2Reverb reverb{REVERB.room,      REVERB.roomHf, 0.0f,          REVERB.decayTime, REVERB.decayHfRatio, REVERB.reflections,
                            REVERB.reflectionsDelay, REVERB.reverb, REVERB.reverbDelay, REVERB.diffusion, REVERB.density, REVERB.hfReference};
    Check("reverb", apu::SetReverb(reverb));
    for (const EqualizerBand &band : REVERB_EQUALIZER) {
        apu::Effect effect{};
        Check("reverb equaliser", apu::AddEffect(apu::EffectChain::REVERB, Equalizer(band), &effect));
    }
    for (const EqualizerBand &band : MASTER_EQUALIZER) {
        apu::Effect effect{};
        Check("master equaliser", apu::AddEffect(apu::EffectChain::MASTER, Equalizer(band), &effect));
    }
    apu::EffectParameters compressor = apu::DefaultEffectParameters(apu::EffectType::COMPRESSOR);
    compressor.compressor = apu::CompressorParameters{MASTER_COMPRESSOR.gain, MASTER_COMPRESSOR.attack, MASTER_COMPRESSOR.release,
                                                      MASTER_COMPRESSOR.threshold, MASTER_COMPRESSOR.ratio};
    apu::Effect effect{};
    Check("master compressor", apu::AddEffect(apu::EffectChain::MASTER, compressor, &effect));
    for (Output &output : outputs)
        Check("reverb send", apu::SetVoiceSend(output.voice, apu::Send::REVERB, REVERB_SENDS[output.bus]));
}

// The voices, their buffers and the thread.
bool OpenOutput()
{
    apu::Result result = apu::Acquire();
    if (result != apu::Result::SUCCESS) {
        xodk::debug::output::Print("soundtrack: APU: %s\n", apu::DescribeResult(result));
        return false;
    }
    using xodk::runtime::memory::AllocateContiguous;
    using xodk::runtime::memory::CacheMode;
    silence = static_cast<int16_t *>(AllocateContiguous(BUFFER_BYTES, CacheMode::WRITE_COMBINED));
    if (silence == nullptr)
        return false;
    std::memset(silence, 0, BUFFER_BYTES);
    for (Entry &entry : entries) {
        for (int16_t *&samples : entry.samples) {
            samples = static_cast<int16_t *>(AllocateContiguous(BUFFER_BYTES, CacheMode::WRITE_COMBINED));
            if (samples == nullptr)
                return false;
        }
    }
    for (size_t bus = 0; bus < outputs.size(); bus++) {
        Output &output = outputs[bus];
        output.bus = bus;
        result = apu::CreateVoice(output.voice, apu::Format{SAMPLE_RATE, 2, 2, apu::Codec::PCM, apu::VoiceType::STREAM_2D});
        if (result != apu::Result::SUCCESS) {
            xodk::debug::output::Print("soundtrack: voice: %s\n", apu::DescribeResult(result));
            return false;
        }
        apu::SetBufferCallback(output.voice, OnBufferPlayed, &output);
    }
    SetUpEffects();
    // Each voice starts on two slots of silence; the callbacks queue the score's stretches as the thread renders them.
    for (Output &output : outputs) {
        QueueNext(output);
        QueueNext(output);
    }
    std::thread(MixSound).detach();
    for (Output &output : outputs)
        Check("start", apu::StartVoice(output.voice));
    return true;
}

}  // namespace

bool OpenSoundtrack()
{
    if (!score.Load()) {
        xodk::debug::output::Print("soundtrack: REALITY.FC could not be read\n");
        return false;
    }
    soundOpen = OpenOutput();
    xodk::debug::output::Print("soundtrack: score loaded, %lu KB of memory free\n",
                               static_cast<unsigned long>(xodk::runtime::memory::GetAvailableMemoryBytes() / 1024));
    return soundOpen;
}

void PlayModule(int module, int order)
{
    score.PlayModule(module, order);
    if (!clockStarted) {
        clockStarted = true;
        wallStartNanoseconds = SDL_GetTicksNS();
    }
}

void ScheduleModule(int module, int order, double seconds)
{
    score.ScheduleModule(module, order, SecondsToFrame(seconds));
}

void SetVolume(int volume)
{
    score.SetVolume(volume);
}

double GetSoundtrackSeconds()
{
    if (!clockStarted)
        return 0.0;
    if (!soundOpen)
        return static_cast<double>(SDL_GetTicksNS() - wallStartNanoseconds) / 1e9;
    uint64_t frame = 0;
    uint64_t since = 0;
    bool music = false;
    for (;;) {
        uint32_t sequence = clockSequence.load();
        if ((sequence & 1) != 0)
            continue;
        frame = heardFrame.load();
        since = heardSinceNanoseconds.load();
        music = heardIsMusic.load();
        if (clockSequence.load() == sequence)
            break;
    }
    uint64_t start = score.GetStartFrame();
    if (start == Score::NOT_STARTED || frame + BUFFER_FRAMES < start)
        return 0.0;
    double heard = static_cast<double>(frame);
    if (music)
        heard += std::min(static_cast<double>(SDL_GetTicksNS() - since) * SAMPLE_RATE / 1e9, static_cast<double>(BUFFER_FRAMES));
    double seconds = std::max(0.0, (heard - static_cast<double>(start)) / SAMPLE_RATE);
    lastSeconds = std::max(lastSeconds, seconds);
    return lastSeconds;
}

}  // namespace audio
