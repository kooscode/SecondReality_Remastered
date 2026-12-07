// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Value noise (noise.cpp), for textures the parts make themselves: clouds, mist, an aurora's rays.

#pragma once

namespace render {

// Four octaves of smooth value noise over a size x size tile (size a power of two, at least 32) that repeats
// seamlessly, at whole texel x, y; 0 to 1. Each seed gives other noise.
[[nodiscard]] float TiledNoise(int x, int y, int size, int seed);

// Octaves of smooth value noise in space at x, y, z (a lattice cell a unit across, each octave twice as fine and half
// as strong as the last), 0 to 1, for textures laid on spheres and sky boxes without seams. Each seed gives other noise.
[[nodiscard]] float SpaceNoise(float x, float y, float z, int octaves, int seed);

}  // namespace render
