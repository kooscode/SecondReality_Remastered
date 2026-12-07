// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The afterglow (afterglow.cpp): a soft bloom around the bright parts of a frame. The part draws its frame a second time
// into a small target (a quarter of 1280 x 720 each way), which is blurred twice, tight and wide, through framebuffer
// objects and added over the screen. Drawing small costs a sixteenth of the fill; the blur passes cost less still.

#pragma once

namespace render {

// Makes the glow's targets; false when the GL cannot draw into them (the debug output says why). Free with
// DestroyAfterglow.
[[nodiscard]] bool CreateAfterglow();
void DestroyAfterglow();

// Points drawing at the glow's target, cleared to black, with the 1280 x 720 screen-space projection
// (render::BeginScreenSpace's units): what is drawn until EndAfterglowCapture is what glows.
void BeginAfterglowCapture();

// Blurs what was drawn, keeping only what is brighter than threshold (0 keeps all), and points drawing back at the
// screen with the screen-space projection.
void EndAfterglowCapture(float threshold);

// Adds the glow over the screen, its tight part times tight and its wide part times wide, tinted by red, green, blue.
void DrawAfterglow(float tight, float wide, float red = 1.0f, float green = 1.0f, float blue = 1.0f);

// The same with a flat colour (0 to 1 a channel) added over the whole screen in the same pass: a flash.
void DrawAfterglowWithFlash(float tight, float wide, const float (&flash)[3]);

}  // namespace render
