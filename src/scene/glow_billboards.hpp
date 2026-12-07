// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Glows of any size facing the camera (glow_billboards.cpp): engine flares, fireballs, smoke and halos. Point sprites
// stop at 63 pixels on the NV2A; these are quads, as large as the scene wants them.

#pragma once

#include <GL/gl.h>
#include <span>
#include <xodk.hpp>

namespace scene {

struct Glow {
    xodk::math::Vector3 position;  // in the world
    float size;                    // half the quad's side, in world units
    float red;
    float green;
    float blue;
    float alpha;
    float spin;                    // the quad's turn about the view direction, in radians
};

// A white glow fading from a bright core to nothing at its edge (alpha), size x size texels; delete it with
// glDeleteTextures.
[[nodiscard]] GLuint MakeGlowTexture(int size);

// A white puff of smoke: soft-edged, uneven, its alpha the smoke's density; delete it with glDeleteTextures.
[[nodiscard]] GLuint MakeSmokeTexture(int size);

// Draws the glows with texture, seen through view (world to eye; the projection already loaded), each moved toward the
// camera by pull times its size so it is not cut by the surface it sits on. additive true adds them (light), false
// blends them over (smoke). Depth is tested, not written.
void DrawGlows(std::span<const Glow> glows, const xodk::math::Matrix4 &view, GLuint texture, bool additive, float pull);

// The blend function for what is drawn over (additive false) or added (true), by its alpha. While drawing into a layer
// (BlendIntoLayer(true)) the target's alpha keeps how much of what lies behind the layer shows through (start it at 1):
// put the layer over the picture with glBlendFunc(GL_ONE, GL_SRC_ALPHA) and it is as if drawn there directly.
void BlendGlows(bool additive);
void BlendIntoLayer(bool into);

}  // namespace scene
