// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The night's reflections (night_reflections.hpp), worked out texel by texel at start-up.

#include "scene/night_reflections.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <xodk.hpp>

namespace scene {

namespace {

using xodk::math::Vector3;

uint32_t Hash(int x, int y)
{
    auto value = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    value = (value ^ (value >> 13)) * 1274126177u;
    return value ^ (value >> 16);
}

float HashUnit(int x, int y)
{
    return static_cast<float>(Hash(x, y) & 0xffffff) / 16777215.0f;
}

}  // namespace

GLuint MakeNightReflections()
{
    constexpr int SIZE = 64;
    std::vector<uint8_t> texels(SIZE * SIZE * 4);
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_CUBE_MAP, texture);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    for (int face = 0; face < 6; face++) {
        for (int y = 0; y < SIZE; y++) {
            for (int x = 0; x < SIZE; x++) {
                // The face's texel as a direction, as GL lays cube map faces out.
                float s = (static_cast<float>(x) + 0.5f) / SIZE * 2.0f - 1.0f;
                float t = (static_cast<float>(y) + 0.5f) / SIZE * 2.0f - 1.0f;
                const Vector3 directions[6] = {{1.0f, -t, -s}, {-1.0f, -t, s}, {s, 1.0f, t}, {s, -1.0f, -t}, {s, -t, 1.0f}, {-s, -t, -1.0f}};
                Vector3 direction = xodk::math::Normalize(directions[face]);
                float height = direction.z;
                Vector3 colour;
                if (height < 0.0f) {
                    // The land, lit by the moon, darker straight down.
                    colour = Vector3{0.16f, 0.18f, 0.27f} * (0.6f + 0.4f * std::exp(height * 3.0f));
                } else {
                    float glow = std::exp(-height * 9.0f);
                    colour = Vector3{0.02f, 0.025f, 0.07f} + Vector3{0.42f, 0.1f, 0.26f} * glow;
                    if (HashUnit(x + face * 97, y + 3000) > 0.985f && height > 0.15f)
                        colour = colour + Vector3{0.5f, 0.5f, 0.55f};
                }
                uint8_t *texel = &texels[static_cast<size_t>((y * SIZE + x) * 4)];
                texel[0] = static_cast<uint8_t>(std::clamp(colour.x, 0.0f, 1.0f) * 255.0f);
                texel[1] = static_cast<uint8_t>(std::clamp(colour.y, 0.0f, 1.0f) * 255.0f);
                texel[2] = static_cast<uint8_t>(std::clamp(colour.z, 0.0f, 1.0f) * 255.0f);
                texel[3] = 255;
            }
        }
        glTexImage2D(static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), 0, GL_RGBA8, SIZE, SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    }
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    return texture;
}

}  // namespace scene
