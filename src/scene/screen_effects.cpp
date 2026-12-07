// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Whole-screen layers (screen_effects.hpp), drawn in the 1280 x 720 screen space of render/text.hpp.

#include "scene/screen_effects.hpp"

#include <GL/gl.h>

#include "render/text.hpp"

namespace scene {

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;

}  // namespace

void DrawScreenGradient(std::span<const GradientStop> stops)
{
    if (stops.size() < 2)
        return;
    render::BeginScreenSpace();
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_FOG);
    glDepthMask(GL_FALSE);
    glShadeModel(GL_SMOOTH);
    glBegin(GL_QUAD_STRIP);
    for (const GradientStop &stop : stops) {
        glColor4f(stop.red, stop.green, stop.blue, 1.0f);
        glVertex2f(0.0f, stop.height * SCREEN_HEIGHT);
        glVertex2f(SCREEN_WIDTH, stop.height * SCREEN_HEIGHT);
    }
    glEnd();
    glDepthMask(GL_TRUE);
}

void DrawScreenTint(float red, float green, float blue, float amount)
{
    if (amount <= 0.0f)
        return;
    render::BeginScreenSpace();
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_FOG);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(red, green, blue, amount > 1.0f ? 1.0f : amount);
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glVertex2f(SCREEN_WIDTH, 0.0f);
    glEnd();
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

}  // namespace scene
