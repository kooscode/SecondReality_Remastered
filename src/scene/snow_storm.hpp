// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Driving snow over a 1280 x 720 screen (snow_storm.cpp), as TECHNO's troll and the title picture BEGLOGO and GLENZ show
// have it: flakes at three depths falling and blown sideways by a gusting wind, each a soft dot stretched along its
// motion (the near ones large, soft and streaked), added over what is there.

#pragma once

#include <GL/gl.h>

namespace scene {

// A depth of snow: how many flakes, their sizes in pixels, how fast they fall (pixels a second), how much of the wind
// they take, how bright they are, and the seed that scatters them.
struct SnowDepth {
    int flakes;
    float smallest;
    float largest;
    float fall;
    float windShare;
    float alpha;
    int seed;
};

inline constexpr SnowDepth FAR_SNOW{320, 2.5f, 5.0f, 45.0f, 0.5f, 0.8f, 1};
inline constexpr SnowDepth MID_SNOW{230, 5.0f, 12.0f, 95.0f, 1.0f, 1.0f, 2};
inline constexpr SnowDepth NEAR_SNOW{18, 40.0f, 90.0f, 240.0f, 2.2f, 0.3f, 3};

// The wind in pixels a second at seconds: a breeze with gusts.
[[nodiscard]] float SnowWind(float seconds);

// Adds a flake to the vertex batch (render/vertex_batch.hpp) as a soft dot stretched along its motion: its centre, size
// and velocity in pixels (a second), and its alpha. The caller binds the flake texture, blends and draws the batch.
void AddSnowStreak(float x, float y, float size, float velocityX, float velocityY, float alpha);

// Draws storm times depth's flakes (above 1 for more, scattered the same way; at most 1000 a depth) at seconds with the
// soft dot flake (render::MakeSoftDotTexture), brightness times their alpha, added, in the current projection (1280 x
// 720, y down) and matrices. Leaves blending and texturing off.
void DrawSnowDepth(GLuint flake, const SnowDepth &depth, float seconds, float storm, float brightness);

}  // namespace scene
