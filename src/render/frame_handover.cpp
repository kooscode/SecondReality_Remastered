// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The handover of a part's last frame (frame_handover.hpp), through a texture target of render/glow_targets.hpp.

#include "render/frame_handover.hpp"

#include <GL/gl.h>
#include <GL/glext.h>

#include "render/glow_targets.hpp"
#include "render/text.hpp"

namespace render {

namespace {

constexpr int HANDOVER_WIDTH = 1024;
constexpr int HANDOVER_HEIGHT = 512;
constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;

TextureTarget handover;
bool made = false;    // the target exists
bool handed = false;  // a frame has been drawn into it

}  // namespace

bool BeginHandover()
{
    if (!made) {
        made = CreateTextureTarget(handover, HANDOVER_WIDTH, HANDOVER_HEIGHT, true);
        if (!made) {
            DeleteTextureTarget(handover);
            return false;
        }
    }
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, handover.framebuffer);
    glViewport(0, 0, HANDOVER_WIDTH, HANDOVER_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    handed = true;
    return true;
}

void EndHandover()
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
}

bool HasHandover()
{
    return made && handed;
}

void DrawHandover(float alpha)
{
    if (!HasHandover() || alpha <= 0.0f)
        return;
    BeginScreenSpace();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, handover.texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1.0f, 1.0f, 1.0f, alpha);
    // Screen space runs down from the top; the texture's rows up from the bottom.
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 1.0f);
    glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f, 1.0f);
    glVertex2f(SCREEN_WIDTH, 0.0f);
    glTexCoord2f(1.0f, 0.0f);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void FreeHandover()
{
    if (made)
        DeleteTextureTarget(handover);
    made = false;
    handed = false;
}

}  // namespace render
