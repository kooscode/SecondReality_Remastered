// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The card shown for a part not remastered yet (parts.hpp): its 1993 name, the seconds into it, and a bar for how
// far through it the demo is, so the timing can be followed against the original.

#include <GL/gl.h>
#include <cstdio>

#include "parts/parts.hpp"
#include "render/text.hpp"

namespace parts {

void DrawPlaceholder(const demo::PartTime &time)
{
    glClearColor(0.03f, 0.03f, 0.06f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    render::BeginScreenSpace();
    float nameWidth = render::MeasureText(time.name, 6.0f);
    render::DrawText((1280.0f - nameWidth) / 2.0f, 260.0f, 6.0f, time.name, 0.8f, 0.85f, 1.0f);
    char seconds[48];
    std::snprintf(seconds, sizeof(seconds), "%.1f of %.1f s", time.seconds, time.length);
    float secondsWidth = render::MeasureText(seconds, 2.0f);
    render::DrawText((1280.0f - secondsWidth) / 2.0f, 380.0f, 2.0f, seconds, 0.5f, 0.55f, 0.7f);
    float share = time.length > 0.0 ? static_cast<float>(time.seconds / time.length) : 0.0f;
    glColor4f(0.25f, 0.3f, 0.45f, 1.0f);
    glBegin(GL_QUADS);
    glVertex2f(340.0f, 430.0f);
    glVertex2f(340.0f, 436.0f);
    glVertex2f(940.0f, 436.0f);
    glVertex2f(940.0f, 430.0f);
    glColor4f(0.6f, 0.7f, 1.0f, 1.0f);
    glVertex2f(340.0f, 430.0f);
    glVertex2f(340.0f, 436.0f);
    glVertex2f(340.0f + 600.0f * share, 436.0f);
    glVertex2f(340.0f + 600.0f * share, 430.0f);
    glEnd();
}

}  // namespace parts
