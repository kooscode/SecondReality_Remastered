// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The demo's script (timeline.cpp): the parts in order, each starting and ending at the second of the soundtrack the
// 1993 demo did, and the music restarts between them. The times were measured on the 1993 demo itself (the port's
// headless build, which runs it with a virtual clock): the sample of the soundtrack heard as each part began, so the
// remaster and the original can be played side by side.

#pragma once

#include <span>

namespace demo {

// A time within a part.
struct PartTime {
    const char *name;  // the part's 1993 name
    double seconds;    // since the part began
    double length;     // the part's whole length in seconds
    double ticks;      // seconds as the 1993 parts' 70 Hz VGA ticks counted them
};

// A part: its 1993 name, where it lies on the soundtrack, and how it draws. Prepare runs once, while earlier parts play
// (early enough for the processor time those parts leave, late enough that its data does not take memory for long),
// and queues the part's heavy loading (demo/preparation.hpp); Start runs once before its first frame and finishes what
// Prepare queued (it prepares first when Prepare has not run), so it must not take longer than a frame when Prepare
// had time; Stop runs once after its last frame; Draw draws one whole frame into the 1280 x 720 screen.
struct Part {
    const char *name;
    double startSeconds;
    double endSeconds;
    double prepareAheadSeconds;  // how long before its start Prepare runs (and at the latest when the part before starts)
    void (*prepare)();
    void (*start)();
    void (*draw)(const PartTime &time);
    void (*stop)();
};

// The parts in order; the last ends the demo.
[[nodiscard]] std::span<const Part> GetParts();

// The 1993 parts' frame rate: the VGA's 70 Hz.
inline constexpr double VGA_HZ = 70.086;

// The music restarts: at the second of the soundtrack, module starts at order (the 1993 loader's restartmus).
struct MusicCue {
    double seconds;
    int module;
    int order;
};

[[nodiscard]] std::span<const MusicCue> GetMusicCues();

}  // namespace demo
