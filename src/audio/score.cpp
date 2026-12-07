// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The score (score.hpp). The modules are read and played as the port's S3M player does (Scream Tracker 3.00's
// behaviour, which both modules were saved with: its fast volume slides and its shared effect memory), tick for tick:
// a tick lasts SAMPLE_RATE * 5 / (tempo * 2) frames, rounded down, as there. Each channel keeps the 1993 sample's
// position as that player did, so a note that would have ended there ends here too (a tone portamento after it starts
// a new note, as it did), whatever its new sound does. What changes is the sound: each note is a mixer voice with the
// instrument's remastered sound, pan and envelope (instruments.hpp).

#include "audio/score.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

#include "demo/data_files.hpp"

namespace audio {

namespace {

constexpr int ROWS = 64;
constexpr int ORDER_SKIP = 254;  // a "+++" order, skipped
constexpr int ORDER_END = 255;   // the end of the song
constexpr int NOTE_OFF = 254;
constexpr int NO_NOTE = 255;

// The S3M effects by letter (A = 1).
constexpr int SET_SPEED = 1;            // A
constexpr int JUMP_TO_ORDER = 2;        // B
constexpr int BREAK_PATTERN = 3;        // C
constexpr int VOLUME_SLIDE = 4;         // D
constexpr int SLIDE_DOWN = 5;           // E
constexpr int SLIDE_UP = 6;             // F
constexpr int TONE_PORTAMENTO = 7;      // G
constexpr int VIBRATO = 8;              // H
constexpr int TREMOR = 9;               // I
constexpr int ARPEGGIO = 10;            // J
constexpr int VIBRATO_VOLUME = 11;      // K
constexpr int PORTAMENTO_VOLUME = 12;   // L
constexpr int SAMPLE_OFFSET = 15;       // O
constexpr int RETRIGGER = 17;           // Q
constexpr int TREMOLO = 18;             // R
constexpr int SPECIAL = 19;             // S
constexpr int SET_TEMPO = 20;           // T
constexpr int FINE_VIBRATO = 21;        // U
constexpr int SET_GLOBAL_VOLUME = 22;   // V

// The break targets beyond an order: a break to the next order (C), and a pattern loop (SBx).
constexpr int BREAK_TO_NEXT_ORDER = -2;
constexpr int BREAK_LOOP = -3;

constexpr std::array<int, 12> NOTE_PERIODS = {1712, 1616, 1524, 1440, 1356, 1280, 1208, 1140, 1076, 1016, 960, 907};
constexpr std::array<uint8_t, 32> SINE = {0,   24,  49,  74,  97,  120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
                                          255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97,  74,  49,  24};

// The Amiga clock the S3M periods count in: a sample plays at PERIOD_CLOCK / period samples a second.
constexpr double PERIOD_CLOCK = 14317056.0;

// The 1993 player's output level for a full-volume note, before the pan, and the remaster's below it: 3 dB of room for
// the reverb's return and the brighter new instruments, which the master compressor's gain takes back.
constexpr float PLAYER_LEVEL = 0.30f;
constexpr float REMASTER_LEVEL = 0.7f;
// Volume changes move over this many frames (1.3 ms).
constexpr uint32_t VOLUME_RAMP_FRAMES = 64;
// The wet bus's sides against its middle: a little wider than the channels' pan, as the melodic instruments sound
// around the centred drums and bass.
constexpr float WET_WIDENING = 1.2f;
// Every voice fades over this many frames when the music stops or a module starts.
constexpr uint32_t STOP_RELEASE_FRAMES = 240;
// The remaster's pan: a channel's 0 to 15 spread as -PAN_SPREAD to PAN_SPREAD (the 1993 player's 3 and 12 become
// -0.6 and 0.6), then placed by an equal-power law whose loudness at 3 and 12 is the 1993 player's (0.8 and 0.2).
constexpr float PAN_LOUDNESS = 0.8246211f;

int NotePeriod(int note, uint32_t c2Speed)
{
    int semitone = std::min(note & 15, 11);
    int octave = note >> 4;
    return static_cast<int>((8363LL * 16 * (NOTE_PERIODS[semitone] >> octave)) / static_cast<int64_t>(c2Speed));
}

void ClampPeriod(int &period)
{
    period = std::clamp(period, 64, 32767);
}

struct Gains {
    float left;
    float right;
};

// A voice's gains for a channel: its volume, the global volume, the module's master volume, the instrument's level and
// the pan.
Gains ChannelGains(int volume, int globalVolume, int masterVolume, int pan, const InstrumentSound &sound, bool stereo)
{
    float level = static_cast<float>(volume) / 64.0f * static_cast<float>(globalVolume) / 64.0f * static_cast<float>(masterVolume & 0x7F) / 48.0f
                  * PLAYER_LEVEL * REMASTER_LEVEL * sound.level;
    float position = stereo ? (static_cast<float>(pan) / 15.0f * 2.0f - 1.0f) : 0.0f;
    position *= sound.width;
    float angle = (position + 1.0f) * std::numbers::pi_v<float> / 4.0f;
    return Gains{level * PAN_LOUDNESS * std::cos(angle), level * PAN_LOUDNESS * std::sin(angle)};
}

}  // namespace

// --- Loading

bool Score::LoadModule(Module &target, const uint8_t *data, uint32_t size, int moduleIndex)
{
    if (size < 0x60 || std::memcmp(data + 0x2C, "SCRM", 4) != 0)
        return false;
    auto half = [&](uint32_t at) {
        return static_cast<uint32_t>(data[at] | (data[at + 1] << 8));
    };
    auto word = [&](uint32_t at) {
        return half(at) | (half(at + 2) << 16);
    };
    target.orderCount = static_cast<int>(half(0x20));
    target.instrumentCount = static_cast<int>(half(0x22));
    target.patternCount = static_cast<int>(half(0x24));
    target.flags = static_cast<uint16_t>(half(0x26));
    target.trackerVersion = static_cast<uint16_t>(half(0x28));
    target.initialSpeed = data[0x31];
    target.initialTempo = data[0x32];
    target.masterVolume = data[0x33];
    target.stereo = (target.masterVolume & 0x80) != 0;
    std::memcpy(target.channelSettings.data(), data + 0x40, 32);
    target.orders.fill(ORDER_END);
    std::memcpy(target.orders.data(), data + 0x60, static_cast<size_t>(std::min(target.orderCount, 256)));
    uint32_t pointers = 0x60 + static_cast<uint32_t>(target.orderCount);

    // The instruments: a header of 80 bytes each (type 1: a sample), the sample unsigned 8-bit.
    target.samples.assign(static_cast<size_t>(std::min(target.instrumentCount, 100)), Sample{});
    for (size_t index = 0; index < target.samples.size(); index++) {
        uint32_t at = half(pointers + static_cast<uint32_t>(index) * 2) * 16;
        if (at + 80 > size || data[at] != 1)
            continue;
        Sample &sample = target.samples[index];
        uint32_t segment = (static_cast<uint32_t>(data[at + 13]) << 16) | half(at + 14);
        uint32_t length = std::min(word(at + 16), 64000u);
        uint32_t loopStart = word(at + 20);
        uint32_t loopEnd = word(at + 24);
        if (segment * 16 >= size)
            length = 0;
        else
            length = std::min(length, size - segment * 16);
        sample.length = length;
        sample.volume = std::min<int>(data[at + 28], 64);
        sample.looped = (data[at + 31] & 1) != 0 && loopEnd > loopStart;
        loopStart = std::min(loopStart, length);
        loopEnd = std::min(loopEnd, length);
        if (loopEnd <= loopStart)
            sample.looped = false;
        sample.loopStart = loopStart;
        sample.loopEnd = loopEnd;
        sample.c2Speed = std::min(word(at + 32), 65535u);
        if (sample.c2Speed == 0)
            sample.c2Speed = 8363;
        std::vector<int16_t> values(length);
        for (uint32_t frame = 0; frame < length; frame++)
            values[frame] = static_cast<int16_t>((data[segment * 16 + frame] - 128) * 256);
        sample.sound = MakeSound(values.data(), length, sample.looped, loopStart, loopEnd);
    }

    // The patterns, packed and (in the demo's file) scrambled: each byte XORed with its offset's (p ^ (p << 2)).
    target.cells.assign(static_cast<size_t>(target.patternCount) * ROWS * MAX_CHANNELS, Cell{NO_NOTE, 0, 255, 0, 0});
    uint32_t patternPointers = pointers + static_cast<uint32_t>(target.instrumentCount) * 2;
    std::vector<uint8_t> packed(65536);
    for (int patternIndex = 0; patternIndex < target.patternCount; patternIndex++) {
        uint32_t at = half(patternPointers + static_cast<uint32_t>(patternIndex) * 2) * 16;
        if (at == 0 || at + 2 > size)
            continue;
        uint32_t length = std::min(half(at), size - at);
        for (uint32_t offset = 0; offset < length; offset++)
            packed[offset] = data[at + offset] ^ static_cast<uint8_t>(offset ^ (offset << 2));
        uint32_t read = 2;
        int rowIndex = 0;
        while (rowIndex < ROWS && read < length) {
            uint8_t what = packed[read++];
            if (what == 0) {
                rowIndex++;
                continue;
            }
            Cell &cell = target.cells[(static_cast<size_t>(patternIndex) * ROWS + static_cast<size_t>(rowIndex)) * MAX_CHANNELS + (what & 31)];
            if ((what & 32) != 0) {
                cell.note = packed[read];
                cell.instrument = packed[read + 1];
                read += 2;
            }
            if ((what & 64) != 0)
                cell.volume = packed[read++];
            if ((what & 128) != 0) {
                cell.command = packed[read];
                cell.info = packed[read + 1];
                read += 2;
            }
        }
    }

    for (size_t index = 0; index < target.samples.size(); index++) {
        Sample &sample = target.samples[index];
        sample.playing = GetInstrumentSound(moduleIndex, static_cast<int>(index) + 1, sample.sound, sample.c2Speed);
    }
    target.loaded = true;
    return true;
}

bool Score::Load()
{
    // REALITY.FC: the two modules' offsets, then the modules. The first module's initial tempo is set to 120, as the
    // 1993 STARTMUS.C did.
    const std::vector<uint8_t> &file = demo::LoadDataFile("REALITY.FC");
    if (file.size() < 8)
        return false;
    auto offset = [&](int index) {
        const uint8_t *bytes = file.data() + index * 4;
        return static_cast<uint32_t>(bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (bytes[3] << 24));
    };
    for (int index = 0; index < 2; index++) {
        uint32_t begin = offset(index);
        uint32_t end = index == 0 ? offset(1) : static_cast<uint32_t>(file.size());
        if (begin >= end || end > file.size())
            return false;
        std::vector<uint8_t> data(file.begin() + begin, file.begin() + end);
        if (index == 0)
            data[0x32] = 0x78;
        if (!LoadModule(modules[static_cast<size_t>(index)], data.data(), end - begin, index))
            return false;
    }
    return true;
}

// --- Commands from the demo

uint64_t SecondsToFrame(double seconds)
{
    return seconds <= 0.0 ? 0 : static_cast<uint64_t>(std::ceil(seconds * SAMPLE_RATE - 1e-6));
}

void Score::PlayModule(int moduleIndex, int startOrder)
{
    std::lock_guard lock(commandLock);
    commands.push_back(Command{CommandType::PLAY, moduleIndex, startOrder, false, 0});
}

void Score::ScheduleModule(int moduleIndex, int startOrder, uint64_t scoreFrame)
{
    std::lock_guard lock(commandLock);
    commands.push_back(Command{CommandType::PLAY, moduleIndex, startOrder, true, scoreFrame});
}

void Score::SetVolume(int volume)
{
    std::lock_guard lock(commandLock);
    volumeSetting = std::clamp(volume, 0, 64);
    commands.push_back(Command{CommandType::VOLUME, volumeSetting, 0, false, 0});
}

uint64_t Score::GetFramesRendered() const
{
    return framesRendered.load();
}

uint64_t Score::GetStartFrame() const
{
    return startFrame.load();
}

void Score::RecordNotes(std::vector<NoteStart> *notes)
{
    recordedNotes = notes;
}

// The frame of the score's output a command is due on: the next one rendered, or a scheduled one's (never before the
// score has started).
uint64_t Score::GetCommandFrame(const Command &command) const
{
    if (!command.scheduled)
        return 0;
    uint64_t start = startFrame.load();
    return start == NOT_STARTED ? NOT_STARTED : start + command.scoreFrame;
}

// Applies the commands due now, in the order they came.
void Score::ApplyCommands()
{
    uint64_t now = framesRendered.load();
    for (size_t index = 0; index < commands.size();) {
        Command command = commands[index];
        if (GetCommandFrame(command) > now) {
            index++;
            continue;
        }
        commands.erase(commands.begin() + static_cast<std::ptrdiff_t>(index));
        if (command.type == CommandType::VOLUME) {
            globalVolume = command.module;
            continue;
        }
        if (startFrame.load() == NOT_STARTED)
            startFrame = now;
        songPlaying = false;
        mixer.ReleaseAll(STOP_RELEASE_FRAMES);
        StartSong(command.module, command.order);
    }
}

// --- The 1993 player

void Score::ResetChannels()
{
    for (int index = 0; index < MAX_CHANNELS; index++) {
        Channel &channel = channels[static_cast<size_t>(index)];
        channel = Channel{};
        uint8_t setting = module != nullptr ? module->channelSettings[static_cast<size_t>(index)] : 255;
        channel.enabled = setting < 16;
        channel.pan = module != nullptr && module->stereo ? (setting < 8 ? 3 : 12) : 8;
    }
}

void Score::StartSong(int moduleIndex, int startOrder)
{
    module = moduleIndex >= 0 && moduleIndex < 2 && modules[static_cast<size_t>(moduleIndex)].loaded ? &modules[static_cast<size_t>(moduleIndex)] : nullptr;
    if (module == nullptr) {
        songPlaying = false;
        return;
    }
    ResetChannels();
    speed = module->initialSpeed != 0 ? module->initialSpeed : 6;
    tempo = module->initialTempo >= 32 ? module->initialTempo : 125;
    globalVolume = volumeSetting;
    order = startOrder;
    while (order < module->orderCount && module->orders[static_cast<size_t>(order)] == ORDER_SKIP)
        order++;
    if (order >= module->orderCount || module->orders[static_cast<size_t>(order)] == ORDER_END)
        order = 0;
    pattern = module->orders[static_cast<size_t>(order)];
    row = 0;
    tick = 0;
    framesLeftInTick = 0;
    breakOrder = -1;
    breakRow = -1;
    patternDelay = 0;
    patternDelayCount = 0;
    songPlaying = true;
}

void Score::NextOrder()
{
    order++;
    for (int guard = 0; guard < 512; guard++) {
        if (order >= module->orderCount || module->orders[static_cast<size_t>(order)] == ORDER_END) {
            order = 0;
            continue;
        }
        if (module->orders[static_cast<size_t>(order)] == ORDER_SKIP) {
            order++;
            continue;
        }
        break;
    }
    pattern = module->orders[static_cast<size_t>(order)];
}

int Score::WaveValue(int wave, int position)
{
    position &= 63;
    switch (wave & 3) {
    case 1:
        return position < 32 ? 255 - position * 8 : (position - 32) * 8 - 255;
    case 2:
        return position < 32 ? 255 : -255;
    case 3:
        randomState = randomState * 1103515245u + 12345u;
        return static_cast<int>((randomState >> 16) & 511) - 255;
    default:
        return position < 32 ? SINE[static_cast<size_t>(position)] : -SINE[static_cast<size_t>(position - 32)];
    }
}

void Score::Trigger(Channel &channel, int offset)
{
    if (channel.sample == nullptr || channel.sample->length == 0) {
        channel.playing = false;
        return;
    }
    channel.position = offset;
    if (channel.position >= channel.sample->length) {
        if (!channel.sample->looped) {
            channel.playing = false;
            return;
        }
        channel.position = channel.sample->loopStart;
    }
    channel.playing = true;
    channel.reachedEnd = false;
    if (recordedNotes != nullptr) {
        recordedNotes->push_back(NoteStart{framesRendered.load(), static_cast<uint8_t>(&channel - channels.data()),
                                           static_cast<uint8_t>(channel.sample - module->samples.data() + 1), static_cast<uint32_t>(offset)});
    }
    StartVoice(channel);
}

void Score::VolumeSlide(Channel &channel, int info, bool firstTick)
{
    int up = info >> 4;
    int down = info & 15;
    bool fast = module->trackerVersion == 0x1300 || (module->flags & 64) != 0;
    if (down == 15 && up != 0) {
        if (firstTick)
            channel.volume += up;
    } else if (up == 15 && down != 0) {
        if (firstTick)
            channel.volume -= down;
    } else if (down == 0) {
        if (!firstTick || fast)
            channel.volume += up;
    } else if (up == 0) {
        if (!firstTick || fast)
            channel.volume -= down;
    }
    channel.volume = std::clamp(channel.volume, 0, 64);
}

// A row's cell on its first tick.
void Score::ProcessCell(Channel &channel, const Cell &cell)
{
    channel.current = cell;
    channel.outputVolume = -1;
    channel.delayTick = -1;
    channel.cutTick = -1;
    int command = cell.command;
    int info = cell.info;
    if (command == SPECIAL && (info >> 4) == 0xD && (info & 15) != 0) {
        channel.delayTick = info & 15;
        return;
    }
    bool portamento = command == TONE_PORTAMENTO || command == PORTAMENTO_VOLUME;
    if (cell.instrument != 0 && cell.instrument <= module->instrumentCount && cell.instrument <= static_cast<int>(module->samples.size())) {
        channel.instrument = cell.instrument;
        const Sample *sample = &module->samples[static_cast<size_t>(cell.instrument - 1)];
        channel.volume = sample->volume;
        // A tone portamento keeps the sample that plays.
        if (!portamento || channel.sample == nullptr)
            channel.sample = sample;
    }
    if (cell.note == NOTE_OFF) {
        channel.playing = false;
        channel.volume = 0;
    } else if (cell.note < NOTE_OFF) {
        const Sample *sample = channel.instrument != 0 ? &module->samples[static_cast<size_t>(channel.instrument - 1)] : nullptr;
        int period = sample != nullptr ? NotePeriod(cell.note, sample->c2Speed) : 0;
        if (portamento && channel.playing) {
            channel.portamentoTarget = period;
        } else {
            channel.sample = sample;
            channel.period = period;
            channel.portamentoTarget = period;
            int offset = 0;
            if (command == SAMPLE_OFFSET) {
                if (info != 0)
                    channel.offsetMemory = info;
                offset = channel.offsetMemory << 8;
            }
            Trigger(channel, offset);
            channel.vibratoPosition = 0;
            channel.tremoloPosition = 0;
        }
        channel.note = cell.note;
    }
    if (cell.volume <= 64)
        channel.volume = cell.volume;

    // Scream Tracker 3 shares one memory among most effects.
    if (command != 0 && info != 0) {
        switch (command) {
        case VOLUME_SLIDE:
        case SLIDE_DOWN:
        case SLIDE_UP:
        case TREMOR:
        case ARPEGGIO:
        case VIBRATO_VOLUME:
        case PORTAMENTO_VOLUME:
        case RETRIGGER:
        case TREMOLO:
        case SPECIAL:
            channel.lastInfo = info;
            break;
        default:
            break;
        }
    }
    int memory = info != 0 ? info : channel.lastInfo;
    switch (command) {
    case SET_SPEED:
        if (info != 0)
            speed = info;
        break;
    case JUMP_TO_ORDER:
        breakOrder = info;
        if (breakRow < 0)
            breakRow = 0;
        break;
    case BREAK_PATTERN:
        breakRow = (info >> 4) * 10 + (info & 15);
        if (breakRow > 63)
            breakRow = 0;
        if (breakOrder < 0)
            breakOrder = BREAK_TO_NEXT_ORDER;
        break;
    case VOLUME_SLIDE:
    case VIBRATO_VOLUME:
    case PORTAMENTO_VOLUME:
        VolumeSlide(channel, memory, true);
        break;
    case SLIDE_DOWN:
        if ((memory >> 4) == 0xF)
            channel.period += (memory & 15) * 4;
        else if ((memory >> 4) == 0xE)
            channel.period += memory & 15;
        ClampPeriod(channel.period);
        break;
    case SLIDE_UP:
        if ((memory >> 4) == 0xF)
            channel.period -= (memory & 15) * 4;
        else if ((memory >> 4) == 0xE)
            channel.period -= memory & 15;
        ClampPeriod(channel.period);
        break;
    case TONE_PORTAMENTO:
        if (info != 0)
            channel.portamentoSpeed = info;
        break;
    case VIBRATO:
    case FINE_VIBRATO:
        if ((info >> 4) != 0)
            channel.vibratoSpeed = info >> 4;
        if ((info & 15) != 0)
            channel.vibratoDepth = info & 15;
        break;
    case RETRIGGER:
        channel.retriggerCount = 0;
        break;
    case SPECIAL: {
        int what = memory >> 4;
        int value = memory & 15;
        switch (what) {
        case 3:
            channel.vibratoWave = value;
            break;
        case 4:
            channel.tremoloWave = value;
            break;
        case 8:
            channel.pan = value;
            break;
        case 0xA:
            if ((value & 8) != 0)
                channel.pan = 15 - channel.pan;
            break;
        case 0xB:
            if (value == 0) {
                channel.loopStartRow = row;
            } else if (channel.loopCount == 0) {
                channel.loopCount = value;
                breakRow = channel.loopStartRow;
                breakOrder = BREAK_LOOP;
            } else if (--channel.loopCount != 0) {
                breakRow = channel.loopStartRow;
                breakOrder = BREAK_LOOP;
            }
            break;
        case 0xC:
            channel.cutTick = value;
            break;
        case 0xE:
            if (patternDelayCount == 0)
                patternDelay = value;
            break;
        default:
            break;
        }
        break;
    }
    case SET_TEMPO:
        if (info >= 0x20)
            tempo = info;
        break;
    case SET_GLOBAL_VOLUME:
        globalVolume = std::min(info, 64);
        break;
    default:
        break;
    }
    channel.outputPeriod = channel.period;
}

// The ticks after a row's first.
void Score::EffectTick(Channel &channel)
{
    const Cell &cell = channel.current;
    int command = cell.command;
    int info = cell.info;
    int memory = info != 0 ? info : channel.lastInfo;
    channel.outputPeriod = channel.period;
    channel.outputVolume = -1;
    if (channel.delayTick == tick) {
        Cell delayed = cell;
        delayed.command = 0;
        delayed.info = 0;
        ProcessCell(channel, delayed);
        channel.current = cell;
        channel.delayTick = -1;
        return;
    }
    if (channel.cutTick == tick)
        channel.volume = 0;
    switch (command) {
    case VOLUME_SLIDE:
        VolumeSlide(channel, memory, false);
        break;
    case SLIDE_DOWN:
        if (memory < 0xE0) {
            channel.period += memory * 4;
            ClampPeriod(channel.period);
        }
        channel.outputPeriod = channel.period;
        break;
    case SLIDE_UP:
        if (memory < 0xE0) {
            channel.period -= memory * 4;
            ClampPeriod(channel.period);
        }
        channel.outputPeriod = channel.period;
        break;
    case TONE_PORTAMENTO:
    case PORTAMENTO_VOLUME: {
        if (channel.portamentoTarget != 0 && channel.period != 0) {
            int slide = channel.portamentoSpeed * 4;
            if (channel.period < channel.portamentoTarget)
                channel.period = std::min(channel.period + slide, channel.portamentoTarget);
            else if (channel.period > channel.portamentoTarget)
                channel.period = std::max(channel.period - slide, channel.portamentoTarget);
        }
        channel.outputPeriod = channel.period;
        if (command == PORTAMENTO_VOLUME)
            VolumeSlide(channel, memory, false);
        break;
    }
    case VIBRATO:
    case VIBRATO_VOLUME:
    case FINE_VIBRATO: {
        int depth = (WaveValue(channel.vibratoWave, channel.vibratoPosition) * channel.vibratoDepth) >> 7;
        channel.outputPeriod = channel.period + (command == FINE_VIBRATO ? depth : depth * 4);
        channel.vibratoPosition += channel.vibratoSpeed;
        if (command == VIBRATO_VOLUME)
            VolumeSlide(channel, memory, false);
        break;
    }
    case TREMOR: {
        int on = (memory >> 4) + 1;
        int off = (memory & 15) + 1;
        channel.tremorCount++;
        if (channel.tremorOn) {
            if (channel.tremorCount >= on) {
                channel.tremorOn = false;
                channel.tremorCount = 0;
            }
        } else if (channel.tremorCount >= off) {
            channel.tremorOn = true;
            channel.tremorCount = 0;
        }
        if (!channel.tremorOn)
            channel.outputVolume = 0;
        break;
    }
    case ARPEGGIO: {
        int step = tick % 3;
        if (step != 0 && channel.instrument != 0) {
            int add = step == 1 ? (memory >> 4) : (memory & 15);
            int semitones = (channel.note >> 4) * 12 + (channel.note & 15) + add;
            int note = ((semitones / 12) << 4) | (semitones % 12);
            uint32_t c2Speed = module->samples[static_cast<size_t>(channel.instrument - 1)].c2Speed;
            // A fine slide's offset stays.
            channel.outputPeriod = NotePeriod(note, c2Speed) + channel.period - NotePeriod(channel.note, c2Speed);
        }
        break;
    }
    case RETRIGGER: {
        int change = memory >> 4;
        int every = memory & 15;
        if (every != 0 && ++channel.retriggerCount >= every) {
            channel.retriggerCount = 0;
            Trigger(channel, 0);
            switch (change) {
            case 1:
                channel.volume -= 1;
                break;
            case 2:
                channel.volume -= 2;
                break;
            case 3:
                channel.volume -= 4;
                break;
            case 4:
                channel.volume -= 8;
                break;
            case 5:
                channel.volume -= 16;
                break;
            case 6:
                channel.volume = channel.volume * 2 / 3;
                break;
            case 7:
                channel.volume /= 2;
                break;
            case 9:
                channel.volume += 1;
                break;
            case 10:
                channel.volume += 2;
                break;
            case 11:
                channel.volume += 4;
                break;
            case 12:
                channel.volume += 8;
                break;
            case 13:
                channel.volume += 16;
                break;
            case 14:
                channel.volume = channel.volume * 3 / 2;
                break;
            case 15:
                channel.volume *= 2;
                break;
            default:
                break;
            }
            channel.volume = std::clamp(channel.volume, 0, 64);
        }
        break;
    }
    case TREMOLO: {
        int depth = (WaveValue(channel.tremoloWave, channel.tremoloPosition) * (memory & 15)) >> 6;
        channel.outputVolume = std::clamp(channel.volume + depth, 0, 64);
        channel.tremoloPosition += memory >> 4;
        break;
    }
    default:
        break;
    }
}

void Score::ProcessRow()
{
    breakOrder = -1;
    breakRow = -1;
    const Cell *cells = &module->cells[(static_cast<size_t>(pattern) * ROWS + static_cast<size_t>(row)) * MAX_CHANNELS];
    for (int index = 0; index < MAX_CHANNELS; index++) {
        if (channels[static_cast<size_t>(index)].enabled)
            ProcessCell(channels[static_cast<size_t>(index)], cells[index]);
    }
}

void Score::AdvanceRow()
{
    if (patternDelay != 0) {
        if (patternDelayCount < patternDelay) {
            patternDelayCount++;
            return;
        }
        patternDelay = 0;
        patternDelayCount = 0;
    }
    if (breakOrder == BREAK_LOOP) {
        row = breakRow;
    } else if (breakOrder >= 0 || breakOrder == BREAK_TO_NEXT_ORDER) {
        if (breakOrder >= 0)
            order = breakOrder - 1;
        int nextRow = std::max(breakRow, 0);
        NextOrder();
        row = nextRow;
    } else if (++row >= ROWS) {
        row = 0;
        NextOrder();
    }
}

void Score::Tick()
{
    if (tick == 0) {
        if (patternDelayCount == 0) {
            ProcessRow();
        } else {
            for (Channel &channel : channels) {
                if (!channel.enabled)
                    continue;
                channel.outputPeriod = channel.period;
                channel.outputVolume = -1;
            }
        }
    } else {
        for (Channel &channel : channels) {
            if (channel.enabled)
                EffectTick(channel);
        }
    }
    for (Channel &channel : channels) {
        if (!channel.enabled)
            continue;
        int period = channel.outputPeriod != 0 ? channel.outputPeriod : channel.period;
        channel.step = period > 0 ? PERIOD_CLOCK / period / SAMPLE_RATE : 0.0;
        UpdateVoice(channel);
    }
    if (++tick >= speed) {
        tick = 0;
        AdvanceRow();
    }
}

// --- The sound

void Score::StartVoice(Channel &channel)
{
    mixer.ReleaseVoice(channel.voice);
    channel.voice = NO_VOICE;
    channel.voiceSample = channel.sample;
    const InstrumentSound &sound = channel.sample->playing;
    // The voice takes its pitch and gains at the end of this tick, before it sounds.
    channel.voice = mixer.StartVoice(*sound.sound, channel.position * sound.rateScale, 0.0, 0.0f, 0.0f, sound.envelope, sound.bus);
    channel.voiceStarting = true;
}

// After each tick: the channel's voice takes its pitch and volume, or ends with the note.
void Score::UpdateVoice(Channel &channel)
{
    if (channel.voice == NO_VOICE)
        return;
    if (!channel.playing || channel.sample == nullptr) {
        // A note that reached its 1993 sample's end rings on in a new sound that is not a loop; any other end releases
        // it.
        if (!channel.reachedEnd || channel.voiceSample->playing.sound->looped)
            mixer.ReleaseVoice(channel.voice);
        channel.voice = NO_VOICE;
        return;
    }
    const InstrumentSound &sound = channel.sample->playing;
    if (channel.sample != channel.voiceSample) {
        mixer.SwitchSound(channel.voice, *sound.sound, channel.position * sound.rateScale);
        channel.voiceSample = channel.sample;
    }
    mixer.SetStep(channel.voice, channel.step * sound.rateScale);
    int volume = channel.outputVolume >= 0 ? channel.outputVolume : channel.volume;
    Gains gains = ChannelGains(volume, globalVolume, module->masterVolume, channel.pan, sound, module->stereo);
    mixer.SetGains(channel.voice, gains.left, gains.right, channel.voiceStarting ? 0 : VOLUME_RAMP_FRAMES);
    channel.voiceStarting = false;
}

// Moves each channel's place in its 1993 sample on by frames, ending a note at its sample's end as the 1993 player did.
void Score::AdvanceChannels(int frames)
{
    for (Channel &channel : channels) {
        if (!channel.enabled || !channel.playing || channel.sample == nullptr || channel.step <= 0.0)
            continue;
        const Sample &sample = *channel.sample;
        uint32_t end = sample.looped ? sample.loopEnd : sample.length;
        channel.position += channel.step * frames;
        if (channel.position < end)
            continue;
        if (!sample.looped) {
            channel.playing = false;
            channel.reachedEnd = true;
            continue;
        }
        double loopLength = static_cast<double>(sample.loopEnd - sample.loopStart);
        while (channel.position >= end)
            channel.position -= loopLength;
    }
}

void Score::Render(std::array<float *, BUS_COUNT> buses, int frames)
{
    for (float *bus : buses)
        std::fill(bus, bus + static_cast<size_t>(frames) * 2, 0.0f);
    std::unique_lock lock(commandLock);
    int done = 0;
    while (done < frames) {
        ApplyCommands();
        int run = frames - done;
        uint64_t now = framesRendered.load();
        for (const Command &command : commands) {
            uint64_t due = GetCommandFrame(command);
            if (due > now && due - now < static_cast<uint64_t>(run))
                run = static_cast<int>(due - now);
        }
        if (songPlaying && module != nullptr) {
            if (framesLeftInTick <= 0) {
                Tick();
                framesLeftInTick = (SAMPLE_RATE * 5) / (tempo * 2);
            }
            run = std::min(run, framesLeftInTick);
        }
        std::array<float *, BUS_COUNT> at{};
        for (size_t index = 0; index < at.size(); index++)
            at[index] = buses[index] + static_cast<size_t>(done) * 2;
        mixer.Render(at, run);
        if (songPlaying && module != nullptr) {
            AdvanceChannels(run);
            framesLeftInTick -= run;
        }
        done += run;
        framesRendered += static_cast<uint64_t>(run);
    }
    float *wet = buses[static_cast<size_t>(Bus::WET)];
    for (int frame = 0; frame < frames; frame++) {
        float middle = 0.5f * (wet[0] + wet[1]);
        float side = 0.5f * (wet[0] - wet[1]) * WET_WIDENING;
        wet[0] = middle + side;
        wet[1] = middle - side;
        wet += 2;
    }
}

}  // namespace audio
