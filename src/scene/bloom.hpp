// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Bloom for the vector parts (bloom.cpp): what is brighter than a threshold on the finished frame spreads a soft glow
// round itself, as light does in a lens. The frame is drawn into a texture of the bloom's between BeginBloomFrame and
// FinishBloomFrame, which puts it on the screen with its glow.

#pragma once

#include <GL/gl.h>

namespace scene {

// Makes the bloom's textures and framebuffer objects; false when the GL cannot (then the frame draws straight onto
// the screen).
[[nodiscard]] bool CreateBloom();
void DestroyBloom();

// Points drawing at the bloom's 1280 x 720 frame (with a depth buffer of its own); the screen when there is no bloom.
void BeginBloomFrame();

// Puts the frame on the screen and adds its glow over it: the light above threshold (0 to 1), strength times.
void FinishBloomFrame(float threshold, float strength);

// --- Bloom from light drawn again

// The frame drawn straight onto the screen and what shines in it drawn a second time, small, for its glow: the
// screen's colour and depth buffers are tiled (and its depth compressed), a framebuffer object's are not, which made a
// 1280 x 720 frame drawn into the bloom's texture, then copied to the screen, cost the 1.6 about 11 ms more a frame
// (2026-12-06). Makes the bloom's small targets only, with a depth buffer; false when the GL cannot (no glow then).
[[nodiscard]] bool CreateLightBloom();

// Points drawing at the bloom's 256 x 128 target, cleared to black with its depth: draw what shines there, with the
// same projections as on the screen (a pixel there is five across and five and a half down on the screen).
void BeginBloomLight();

// Points drawing back at the screen and adds the glow of what was drawn since BeginBloomLight: the light above
// threshold (0 to 1), blurred, strength times.
void FinishBloomLight(float threshold, float strength);

// FinishBloomLight in two halves, so the glow can be made before the frame and laid on with its first full-screen pass
// (each full-screen pass costs the 1.6 about 3 ms at 720p): MakeBloomLight keeps the light above threshold, blurred,
// and points drawing back at the screen; then either AddBloomLight adds it over the screen, or the frame's backdrop is
// drawn with it (DrawPictureWithBloomLight) and AddBloomLightWhereDrawn adds it over what is drawn on top later.
// AddBloomLight does nothing once the glow has been laid on (it adds it if the backdrop could not take it).
void MakeBloomLight(float threshold, float strength);
void AddBloomLight();
// Draws picture over the whole screen (screen space with y down, as render::BeginScreenSpace sets it), its texture
// coordinates 0 to right across and top down to 0, with the glow made by MakeBloomLight added, opaque; once a frame:
// false (nothing drawn) when there is no glow waiting.
[[nodiscard]] bool DrawPictureWithBloomLight(GLuint picture, float right, float top);
// Adds the glow only where something was drawn nearer than the far end of the depth range since the depth was cleared.
void AddBloomLightWhereDrawn();

}  // namespace scene
