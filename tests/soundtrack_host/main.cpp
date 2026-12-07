// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The soundtrack on the PC: plays the score as the demo does (its three music cues, src/demo/timeline.cpp) through the
// remaster's score player and mixer, and writes what it heard.
//
//   soundtrack_host --data DIR [--instruments DIR] [--seconds S] [--lead-in FRAMES] [--wav FILE] [--dry-wav FILE]
//                   [--notes FILE] [--benchmark]
//
//   --data         the 1993 demo's data folder (build/data)
//   --instruments  the new instruments (default assets/instruments; an empty folder plays the 1993 samples)
//   --seconds      how much of the score (default: to the demo's end, 981 s)
//   --lead-in      silent frames before the score starts (48004 lines it up with the port's headless WAV)
//   --wav          the mix with a preview of the console's effects (effects_preview.hpp), 48 kHz 16-bit stereo
//   --dry-wav      the two buses summed, without effects
//   --notes        each note start: frame, channel, instrument, offset
//   --benchmark    prints the mixer's time per second of score

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "audio/score.hpp"
#include "demo/data_files.hpp"
#include "effects_preview.hpp"

// --- The data folder (the console's demo/data_files.cpp reads D:\data)

namespace {

// The data folder, the instruments' folder (the console's data\instruments), and every file read so far.
std::string dataFolder;
std::string instrumentsFolder = "assets/instruments";
std::map<std::string, std::vector<uint8_t>, std::less<>> loadedFiles;

}  // namespace

namespace demo {

const std::vector<uint8_t> &LoadDataFile(std::string_view name)
{
    auto found = loadedFiles.find(name);
    if (found != loadedFiles.end())
        return found->second;
    std::string path = dataFolder + "/" + std::string(name);
    if (name.starts_with("instruments\\"))
        path = instrumentsFolder + "/" + std::string(name.substr(12));
    std::replace(path.begin(), path.end(), '\\', '/');
    std::vector<uint8_t> bytes;
    if (std::FILE *file = std::fopen(path.c_str(), "rb")) {
        std::fseek(file, 0, SEEK_END);
        bytes.resize(static_cast<size_t>(std::ftell(file)));
        std::fseek(file, 0, SEEK_SET);
        bytes.resize(std::fread(bytes.data(), 1, bytes.size(), file));
        std::fclose(file);
    } else {
        std::fprintf(stderr, "data: %s is missing\n", path.c_str());
    }
    return loadedFiles.emplace(std::string(name), std::move(bytes)).first->second;
}

}  // namespace demo

namespace {

// --- WAV output

// A 48 kHz 16-bit stereo WAV file being written; its header is completed when it closes.
class WavWriter {
public:
    explicit WavWriter(const std::string &path)
    {
        if (path.empty())
            return;
        file = std::fopen(path.c_str(), "wb");
        if (file == nullptr) {
            std::fprintf(stderr, "cannot write %s\n", path.c_str());
            return;
        }
        WriteHeader();
    }

    ~WavWriter()
    {
        if (file == nullptr)
            return;
        std::fseek(file, 0, SEEK_SET);
        WriteHeader();
        std::fclose(file);
        std::printf("clipped samples: %llu\n", static_cast<unsigned long long>(clipped));
    }

    void Write(const float *samples, int frames)
    {
        if (file == nullptr)
            return;
        std::vector<int16_t> values(static_cast<size_t>(frames) * 2);
        for (size_t index = 0; index < values.size(); index++) {
            float value = samples[index] * 32768.0f;
            if (value > 32767.0f || value < -32768.0f)
                clipped++;
            values[index] = static_cast<int16_t>(std::lround(std::clamp(value, -32768.0f, 32767.0f)));
        }
        std::fwrite(values.data(), sizeof(int16_t), values.size(), file);
        dataFrames += static_cast<uint32_t>(frames);
    }

private:
    void WriteHeader()
    {
        auto word = [this](uint32_t value) {
            std::fwrite(&value, 4, 1, file);
        };
        auto half = [this](uint16_t value) {
            std::fwrite(&value, 2, 1, file);
        };
        std::fwrite("RIFF", 1, 4, file);
        word(36 + dataFrames * 4);
        std::fwrite("WAVEfmt ", 1, 8, file);
        word(16);
        half(1);
        half(2);
        word(audio::SAMPLE_RATE);
        word(audio::SAMPLE_RATE * 4);
        half(4);
        half(16);
        std::fwrite("data", 1, 4, file);
        word(dataFrames * 4);
    }

