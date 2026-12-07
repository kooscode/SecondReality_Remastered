// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Point sprites (sprites.hpp) through ARB_point_sprite and ARB_point_parameters. The NV2A replaces the texture
// coordinates of units 0 and 3 only, so the dot is on unit 0.

#include "render/sprites.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace render {

GLuint MakeSoftDotTexture(int size)
{
    std::vector<GLubyte> pixels(static_cast<size_t>(size * size * 4));
    float half = static_cast<float>(size) / 2.0f;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (static_cast<float>(x) + 0.5f - half) / half;
            float dy = (static_cast<float>(y) + 0.5f - half) / half;
            float edge = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
            GLubyte *pixel = &pixels[static_cast<size_t>((y * size + x) * 4)];
            pixel[0] = 255;
            pixel[1] = 255;
            pixel[2] = 255;
            pixel[3] = static_cast<GLubyte>(255.0f * edge * edge);
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return texture;
}

void BeginDots(GLuint dot, float fullSizeDistance)
{
    // Size divided by sqrt(a + b d + c d^2): with c alone, size * fullSizeDistance / d.
    const GLfloat attenuation[3] = {0.0f, 0.0f, 1.0f / (fullSizeDistance * fullSizeDistance)};
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, dot);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexEnvi(GL_POINT_SPRITE, GL_COORD_REPLACE, GL_TRUE);
    glEnable(GL_POINT_SPRITE);
    glPointParameterfv(GL_POINT_DISTANCE_ATTENUATION, attenuation);
    glPointParameterf(GL_POINT_SIZE_MIN, 1.0f);
    glPointParameterf(GL_POINT_SIZE_MAX, 63.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
}

void EndDots()
{
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_POINT_SPRITE);
    glTexEnvi(GL_POINT_SPRITE, GL_COORD_REPLACE, GL_FALSE);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace render
