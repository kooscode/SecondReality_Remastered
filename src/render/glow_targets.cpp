// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The afterglow (glow_targets.hpp), after XODK's gl_envmap sample: render targets through EXT_framebuffer_object, a blur of
// seven taps with binomial weights added up by blending, across then down, and the result added over the screen. The
// NV2A draws into swizzled targets of power-of-two sides with a depth buffer of the same kind, which these are.

#include "render/glow_targets.hpp"

#include <GL/glext.h>
#include <xodk.hpp>

namespace render {

namespace {

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;

// Starts drawing flat into target (the screen for 0) over a viewport of width x height, in 0 to 1 units.
void BeginFlat(GLuint framebuffer, int width, int height)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, framebuffer);
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
}

// The texture over the whole viewport, moved by (offsetX, offsetY) texture units.
void DrawTextureQuad(GLuint texture, float offsetX, float offsetY)
{
    glBindTexture(GL_TEXTURE_2D, texture);
    glBegin(GL_QUADS);
    glTexCoord2f(offsetX, offsetY);
    glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f + offsetX, offsetY);
    glVertex2f(1.0f, 0.0f);
    glTexCoord2f(1.0f + offsetX, 1.0f + offsetY);
    glVertex2f(1.0f, 1.0f);
    glTexCoord2f(offsetX, 1.0f + offsetY);
    glVertex2f(0.0f, 1.0f);
    glEnd();
}

// Blurs from into to along (stepX, stepY): seven taps with binomial weights.
void BlurPass(const TextureTarget &from, const TextureTarget &to, int width, int height, float stepX, float stepY)
{
    static const float WEIGHTS[7] = {1.0f / 64, 6.0f / 64, 15.0f / 64, 20.0f / 64, 15.0f / 64, 6.0f / 64, 1.0f / 64};
    BeginFlat(to.framebuffer, width, height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    for (int tap = 0; tap < 7; tap++) {
        float offset = static_cast<float>(tap - 3);
        glColor4f(WEIGHTS[tap], WEIGHTS[tap], WEIGHTS[tap], 1.0f);
        DrawTextureQuad(from.texture, offset * stepX, offset * stepY);
    }
}

}  // namespace

bool CreateTextureTarget(TextureTarget &target, int width, int height, bool withDepth)
{
    glGenTextures(1, &target.texture);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Given as BGRA, the order the GPU draws in: an RGBA texture is turned round when first drawn into (render/render_target.cpp).
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffersEXT(1, &target.framebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, target.texture, 0);
    if (withDepth) {
        glGenRenderbuffersEXT(1, &target.depth);
        glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, target.depth);
        glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_DEPTH24_STENCIL8_EXT, width, height);
        glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, target.depth);
    }
    GLenum status = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE_EXT) {
        xodk::debug::output::Print("afterglow: target %dx%d incomplete (0x%04X)\n", width, height, status);
        return false;
    }
    return true;
}

void DeleteTextureTarget(TextureTarget &target)
{
    glDeleteFramebuffersEXT(1, &target.framebuffer);
    glDeleteTextures(1, &target.texture);
    if (target.depth != 0)
        glDeleteRenderbuffersEXT(1, &target.depth);
    target = TextureTarget{};
}

bool CreateAfterglow(Afterglow &glow, int width, int height, bool withDepth)
{
    glow.width = width;
    glow.height = height;
    return CreateTextureTarget(glow.sources, width, height, withDepth) && CreateTextureTarget(glow.blurred, width, height, false);
}

void DeleteAfterglow(Afterglow &glow)
{
    DeleteTextureTarget(glow.sources);
    DeleteTextureTarget(glow.blurred);
}

void BeginAfterglow(const Afterglow &glow)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glow.sources.framebuffer);
    glViewport(0, 0, glow.width, glow.height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | (glow.sources.depth != 0 ? GL_DEPTH_BUFFER_BIT : 0));
}

void FinishAfterglow(const Afterglow &glow, float spread, float strength, const ScreenArea *within)
{
    float stepX = spread / static_cast<float>(glow.width);
    float stepY = spread / static_cast<float>(glow.height);
    BlurPass(glow.sources, glow.blurred, glow.width, glow.height, stepX, 0.0f);
    BlurPass(glow.blurred, glow.sources, glow.width, glow.height, 0.0f, stepY);
    BeginFlat(0, SCREEN_WIDTH, SCREEN_HEIGHT);
    bool nowhere = within != nullptr && (within->width <= 0 || within->height <= 0);
    if (!nowhere) {
        if (within != nullptr) {
            glEnable(GL_SCISSOR_TEST);
            glScissor(within->left, within->bottom, within->width, within->height);
        }
        float share = strength > 1.0f ? strength / 2.0f : strength;
        glColor4f(share, share, share, 1.0f);
        DrawTextureQuad(glow.sources.texture, 0.0f, 0.0f);
        if (strength > 1.0f)
            DrawTextureQuad(glow.sources.texture, 0.0f, 0.0f);
        glDisable(GL_SCISSOR_TEST);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
}

}  // namespace render
