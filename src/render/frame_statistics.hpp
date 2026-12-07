// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// What each frame costs (frame_statistics.cpp): the parts count their triangles and draws as they send them, and once
// a second the debug output shows the frame rate with the last frame's counts, so a part's load can be followed on a
// console or in xemu.

#pragma once

namespace render {

// Adds a draw of triangles triangles to this frame's counts.
void CountDraw(int triangles);

// Ends the frame of the part named: once a second prints the frames drawn in that second, the longest of them, and
// this frame's counts; then starts the counts again.
void EndFrame(const char *part);

}  // namespace render
