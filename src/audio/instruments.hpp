// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The instruments' remastered settings (instruments.cpp): for each of the 1993 modules' instruments, the bus it plays
// on (dry or wet, so the reverb fills the strings and spares the drums), where the channels' pan puts it, its level, and
// optionally a new sound in its place: a 48 kHz WAV file in the data folder's instruments/ (made by
// tools/make_instruments.py), with its own tuning, level and envelope. The notes, their timing and their effects stay the
// 1993 ones; only what each note sounds like changes.

#pragma once

#include <string_view>

#include "audio/mixer.hpp"

namespace audio {

// How an instrument's notes sound.
struct InstrumentSound {
    const Sound *sound = nullptr;  // the 1993 sample or its replacement
    double rateScale = 1.0;        // samples of the sound for each sample of the 1993 one (pitch and offsets)
    float level = 1.0f;            // gain on the 1993 player's level; negative inverts it
    Envelope envelope{};
    Bus bus = Bus::WET;
    float width = 1.0f;            // how much of the channel's pan it takes (0: centred)
};

// How the 1993 instrument (module 0 or 1, instrument 1-based) sounds in the remaster: its 1993 sample (sound, at its
// rate c2Speed) with the instrument's mix, or its replacement when it has one and its file loads.
[[nodiscard]] InstrumentSound GetInstrumentSound(int module, int instrument, const Sound &sound, uint32_t c2Speed);

// Reads a replacement: a RIFF WAV file of 16-bit PCM, mono, with an optional loop in its sampler chunk. False when it is
// missing or not in that form.
[[nodiscard]] bool ReadReplacementSound(std::string_view name, Sound &sound);

}  // namespace audio
