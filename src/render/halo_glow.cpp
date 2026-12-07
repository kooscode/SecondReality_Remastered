// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The glow (halo_glow.hpp), as XODK's gl_envmap sample draws its bloom: two 256 x 128 textures drawn into through
// framebuffer objects (EXT_framebuffer_object); the bright pass is a GL_COMBINE subtract, the blur a seven-texel binomial
// read in three bilinear taps added up by blending, across and then down, twice, the second time with wider steps.

#include "render/halo_glow.hpp"

#include <GL/gl.h>
#include <GL/glext.h>

namespace render::halo {

namespace {

constexpr int TARGET_WIDTH = SOURCE_WIDTH;
constexpr int TARGET_HEIGHT = SOURCE_HEIGHT;
constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;

// A texture and the framebuffer object drawing into it.
struct Target {
    GLuint texture = 0;
    GLuint framebuffer = 0;
};

// The source and the bright pass go into the first, the blur passes go back and forth between them.
Target targets[2];
bool ready = false;

// --- Targets

bool MakeTarget(Target &target)
{
    glGenTextures(1, &target.texture);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TARGET_WIDTH, TARGET_HEIGHT, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffersEXT(1, &target.framebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, target.texture, 0);
    GLenum status = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    return status == GL_FRAMEBUFFER_COMPLETE_EXT;
}

void DeleteTarget(Target &target)
{
    if (target.framebuffer != 0)
        glDeleteFramebuffersEXT(1, &target.framebuffer);
    if (target.texture != 0)
        glDeleteTextures(1, &target.texture);
    target = Target{};
}

// --- Passes

// Binds target (or the screen for nullptr) with its viewport and a 0 to 1 projection, flat and textured on unit 0.
void BeginFlat(const Target *target)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target != nullptr ? target->framebuffer : 0);
    if (target != nullptr)
        glViewport(0, 0, TARGET_WIDTH, TARGET_HEIGHT);
    else
        glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
}

// Draws texture over the whole viewport, moved by (offsetX, offsetY) in texture coordinates.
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

// (source - threshold) x 4 from the first target into the second.
void BrightPass(float threshold)
{
    const GLfloat level[4] = {threshold, threshold, threshold, 1.0f};
    BeginFlat(&targets[1]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_SUBTRACT);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_CONSTANT);
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, level);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 4.0f);
    DrawTextureQuad(targets[0].texture, 0.0f, 0.0f);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

// Blurs from into to along (stepX, stepY) in texels: the binomial weights 6, 15, 20, 15, 6 (the outermost 1s left out,
// the rest scaled to sum to one), each side's 6 and 15 read in one bilinear tap between them: three taps, added up by
// blending, where seven texel reads would take seven.
void BlurPass(const Target &from, const Target &to, float stepX, float stepY)
{
    constexpr float SIDE_OFFSET = 1.0f + 6.0f / 21.0f;
    static const float OFFSETS[3] = {-SIDE_OFFSET, 0.0f, SIDE_OFFSET};
    static const float WEIGHTS[3] = {21.0f / 62, 20.0f / 62, 21.0f / 62};
    BeginFlat(&to);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int tap = 0; tap < 3; tap++) {
        glColor4f(WEIGHTS[tap], WEIGHTS[tap], WEIGHTS[tap], 1.0f);
        DrawTextureQuad(from.texture, OFFSETS[tap] * stepX / TARGET_WIDTH, OFFSETS[tap] * stepY / TARGET_HEIGHT);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
}

}  // namespace

// --- The glow

bool Create()
{
    ready = MakeTarget(targets[0]) && MakeTarget(targets[1]);
    if (!ready)
        Destroy();
    return ready;
}

void Destroy()
{
    DeleteTarget(targets[0]);
    DeleteTarget(targets[1]);
    ready = false;
}

void BeginSource()
{
    if (!ready)
        return;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, targets[0].framebuffer);
    glViewport(0, 0, TARGET_WIDTH, TARGET_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void EndSource()
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
}

void AddToScreen(float threshold, float strength)
{
    if (!ready) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
        glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        return;
    }
    BrightPass(threshold);
    BlurPass(targets[1], targets[0], 1.5f, 0.0f);
    BlurPass(targets[0], targets[1], 0.0f, 1.5f);
    BlurPass(targets[1], targets[0], 3.5f, 0.0f);
    BlurPass(targets[0], targets[1], 0.0f, 3.5f);
    BeginFlat(nullptr);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glColor4f(strength, strength, strength, 1.0f);
    DrawTextureQuad(targets[1].texture, 0.0f, 0.0f);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace render::halo
