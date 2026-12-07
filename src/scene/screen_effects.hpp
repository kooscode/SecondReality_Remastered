// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Whole-screen layers for the vector parts (screen_effects.cpp): skies drawn as gradients, and the flashes and fades to
// white the 1993 parts made with their palettes.

#pragma once

#include <span>

namespace scene {

// A colour at a height on the screen: 0 the top, 1 the bottom.
struct GradientStop {
    float height;
    float red;
    float green;
    float blue;
};

// Fills the screen with colours blended between the stops (in order of height), without depth.
void DrawScreenGradient(std::span<const GradientStop> stops);

// Blends a colour over the whole screen, amount 0 (nothing) to 1 (the colour alone): the 1993 fades to white were the
// palette blended toward white this way.
void DrawScreenTint(float red, float green, float blue, float amount);

}  // namespace scene
