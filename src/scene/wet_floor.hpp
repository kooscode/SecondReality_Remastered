// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Wet stone floors (wet_floor.cpp), as GLENZ's chessboard and MINVBALL's floor are made: two-tone squares of stone,
// clouded, veined, grained, pitted and worn, wet with puddles, drawn in one pass through the texture shaders and seven
// register combiners: lit per pixel through their bump map, with a lamp's sharp highlights glinting on the wet bumps,
// mirroring a reflection (drawn by the part into a target) read where the stone's slopes push it (sharp in the puddles,
// rough elsewhere), as XODK's neon_alley sample reads its puddles, and fading into the fog.

#pragma once

#include <GL/gl.h>
#include <cstdint>
#include <span>
#include <vector>
#include <xodk.hpp>

#include "render/compressed_texture.hpp"

namespace scene {

// The stone's two tones and their veins, the grout between the squares, and how much each tone mirrors (0 to 1).
struct StoneColours {
    xodk::math::Vector3 lightStone;
    xodk::math::Vector3 lightVein;
    xodk::math::Vector3 darkStone;
    xodk::math::Vector3 darkVein;
    xodk::math::Vector3 grout;
    float lightGloss;
    float darkGloss;
};

// The stone's textures, two by two squares repeating: its colour (alpha how much it mirrors), its normals for dot3
// lighting, and its slopes as offsets for the reflection (the texture shader's DSDT format).
struct WetStone {
    GLuint colour = 0;
    GLuint normals = 0;
    GLuint offsets = 0;
};

// The stone's texels, worked out ahead of its textures: the colour compressed with its mipmaps, the normals' mipmap
// levels, the offsets.
struct WetStoneTexels {
    int size = 0;
    render::CompressedTexels colour;
    std::vector<std::vector<uint8_t>> normalLevels;
    std::vector<std::vector<int8_t>> offsetLevels;  // mipmapped, so the far floor's offset reads stay in the texture cache
};

// Works out the stone's texels size texels across (a power of two; over a second for 256 on the console's processor):
// any thread, for a part's preparation (demo/preparation.hpp).
[[nodiscard]] WetStoneTexels MakeWetStoneTexels(const StoneColours &colours, int size);

// The texels as the stone's textures (main thread, a moment); delete them with DeleteWetStone.
[[nodiscard]] WetStone UploadWetStone(const WetStoneTexels &texels);

// Both at once.
[[nodiscard]] WetStone MakeWetStone(const StoneColours &colours, int size);
void DeleteWetStone(WetStone &stone);

// A vertex of a floor. The part works out each one's place, the stone's coordinates (a square is half a texture), where
// it shows on the screen (0 to 1 from the bottom left, where the reflection is read), the light on it (halved: the
// combiners double it) and in alpha the share it mirrors (its Fresnel), and SetHalfway's vector.
struct WetFloorVertex {
    float position[3];
    float stone[2];
    float screen[2];
    float light[4];
    float halfway[3];
};

// Sets vertex's half-way vector between the lamp and the eye from halfway, a unit vector in a world with y down (the
// 1993 parts' axes) whose floor is level.
void SetHalfway(WetFloorVertex &vertex, xodk::math::Vector3 halfway);

// The lamp's highlights' colour and the fog's colour, with where it starts and is whole (distance from the eye).
struct WetFloorLight {
    xodk::math::Vector3 shine;
    xodk::math::Vector3 haze;
    float hazeStart;
    float hazeEnd;
};

// Draws vertexCount vertices from vertexBuffer (WetFloorVertex each) as the triangles of indices, with the camera set
// now, reading reflection (a texture of the screen's view, 0 to 1 each way) where the stone pushes it. The caller sets
// the depth test; texturing, combiners and fog are off again afterwards.
void DrawWetFloor(const WetStone &stone, GLuint reflection, GLuint vertexBuffer, GLuint vertexCount, std::span<const uint16_t> indices,
                  const WetFloorLight &light);

}  // namespace scene
