// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The surfaces the vector parts' buildings and ships are made of (surface_textures.cpp), drawn at start-up: for each a
// colour texture (its alpha the glass of windows, or a hull's gloss) and a normal map for dot3 bump mapping, both
// repeating. Nothing is read from files: every texel is worked out from noise and patterns.

#pragma once

#include <GL/gl.h>
#include <cstdint>
#include <vector>
#include <xodk.hpp>

#include "render/compressed_texture.hpp"

namespace scene {

enum class Surface : uint8_t {
    OFFICE,       // concrete walls, a grid of windows in frames over sills, some lit
    GLASS_TOWER,  // a curtain wall of glass panes between metal mullions
    BRICK,        // brick courses with mortar, windows with white frames and stone sills
    CONCRETE,     // precast panels with seams and ribbon windows
    METAL,        // riveted metal panels, no windows
    ROOF,         // gravel and membrane seams, vents
    PAVING,       // stone slabs
    ASPHALT,      // streets: worn tarmac, no markings (they are painted on as a surface of their own)
    HULL,         // a ship's plating: sections, plates and panel lines, vents, trenches of machinery, grime; alpha its gloss
    BARK,         // a tree's bark: ridges between furrows
    CHROME,       // polished metal: half lit, half reflection (alpha a little over a half)
    ROAD_PAINT,   // a street's dashed middle line: s along it, a dash and the tarmac after it in each repeat
};

// A number from 0 to 1 hashed from a, b and seed: the same each time, as unrelated as noise to its neighbours'.
[[nodiscard]] float Random(uint32_t a, uint32_t b, uint32_t seed);

// The textures of a surface; delete them with DeleteSurface.
struct SurfaceTextures {
    GLuint colour = 0;  // RGB the surface's colour, alpha its glass (1) or, on a hull, its gloss
    GLuint normals = 0; // the surface's normals in its own frame: x along s, y along t, z out; 0 to 1 for -1 to 1
};

// Draws the surface's textures (tens of milliseconds each on the console's processor), its colour tinted by tint
// (1, 1, 1 none); the colour texture is DXT5-compressed. They are 256 texels square; a hull's are hullSize (256 for a
// small ship, 512 for one seen large: its plates the same size in texels, so four times as many).
[[nodiscard]] SurfaceTextures MakeSurface(Surface surface, xodk::math::Vector3 tint, int hullSize = 512);
void DeleteSurface(SurfaceTextures &textures);

// The two halves of MakeSurface, for a part's preparation (demo/preparation.hpp): the texels painted and compressed on
// any thread, then made textures on the main thread, which is quick.
struct SurfaceTexels {
    int size = 0;  // 0: no memory to paint it, a plain surface of plainTint instead
    bool hull = false;
    render::CompressedTexels colour;
    render::CompressedTexels compressedNormals;      // a building's
    std::vector<std::vector<uint8_t>> normalLevels;  // a hull's, uncompressed
    xodk::math::Vector3 plainTint;
};

[[nodiscard]] SurfaceTexels PaintSurfaceTexels(Surface surface, xodk::math::Vector3 tint, int hullSize = 512);
[[nodiscard]] SurfaceTextures UploadSurface(const SurfaceTexels &texels);

// A grey texture of fine plating (GL_LUMINANCE8, its average a half) to lay over a large hull's colour at a smaller
// repeat, doubled in the combiners: close up it adds plates within the plates, far away it fades to nothing.
[[nodiscard]] GLuint MakeHullDetail();

// Its halves: the texels (any thread; empty when there is no memory) and the texture (main thread).
[[nodiscard]] std::vector<uint8_t> PaintHullDetailTexels();
[[nodiscard]] GLuint UploadHullDetail(const std::vector<uint8_t> &texels);

// Leaf clusters for trees (DXT5, 512 x 512): four clusters two by two, each a few hundred small leaves round twigs,
// alpha their outline for the alpha test (0.5), the levels made so the leaves do not thin out with distance.
[[nodiscard]] GLuint MakeLeafTexture();

// Its halves: the levels compressed (any thread; none when there is no memory) and the texture (main thread).
[[nodiscard]] render::CompressedTexels PaintLeafTexels();
[[nodiscard]] GLuint UploadLeafTexture(const render::CompressedTexels &texels);

}  // namespace scene
