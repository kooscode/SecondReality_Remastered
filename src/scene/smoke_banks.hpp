// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Smoke banks (smoke_banks.cpp), as GLENZ's red light and MINVBALL's floor have them: smoke billowing low over a floor
// from the left and the right, a few large soft puffs a side, each a quad facing the eye that shows a piece of one
// cloudy texture, turning, drifting and swelling slowly, added over the scene. The puffs fade out toward their bottoms,
// which stand on the floor, so they never cut it.

#pragma once

#include <GL/gl.h>
#include <xodk.hpp>

#include "render/render_target.hpp"

namespace scene {

// The cloud the puffs show (a small luminance and alpha texture); delete it with glDeleteTextures.
[[nodiscard]] GLuint MakeSmokeTexture();

// Where the banks stand, in the eye's axes with y down and z away from the eye (as the 1993 parts' worlds): scale
// times GLENZ's sizes (its puffs 7000 to 12000 wide, 3800 to 8600 from the middle across), the nearest puff
// nearDepth away and each next one depthStep farther.
struct SmokeLayout {
    float scale;
    float nearDepth;
    float depthStep;
};

// Draws the banks with the modelview set to the eye's axes (y down, z away), standing on the floor at floorY, rolledIn
// (0 to 1) of the way in from beyond the sides, density (0 to 1) of their full density, seconds into their drift, the
// left and right ones lit leftColour and rightColour at full density. Not depth tested; blending is off afterwards.
void DrawSmokeBanks(GLuint texture, const SmokeLayout &layout, float floorY, float rolledIn, float density, float seconds,
                    xodk::math::Vector3 leftColour, xodk::math::Vector3 rightColour);

// Smoke drawn small: the banks cover the screen several times over, more fill than the GPU can afford at the screen's
// size, and are soft enough to draw at a fraction of it. BeginSmallSmoke binds target and clears it to black; the caller
// sets its camera for the target's size and draws the banks; AddSmallSmoke draws on the screen again (screenWidth x
// screenHeight) and adds the target over the whole of it, which looks as the banks added there would. Leaves texturing,
// blending and the depth test off and the matrices for the caller to set again.
void BeginSmallSmoke(const render::RenderTarget &target);
void AddSmallSmoke(const render::RenderTarget &target, int screenWidth, int screenHeight);

}  // namespace scene
