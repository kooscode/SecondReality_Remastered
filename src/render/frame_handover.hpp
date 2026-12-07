// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// A part's last frame handed to the next (frame_handover.cpp): drawn a second time, smaller, into a texture over the
// part's last moments, then laid over the next part's first frames as they fade in, so one part dissolves into the next
// instead of cutting or fading through black.

#pragma once

namespace render {

// Points drawing at the handover's target (1024 x 512, with depth; made on first use), cleared black, with its viewport:
// draw the frame with the screen's projections (it is stretched back to the screen). False when there is no target.
[[nodiscard]] bool BeginHandover();

// Points drawing back at the screen, with its 1280 x 720 viewport.
void EndHandover();

// Whether a frame has been handed over and not yet freed.
[[nodiscard]] bool HasHandover();

// Lays the handed-over frame over the whole screen, alpha (0 to 1) strong; texturing and blending off afterwards.
void DrawHandover(float alpha);

// Frees the target.
void FreeHandover();

}  // namespace render
