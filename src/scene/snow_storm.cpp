// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Driving snow (snow_storm.hpp).

#include "scene/snow_storm.hpp"

#include <cmath>
#include <cstdint>

#include "render/vertex_batch.hpp"

namespace scene {

namespace {

constexpr float TAU = 6.2831853f;

// A number 0 to 1 fixed by flake and which: where a flake starts, how near it is, its phase.
float FixedRandom(int flake, int which)
{
    uint32_t value = static_cast<uint32_t>(flake) * 2654435761u + static_cast<uint32_t>(which) * 40503u + 977u;
    value ^= value >> 15;
    value *= 2246822519u;
    value ^= value >> 13;
    value *= 3266489917u;
    value ^= value >> 16;
    return static_cast<float>(value & 0xFFFF) / 65535.0f;
}

// How far the wind has blown by seconds (SnowWind's integral).
float WindTravel(float seconds)
{
    return 70.0f * seconds + 80.0f * (seconds - std::sin(seconds * 0.8f) / 0.8f);
}

}  // namespace

float SnowWind(float seconds)
{
    return 70.0f + 80.0f * (1.0f - std::cos(seconds * 0.8f)) * (0.6f + 0.4f * std::sin(seconds * 0.37f));
}

void AddSnowStreak(float x, float y, float size, float velocityX, float velocityY, float alpha)
{
    float speed = std::sqrt(velocityX * velocityX + velocityY * velocityY);
    float alongX = speed > 1.0f ? velocityX / speed : 0.0f;
    float alongY = speed > 1.0f ? velocityY / speed : 1.0f;
    float length = (size + speed / 60.0f) / 2.0f;
    float width = size / 2.0f;
    render::SetBatchColour(0.86f, 0.92f, 1.0f, alpha * std::sqrt(size / (size + speed / 60.0f)));
    render::AddBatchVertex(x - alongX * length + alongY * width, y - alongY * length - alongX * width, 0.0f, 0.0f);
    render::AddBatchVertex(x + alongX * length + alongY * width, y + alongY * length - alongX * width, 1.0f, 0.0f);
    render::AddBatchVertex(x + alongX * length - alongY * width, y + alongY * length + alongX * width, 1.0f, 1.0f);
    render::AddBatchVertex(x - alongX * length - alongY * width, y - alongY * length + alongX * width, 0.0f, 1.0f);
}

void DrawSnowDepth(GLuint flake, const SnowDepth &depth, float seconds, float storm, float brightness)
{
    auto shown = static_cast<int>(static_cast<float>(depth.flakes) * storm);
    float wind = SnowWind(seconds);
    float travel = WindTravel(seconds);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, flake);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    for (int index = 0; index < shown; index++) {
        int id = index + depth.seed * 1000;
        float nearness = FixedRandom(id, 1);
        float size = depth.smallest + (depth.largest - depth.smallest) * nearness;
        float speed = 0.7f + 0.6f * nearness;
        float phase = TAU * FixedRandom(id, 2);
        float swayRate = 0.8f + FixedRandom(id, 5);
        float sway = 18.0f * std::sin(swayRate * seconds + phase);
        float x = 1500.0f * FixedRandom(id, 3) + travel * depth.windShare * speed + sway;
        float y = 860.0f * FixedRandom(id, 4) + depth.fall * speed * seconds;
        x = std::fmod(x, 1500.0f) - 110.0f;
        y = std::fmod(y, 860.0f) - 70.0f;
        float velocityX = wind * depth.windShare * speed + 18.0f * swayRate * std::cos(swayRate * seconds + phase);
        float velocityY = depth.fall * speed;
        AddSnowStreak(x, y, size, velocityX, velocityY, depth.alpha * brightness * (0.5f + 0.5f * nearness));
    }
    render::DrawBatch(GL_QUADS);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace scene
