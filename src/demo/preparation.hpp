// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Preparing parts ahead of their start (preparation.cpp), so none starts with a pause: a part's Prepare queues its
// heavy loading as steps, which run while the parts before it play. Work for the processor (pictures read, textures'
// texels worked out, meshes built) runs on a worker thread; OpenGL work (texels made into textures) runs on the main
// thread between two frames, one step a frame, so each step should be short (a texture or two). Steps run in the order
// they were queued, each after every step queued before it, so a between-frames step can use what the background step
// before it made.
//
// The Xbox has one processor: the worker runs while the main thread would otherwise wait for the frame to be shown,
// which PresentFrame gives it.

#pragma once

#include <SDL3/SDL.h>
#include <cstdint>
#include <functional>

namespace demo::preparation {

// A queued step's place in the queue: every step up to it has run once Finish(ticket) returns.
using Ticket = uint32_t;

// Queues work for the worker thread: no OpenGL, and only thread-safe calls (demo::LoadDataFile and ReadDataFile are).
Ticket RunInBackground(std::function<void()> work);

// Queues OpenGL work for the main thread, run between two frames.
Ticket RunBetweenFrames(std::function<void()> work);

// Whether every step up to ticket has run.
[[nodiscard]] bool IsFinished(Ticket ticket);

// Runs every step up to ticket now, waiting for the worker's: for a part's Start, in case its preparation could not
// finish in time (the demo started late in the script, or a part ran slow).
void Finish(Ticket ticket);

// Instead of SDL_GL_SwapWindow while the demo runs: while steps wait, the worker gets the time until shortly before
// the next vertical blank, then one between-frames step runs if it is its turn, then the frame is swapped.
void PresentFrame(SDL_Window *window);

}  // namespace demo::preparation
