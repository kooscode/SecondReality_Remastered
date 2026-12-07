// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The soundtrack (soundtrack.cpp): the 1993 score's two modules, Skaven's and Purple Motion's, remastered (score.hpp)
// and played on the console's audio processor with its reverb, equaliser and compressor; and the clock every shot is
// timed by: the time of the sound being heard.

#pragma once

namespace audio {

// Loads the score and opens the sound output; false when there is no sound (the clock then runs on its own).
[[nodiscard]] bool OpenSoundtrack();

// Starts module (0 Skaven, 1 Purple Motion) at order now, as the 1993 loader's music restarts did. The first start is
// the soundtrack's second 0.
void PlayModule(int module, int order);

// Starts module at order on the soundtrack's second seconds, on that very sample: call it ahead of time (a second or
// two), as the 1993 score's timing needs.
void ScheduleModule(int module, int order, double seconds);

// The volume, 0 to 64 as the 1993 player's global volume.
void SetVolume(int volume);

// Seconds of the soundtrack heard since the first PlayModule: the demo's clock, steady between the sound's chunks.
[[nodiscard]] double GetSoundtrackSeconds();

}  // namespace audio
