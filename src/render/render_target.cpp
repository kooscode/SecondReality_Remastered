// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Render targets (render_target.hpp), made as XODK's sdk/samples/showcase/neon_alley/passes.cpp makes its reflection's:
// a texture as the framebuffer object's colour attachment, with no depth.

#include "render/render_target.hpp"

#include <GL/glext.h>
#include <array>
#include <xodk.hpp>

#include "render/text.hpp"

namespace render {

RenderTarget CreateRenderTarget(int width, int height)
{
    RenderTarget target;
    target.width = width;
    target.height = height;
    glGenTextures(1, &target.texture);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Given as BGRA, the order the GPU draws in: an RGBA texture is turned round when first drawn into, reading its
    // write-combined memory back (about 90 ms for 640 x 360 on a 1.6).
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffersEXT(1, &target.framebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, target.texture, 0);
    GLenum status = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE_EXT) {
        xodk::debug::output::Print("render target %d x %d: not complete (0x%04X)\n", width, height, status);
        glDeleteFramebuffersEXT(1, &target.framebuffer);
        target.framebuffer = 0;
    }
    return target;
}

void FreeRenderTarget(RenderTarget &target)
{
    if (target.framebuffer != 0)
        glDeleteFramebuffersEXT(1, &target.framebuffer);
    glDeleteTextures(1, &target.texture);
    target = RenderTarget{};
}

void BeginRenderTarget(const RenderTarget &target)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glViewport(0, 0, target.width, target.height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

void EndRenderTarget()
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    BeginScreenSpace();
}

namespace {

// Four copies of texture, each zoomed step times more about the centre than the last, averaged in one draw: the four
// on four texture units, a quarter each added in NV_register_combiners, so the pass neither clears nor blends.
void DrawZoomedCopies(GLuint texture, float centreX, float centreY, float step)
{
    const GLfloat quarter[4] = {0.25f, 0.25f, 0.25f, 1.0f};
    std::array<float, 4> zooms = {};
    float zoom = 1.0f;
    for (int unit = 3; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, texture);
        glEnable(GL_TEXTURE_2D);
    }
    for (float &copy : zooms) {
        copy = zoom;
        zoom *= step;
    }
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, quarter);
    for (int stage = 0; stage < 2; stage++) {
        GLenum combiner = GL_COMBINER0_NV + static_cast<GLenum>(stage);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB + static_cast<GLenum>(2 * stage), GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB + static_cast<GLenum>(2 * stage), GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerOutputNV(combiner, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, stage == 0 ? GL_SPARE0_NV : GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE,
                           GL_FALSE);
    }
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    constexpr float CORNERS[4][2] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
    glBegin(GL_QUADS);
    for (const auto &corner : CORNERS) {
        for (size_t unit = 0; unit < zooms.size(); unit++) {
            glMultiTexCoord2f(GL_TEXTURE0 + static_cast<GLenum>(unit), centreX + (corner[0] - centreX) / zooms[unit],
                              centreY + (corner[1] - centreY) / zooms[unit]);
        }
        glVertex2f(corner[0], corner[1]);
    }
    glEnd();
    glDisable(GL_REGISTER_COMBINERS_NV);
    for (int unit = 3; unit >= 1; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisable(GL_TEXTURE_2D);
    }
    glActiveTexture(GL_TEXTURE0);
}

}  // namespace

GLuint BlurRadially(const std::array<RenderTarget, 2> &targets, float centreX, float centreY, float step)
{
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    for (size_t pass = 0; pass < 3; pass++) {
        BeginRenderTarget(targets[(pass + 1) % 2]);
        DrawZoomedCopies(targets[pass % 2].texture, centreX, centreY, step);
        step = step * step * step * step;
    }
    EndRenderTarget();
    glDisable(GL_TEXTURE_2D);
    return targets[1].texture;
}

void DrawTexturedQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1)
{
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0);
    glVertex2f(x0, y0);
    glTexCoord2f(u0, v1);
    glVertex2f(x0, y1);
    glTexCoord2f(u1, v1);
    glVertex2f(x1, y1);
    glTexCoord2f(u1, v0);
    glVertex2f(x1, y0);
    glEnd();
}

}  // namespace render
