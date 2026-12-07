// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Value noise (noise.hpp): a hashed lattice, interpolated smoothly, summed over octaves whose lattices wrap at the tile.

#include "render/noise.hpp"

#include <cmath>
#include <cstdint>

namespace render {

namespace {

// A hash of a lattice point, 0 to 1.
float LatticeValue(int x, int y, int seed)
{
    uint32_t hash = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(seed) * 2246822519u;
    hash = (hash ^ (hash >> 13)) * 1274126177u;
    return static_cast<float>((hash ^ (hash >> 16)) & 0xFFFF) / 65535.0f;
}

// Smooth value noise that repeats every period lattice cells each way (a power of two), at a whole texel x, y of a tile
// size texels across (a power of two, at least period), at x and y times period / size; worked out in whole numbers, as
// the processor's x87 unit pays for each rounding of a float to a whole number.
float TexelValueNoise(int x, int y, int size, int period, int seed)
{
    int acrossCells = x * period;
    int downCells = y * period;
    // Floor division by the size (a power of two), for negative texels too.
    int left = (acrossCells >= 0 ? acrossCells : acrossCells - size + 1) / size;
    int top = (downCells >= 0 ? downCells : downCells - size + 1) / size;
    float across = static_cast<float>(acrossCells - left * size) / static_cast<float>(size);
    float down = static_cast<float>(downCells - top * size) / static_cast<float>(size);
    across = across * across * (3.0f - 2.0f * across);
    down = down * down * (3.0f - 2.0f * down);
    int mask = period - 1;
    int left0 = left & mask;
    int left1 = (left + 1) & mask;
    int top0 = top & mask;
    int top1 = (top + 1) & mask;
    float topLeft = LatticeValue(left0, top0, seed);
    float topRight = LatticeValue(left1, top0, seed);
    float bottomLeft = LatticeValue(left0, top1, seed);
    float bottomRight = LatticeValue(left1, top1, seed);
    float upper = topLeft + (topRight - topLeft) * across;
    float lower = bottomLeft + (bottomRight - bottomLeft) * across;
    return upper + (lower - upper) * down;
}

// A hash of a lattice point in space, 0 to 1.
float SpaceLatticeValue(int x, int y, int z, int seed)
{
    uint32_t hash = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(z) * 3266489917u +
                    static_cast<uint32_t>(seed) * 2246822519u;
    hash = (hash ^ (hash >> 13)) * 1274126177u;
    return static_cast<float>((hash ^ (hash >> 16)) & 0xFFFF) / 65535.0f;
}

// Smooth value noise in space, one octave.
float SpaceValueNoise(float x, float y, float z, int seed)
{
    int cellX = static_cast<int>(std::floor(x));
    int cellY = static_cast<int>(std::floor(y));
    int cellZ = static_cast<int>(std::floor(z));
    float shareX = x - static_cast<float>(cellX);
    float shareY = y - static_cast<float>(cellY);
    float shareZ = z - static_cast<float>(cellZ);
    shareX = shareX * shareX * (3.0f - 2.0f * shareX);
    shareY = shareY * shareY * (3.0f - 2.0f * shareY);
    shareZ = shareZ * shareZ * (3.0f - 2.0f * shareZ);
    float layers[2];
    for (int layer = 0; layer < 2; layer++) {
        int depth = cellZ + layer;
        float upper = SpaceLatticeValue(cellX, cellY, depth, seed) +
                      (SpaceLatticeValue(cellX + 1, cellY, depth, seed) - SpaceLatticeValue(cellX, cellY, depth, seed)) * shareX;
        float lower = SpaceLatticeValue(cellX, cellY + 1, depth, seed) +
                      (SpaceLatticeValue(cellX + 1, cellY + 1, depth, seed) - SpaceLatticeValue(cellX, cellY + 1, depth, seed)) * shareX;
        layers[layer] = upper + (lower - upper) * shareY;
    }
    return layers[0] + (layers[1] - layers[0]) * shareZ;
}

}  // namespace

float SpaceNoise(float x, float y, float z, int octaves, int seed)
{
    float sum = 0.0f;
    float total = 0.0f;
    float weight = 0.5f;
    float scale = 1.0f;
    for (int octave = 0; octave < octaves; octave++) {
        sum += weight * SpaceValueNoise(x * scale, y * scale, z * scale, seed + octave);
        total += weight;
        weight *= 0.5f;
        scale *= 2.0f;
    }
    return sum / total;
}

float TiledNoise(int x, int y, int size, int seed)
{
    float sum = 0.0f;
    float weight = 0.5f;
    int period = 4;
    for (int octave = 0; octave < 4; octave++) {
        sum += weight * TexelValueNoise(x, y, size, period, seed + octave);
        weight *= 0.5f;
        period *= 2;
    }
    return sum / 0.9375f;
}

}  // namespace render
