// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Repeatable scatter for particles and starfields: a number from a seed alone, so a particle's place at any moment
// follows from its index and the time, and a part looks the same however it was reached (started late, or a frame
// dropped).

#pragma once

#include <cstdint>

namespace render {

// A number from 0 to 1 (below 1) for seed, well mixed (an integer hash), the same for the same seed.
inline float ScatterRandom(uint32_t seed)
{
    seed ^= seed >> 16;
    seed *= 0x7feb352dU;
    seed ^= seed >> 15;
    seed *= 0x846ca68bU;
    seed ^= seed >> 16;
    return static_cast<float>(seed & 0xffffffU) / static_cast<float>(0x1000000);
}

}  // namespace render