    std::FILE *file = nullptr;
    uint32_t dataFrames = 0;
    uint64_t clipped = 0;
};

// --- The demo's music

// The demo's music cues (src/demo/timeline.cpp): Skaven's module from its start, Purple Motion's from the glenz
// vectors, Skaven's again from order 18.
struct Cue {
    double seconds;
    int module;
    int order;
};

constexpr Cue CUES[] = {{0.0, 0, 0}, {108.9934, 1, 0}, {479.6095, 0, 18}};

}  // namespace

int main(int argc, char **argv)
{
    double seconds = 981.0;
    uint64_t leadIn = 0;
    std::string wavPath;
    std::string dryWavPath;
    std::string notesPath;
    bool benchmark = false;
    for (int index = 1; index < argc; index++) {
        std::string_view argument = argv[index];
        auto next = [&]() {
            return index + 1 < argc ? std::string(argv[++index]) : std::string();
        };
        if (argument == "--data")
            dataFolder = next();
        else if (argument == "--instruments")
            instrumentsFolder = next();
        else if (argument == "--seconds")
            seconds = std::stod(next());
        else if (argument == "--lead-in")
            leadIn = std::stoull(next());
        else if (argument == "--wav")
            wavPath = next();
        else if (argument == "--dry-wav")
            dryWavPath = next();
        else if (argument == "--notes")
            notesPath = next();
        else if (argument == "--benchmark")
            benchmark = true;
        else {
            std::fprintf(stderr, "unknown argument %s\n", argv[index]);
            return 2;
        }
    }
    static audio::Score score;
    if (dataFolder.empty() || !score.Load()) {
        std::fprintf(stderr, "the score did not load (--data %s)\n", dataFolder.c_str());
        return 1;
    }
    std::vector<audio::Score::NoteStart> notes;
    if (!notesPath.empty())
        score.RecordNotes(&notes);
    score.SetVolume(64);

    WavWriter wav(wavPath);
    WavWriter dryWav(dryWavPath);
    test::EffectsPreview effects;
    constexpr int CHUNK = 1024;
    std::vector<float> dry(CHUNK * 2);
    std::vector<float> wet(CHUNK * 2);
    std::vector<float> mixed(CHUNK * 2);
    uint64_t total = leadIn + static_cast<uint64_t>(seconds * audio::SAMPLE_RATE);
    double renderSeconds = 0.0;
    for (uint64_t done = 0; done < total;) {
        // The score starts after the lead-in, its later cues scheduled on their frames as the demo schedules them.
        if (done == leadIn) {
            score.PlayModule(CUES[0].module, CUES[0].order);
            for (const Cue &cue : CUES) {
                if (cue.seconds > 0.0)
                    score.ScheduleModule(cue.module, cue.order, audio::SecondsToFrame(cue.seconds));
            }
        }
        uint64_t until = done < leadIn ? leadIn : total;
        int frames = static_cast<int>(std::min<uint64_t>(CHUNK, until - done));
        auto begin = std::chrono::steady_clock::now();
        score.Render({dry.data(), wet.data()}, frames);
        renderSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        if (!dryWavPath.empty()) {
            for (int sample = 0; sample < frames * 2; sample++)
                mixed[static_cast<size_t>(sample)] = dry[static_cast<size_t>(sample)] + wet[static_cast<size_t>(sample)];
            dryWav.Write(mixed.data(), frames);
        }
        if (!wavPath.empty()) {
            effects.Process(dry.data(), wet.data(), mixed.data(), frames);
            wav.Write(mixed.data(), frames);
        }
        done += static_cast<uint64_t>(frames);
    }
    if (benchmark) {
        double scoreSeconds = static_cast<double>(total) / audio::SAMPLE_RATE;
        std::printf("mixer: %.3f s for %.1f s of score: %.3f ms a second (%.2f %% of one host core)\n", renderSeconds, scoreSeconds,
                    renderSeconds / scoreSeconds * 1000.0, renderSeconds / scoreSeconds * 100.0);
    }
    if (!notesPath.empty()) {
        std::FILE *file = std::fopen(notesPath.c_str(), "w");
        if (file == nullptr)
            return 1;
        for (const audio::Score::NoteStart &note : notes)
            std::fprintf(file, "%llu %d %d %u\n", static_cast<unsigned long long>(note.frame), note.channel, note.instrument, note.offset);
        std::fclose(file);
    }
    return 0;
}
