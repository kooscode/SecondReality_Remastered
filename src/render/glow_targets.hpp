// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The afterglow (glow_targets.cpp): a bloom for the parts that glow. The glowing things of a frame are drawn a second time
// into a small render target (a framebuffer object), blurred there across and down, and the blurred light is added over
// the screen. Drawing only what glows into a small target costs a fraction of copying and filtering the whole 1280 x 720
// frame.

#pragma once

#include <GL/gl.h>

namespace render {

// A colour texture with a framebuffer object drawing into it, and a depth buffer when asked for.
struct TextureTarget {
    GLuint texture = 0;
    GLuint framebuffer = 0;
    GLuint depth = 0;
};

// Makes target, width x height (powers of two), with a depth buffer when withDepth is set; false when the GL cannot draw
// into it (the debug output says why).
[[nodiscard]] bool CreateTextureTarget(TextureTarget &target, int width, int height, bool withDepth);
void DeleteTextureTarget(TextureTarget &target);

// The two targets of a bloom: what glows, and the half-blurred light between the two blur passes.
struct Afterglow {
    TextureTarget sources;
    TextureTarget blurred;
    int width = 0;
    int height = 0;
};

// Makes the targets, width x height (powers of two), with a depth buffer for the sources when withDepth is set (so the
// glow can be hidden behind solid things drawn into it black). False when the GL cannot draw into them.
[[nodiscard]] bool CreateAfterglow(Afterglow &glow, int width, int height, bool withDepth);
void DeleteAfterglow(Afterglow &glow);

// Binds the sources target, sets its viewport and clears it black (and its depth): then draw what glows with the frame's
// own projection and modelview.
void BeginAfterglow(const Afterglow &glow);

// A rectangle of the screen, in pixels from its bottom left.
struct ScreenArea {
    int left;
    int bottom;
    int width;
    int height;
};

// Blurs what was drawn, each pass spreading it spread texels of the target, and adds it over the screen times strength
// (up to 2), only within the area when one is given (where the glow can be: each full-screen pass costs the 1.6 some
// 3 ms). The screen is bound again afterwards, with a 1280 x 720 viewport and the texture, blend and depth states off.
void FinishAfterglow(const Afterglow &glow, float spread, float strength, const ScreenArea *within = nullptr);

}  // namespace render
