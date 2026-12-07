// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// A deep-space sky (nebula_sky.cpp), as PLZPART's cube and 3DSINFLD's land have it: a nebula on a sky box round the eye
// (a cube map, which glossy surfaces can reflect too), stars in three layers turning at their own speeds as the sky
// drifts, so the near ones seem to pass the far ones, and a few bright ones with glows and diffraction spikes. The
// nebula's clouds are emission-coloured from a part's own hues, with bright cores and dark dust lanes, thickest along a
// band across the sky. One sky at a time: StartNebulaSky makes it, StopNebulaSky frees it.

#pragma once

#include <GL/gl.h>
#include <cstdint>
#include <vector>
#include <xodk.hpp>

#include "render/compressed_texture.hpp"

namespace scene {

// A part's nebula. Directions are in the sky's own axes (TurnNebulaSky turns them into the eye's).
struct NebulaLook {
    xodk::math::Vector3 band;         // the clouds gather along the great circle square to this axis (unit)
    xodk::math::Vector3 firstHue;     // the clouds' two hues, mixed by slow noise
    xodk::math::Vector3 secondHue;
    xodk::math::Vector3 accentHue;    // a warmer hue in patches along the band
    int seed;                         // other clouds for another seed
    float drift;                      // degrees a second the sky turns about the vertical
    float sway;                       // degrees its tilt sways by
    float startTurn;                  // degrees it starts turned by
    bool cloudsBelowHorizon;          // false: the sky box has no clouds below its horizon (a part's land hides them)
    // Called, when set, with each sky box texel's direction and colour (0 to 1 a channel); returns the colour to keep, so
    // a part can paint a glow or a planet into the sky its surfaces reflect. Called from the thread drawing the nebula.
    xodk::math::Vector3 (*finish)(xodk::math::Vector3 direction, xodk::math::Vector3 colour);
};

// The sky box's texels a face side.
inline constexpr int NEBULA_SIZE = 256;

// Makes the stars and the sky's textures for look; the nebula is drawn afterwards, by DrawNebulaRows a few rows at a
// time, or all at once by MakeNebulaTexels (on any thread, ahead) and UploadNebulaTexels or UploadCompressedNebula.
void StartNebulaSky(const NebulaLook &look);
void StopNebulaSky();

// Whether every face of the nebula is drawn and uploaded.
[[nodiscard]] bool NebulaReady();

// Draws rows more rows of the nebula, uploading each face (DXT1-compressed) as it is finished.
void DrawNebulaRows(int rows);

// Draws the whole nebula of sky into texels (RGB, the six faces in the cube map's order) without the GL, so a thread can
// draw it ahead, while another sky is on the screen; UploadNebulaTexels then makes them the sky box.
void MakeNebulaTexels(const NebulaLook &sky, std::vector<uint8_t> &texels);
void UploadNebulaTexels(const std::vector<uint8_t> &texels);

// The same in two steps that keep the main thread's part short: the texels compressed with their mipmaps, face by face
// (any thread), then the sky box made of the blocks (after StartNebulaSky).
[[nodiscard]] std::vector<render::CompressedTexels> CompressNebulaTexels(const std::vector<uint8_t> &texels);
void UploadCompressedNebula(const std::vector<render::CompressedTexels> &faces);

// The nebula of sky's colour along direction (unit, the sky's axes), 0 to 1 a channel, before its look's finish.
[[nodiscard]] xodk::math::Vector3 NebulaColour(const NebulaLook &sky, xodk::math::Vector3 direction);

// The sky box, a cube map (0 until StartNebulaSky).
[[nodiscard]] GLuint NebulaTexture();

// The sky's turn in the GL's eye space, seconds into the part, the camera turned right by cameraTurn (radians): the
// camera's turn, then the sky's sway and drift (drift times faster for a nearer star layer). Applies it to the matrix
// current. UnturnNebulaSky applies its inverse (drift 1), for reflections: eye-space directions into the sky's axes.
void TurnNebulaSky(float cameraTurn, double seconds, float drift);
void UnturnNebulaSky(float cameraTurn, double seconds);

// Draws the sky box and the stars round the eye, light bright (0 to 1), with the projection current and the modelview
// matrix holding the eye's own turn (the identity, or a camera's pitch and roll), which it leaves as it was; leaves the
// colour white. Draw it first: it writes no depth and tests none.
void DrawNebulaSky(float cameraTurn, double seconds, float light);

}  // namespace scene
