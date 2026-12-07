// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Render to texture (render_target.cpp): a colour texture drawn into through a framebuffer object
// (EXT_framebuffer_object), for passes drawn small and then used as a texture: light rays, blurs, a scroller's text.

#pragma once

#include <GL/gl.h>
#include <array>

namespace render {

struct RenderTarget {
    GLuint framebuffer = 0;
    GLuint texture = 0;  // RGBA, linear filtering, clamped to its edges
    int width = 0;
    int height = 0;
};

// A target of width x height (powers of two); its framebuffer is 0 when the GPU could not make it (the debug output
// says why).
[[nodiscard]] RenderTarget CreateRenderTarget(int width, int height);
void FreeRenderTarget(RenderTarget &target);

// Draws into target from here, with its viewport and a projection from 0 to 1 each way (0, 0 at the top left, as
// texture coordinates run); EndRenderTarget draws on the screen again, with BeginScreenSpace's projection.
void BeginRenderTarget(const RenderTarget &target);
void EndRenderTarget();

// A quad from x0, y0 to x1, y1 in the current projection showing texture coordinates u0, v0 to u1, v1 of the texture
// bound now.
void DrawTexturedQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1);

// Light streaming out from a point: blurs what was drawn into targets[0] radially about centreX, centreY (0 to 1 each
// way, as texture coordinates run) in three passes of four copies each zoomed step times more than the last (64
// copies in all, the farthest step^63 times larger), ending in targets[1]; returns its texture. Drawing goes to the
// screen again afterwards (EndRenderTarget), with texturing off.
[[nodiscard]] GLuint BlurRadially(const std::array<RenderTarget, 2> &targets, float centreX, float centreY, float step);

}  // namespace render
