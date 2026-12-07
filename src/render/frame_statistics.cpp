// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The frame statistics (frame_statistics.hpp), timed by SDL's millisecond clock.

#include "render/frame_statistics.hpp"

#include <SDL3/SDL.h>
#include <xodk.hpp>

namespace render {

namespace {

int triangles = 0;    // this frame's
int draws = 0;        // this frame's
int frames = 0;       // since the last report
Uint64 reported = 0;  // when the last report was, in milliseconds
Uint64 ended = 0;     // when the last frame ended
Uint64 longest = 0;   // the longest frame since the last report, in milliseconds

}  // namespace

void CountDraw(int count)
{
    triangles += count;
    draws++;
}

void EndFrame(const char *part)
{
    frames++;
    Uint64 now = SDL_GetTicks();
    if (reported == 0)
        reported = now;
    if (ended != 0 && now - ended > longest)
        longest = now - ended;
    ended = now;
    if (now - reported >= 1000) {
        xodk::debug::output::Print("%s: %d fps (longest frame %d ms), %d triangles in %d draws a frame\n", part, frames, static_cast<int>(longest),
                                   triangles, draws);
        frames = 0;
        longest = 0;
        reported = now;
    }
    triangles = 0;
    draws = 0;
}

}  // namespace render
