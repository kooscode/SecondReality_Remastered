// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// A soft glow around a scene's bright parts (halo_glow.cpp): the scene is drawn a second time into a small texture
// through a framebuffer object, its bright parts kept, blurred there, and added over the screen. Drawing the scene small
// costs far less fill than copying the 1280 x 720 screen.

#pragma once

namespace render::halo {

// The source's size in pixels, for a caller that sets its own viewport.
inline constexpr int SOURCE_WIDTH = 256;
inline constexpr int SOURCE_HEIGHT = 128;

// Makes the small render targets; false when the GL cannot draw into them (then the other calls do nothing).
[[nodiscard]] bool Create();
void Destroy();

// Starts drawing the glow's source: binds the small target, clears it to black and sets its viewport. The caller then
// draws the scene with the projection it uses for the screen, and ends with EndSource, which binds the screen again
// with its 1280 x 720 viewport.
void BeginSource();
void EndSource();

// Keeps what is brighter than threshold (0 to 1) from the source, scaled up four times, blurs it and adds it over the
// 1280 x 720 screen times strength. Leaves the screen bound with a 1280 x 720 viewport, texturing and blending off.
void AddToScreen(float threshold, float strength);

}  // namespace render::halo
