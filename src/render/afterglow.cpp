// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The afterglow (afterglow.hpp) through EXT_framebuffer_object, as XODK's gl_envmap sample draws its bloom: the capture
// at 320 x 180, a bright pass and a four-tap blur each way into its twin, then the same shrunk to 160 x 90 and blurred
// again for the wide glow. Each blur is one draw: the four taps on four texture units, weighted and added in
// NV_register_combiners, so no pass blends or clears; the tight and wide glows are put together small, and added over
// the screen as one texture. The targets are linear (sides that are not powers of two): their lines of 1280 and 640 bytes keep the NV2A's
// 64-byte pitch rule.

#include "render/afterglow.hpp"

#include <GL/gl.h>
#include <GL/glext.h>
#include <xodk.hpp>

#include "render/text.hpp"

namespace render {

namespace {

// --- Targets

constexpr int TIGHT_WIDTH = 320;
constexpr int TIGHT_HEIGHT = 180;
constexpr int WIDE_WIDTH = 160;
constexpr int WIDE_HEIGHT = 90;

// A texture with a framebuffer object drawing into it.
struct GlowTarget {
    GLuint texture = 0;
    GLuint framebuffer = 0;
    int width = 0;
    int height = 0;
};

// The capture and the tight glow, their blur's twin, the wide glow and its twin.
GlowTarget capture;
GlowTarget captureTwin;
GlowTarget wide;
GlowTarget wideTwin;

bool MakeTarget(GlowTarget &target, int width, int height)
{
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
        xodk::debug::output::Print("afterglow: a %d x %d target is incomplete (0x%04X)\n", width, height, status);
        return false;
    }
    return true;
}

void FreeTarget(GlowTarget &target)
{
    glDeleteFramebuffersEXT(1, &target.framebuffer);
    glDeleteTextures(1, &target.texture);
    target = GlowTarget{};
}

// --- Passes

// Starts drawing into target (the screen for null) in 0 to 1 units, y up, textured, nothing blended.
void BeginPass(const GlowTarget *target)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target != nullptr ? target->framebuffer : 0);
    if (target != nullptr)
        glViewport(0, 0, target->width, target->height);
    else
        glViewport(0, 0, 1280, 720);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

// The whole viewport, each of the first units texture units reading its texture moved by offsets[unit] (x, y) in
// texture coordinates.
void DrawOffsetQuad(int units, const float (*offsets)[2])
{
    constexpr float CORNERS[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    glBegin(GL_QUADS);
    for (const auto &corner : CORNERS) {
        for (int unit = 0; unit < units; unit++)
            glMultiTexCoord2f(GL_TEXTURE0 + static_cast<GLenum>(unit), corner[0] + offsets[unit][0], corner[1] + offsets[unit][1]);
        glVertex2f(corner[0], corner[1]);
    }
    glEnd();
}

// Binds texture on units 1 to count - 1 as well as on unit 0 (BeginPass's), each enabled; EndUnits disables them again.
void BindUnits(const GLuint *textures, int count)
{
    for (int unit = count - 1; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, textures[unit]);
        glEnable(GL_TEXTURE_2D);
    }
}

void EndUnits(int count)
{
    for (int unit = count - 1; unit >= 1; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisable(GL_TEXTURE_2D);
    }
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_REGISTER_COMBINERS_NV);
}

// One general combiner stage: output = first x firstWeight + second x secondWeight, in RGB, into output.
void WeighStage(GLenum stage, GLenum first, GLenum firstWeight, GLenum second, GLenum secondWeight, GLenum output, GLenum scale)
{
    glCombinerInputNV(stage, GL_RGB, GL_VARIABLE_A_NV, first, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(stage, GL_RGB, GL_VARIABLE_B_NV, firstWeight, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(stage, GL_RGB, GL_VARIABLE_C_NV, second, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(stage, GL_RGB, GL_VARIABLE_D_NV, secondWeight, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(stage, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, output, scale, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
}

// The final combiner: spare0 + spare1 (or spare0 alone), alpha 1.
void FinishWithSpares(bool both)
{
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, both ? GL_SPARE1_NV : GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
}

// The texture over the whole viewport, moved by (offsetX, offsetY) in texture coordinates.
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

// What is brighter than threshold, through GL_COMBINE's subtract: times two when there is a threshold, so what passes
// keeps its strength.
void BrightPass(const GlowTarget &from, const GlowTarget &to, float threshold)
{
    const GLfloat limit[4] = {threshold, threshold, threshold, 0.0f};
    BeginPass(&to);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_SUBTRACT);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_CONSTANT);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, limit);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, threshold > 0.0f ? 2.0f : 1.0f);
    DrawTextureQuad(from.texture, 0.0f, 0.0f);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

// Blurs from into to along (stepX, stepY) texels: four taps with weights 1, 3, 3, 1 (eighths) at 0.855 and 2.565
// texels each side, between texels, so each tap averages two by linear filtering: the spread of five binomial taps 1.5
// texels apart, reaching four texels each way, in one draw that writes every texel of to.
void BlurPass(const GlowTarget &from, const GlowTarget &to, float stepX, float stepY)
{
    constexpr float TAPS[4] = {-2.565f, -0.855f, 0.855f, 2.565f};
    const GLfloat outer[4] = {1.0f / 8.0f, 1.0f / 8.0f, 1.0f / 8.0f, 1.0f};
    const GLfloat inner[4] = {3.0f / 8.0f, 3.0f / 8.0f, 3.0f / 8.0f, 1.0f};
    BeginPass(&to);
    const GLuint textures[4] = {from.texture, from.texture, from.texture, from.texture};
    BindUnits(textures, 4);
    float offsets[4][2];
    for (int tap = 0; tap < 4; tap++) {
        offsets[tap][0] = TAPS[tap] * stepX / static_cast<float>(from.width);
        offsets[tap][1] = TAPS[tap] * stepY / static_cast<float>(from.height);
    }
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, outer);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, inner);
    WeighStage(GL_COMBINER0_NV, GL_TEXTURE0_ARB, GL_CONSTANT_COLOR0_NV, GL_TEXTURE1_ARB, GL_CONSTANT_COLOR1_NV, GL_SPARE0_NV, GL_NONE);
    WeighStage(GL_COMBINER1_NV, GL_TEXTURE2_ARB, GL_CONSTANT_COLOR1_NV, GL_TEXTURE3_ARB, GL_CONSTANT_COLOR0_NV, GL_SPARE1_NV, GL_NONE);
    FinishWithSpares(true);
    DrawOffsetQuad(4, offsets);
    EndUnits(4);
}

bool created = false;

}  // namespace

// --- The glow

bool CreateAfterglow()
{
    if (created)
        return true;
    created = MakeTarget(capture, TIGHT_WIDTH, TIGHT_HEIGHT) && MakeTarget(captureTwin, TIGHT_WIDTH, TIGHT_HEIGHT) &&
              MakeTarget(wide, WIDE_WIDTH, WIDE_HEIGHT) && MakeTarget(wideTwin, WIDE_WIDTH, WIDE_HEIGHT);
    if (!created)
        DestroyAfterglow();
    return created;
}

void DestroyAfterglow()
{
    FreeTarget(capture);
    FreeTarget(captureTwin);
    FreeTarget(wide);
    FreeTarget(wideTwin);
    created = false;
}

void BeginAfterglowCapture()
{
    if (!created)
        return;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, capture.framebuffer);
    glViewport(0, 0, TIGHT_WIDTH, TIGHT_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1280.0, 720.0, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

void EndAfterglowCapture(float threshold)
{
    if (!created) {
        BeginScreenSpace();
        return;
    }
    // The tight glow ends in captureTwin, the wide one in wideTwin.
    BrightPass(capture, captureTwin, threshold);
    BlurPass(captureTwin, capture, 1.0f, 0.0f);
    BlurPass(capture, captureTwin, 0.0f, 1.0f);
    BlurPass(captureTwin, wide, 0.0f, 1.0f);
    BlurPass(wide, wideTwin, 1.0f, 0.0f);
    BlurPass(wideTwin, wide, 0.0f, 1.0f);
    BlurPass(wide, wideTwin, 1.0f, 0.0f);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glDisable(GL_TEXTURE_2D);
    BeginScreenSpace();
}

namespace {

// The glow (DrawAfterglow) with flash added: the texture plus half the flash, doubled (GL_COMBINE's ADD and scale).
void DrawGlowAndFlash(float tight, float wideStrength, float red, float green, float blue, const float (&flash)[3])
{
    if (!created)
        return;
    // The tight and wide glows first put together at the capture's size (into the capture, free again), halved: the
    // strengths go up to about 1.2, and the screen's pass doubles them. Then one texture added over the screen.
    BeginPass(&capture);
    const GLuint textures[2] = {captureTwin.texture, wideTwin.texture};
    BindUnits(textures, 2);
    const GLfloat tightColour[4] = {tight * red / 2.0f, tight * green / 2.0f, tight * blue / 2.0f, 1.0f};
    const GLfloat wideColour[4] = {wideStrength * red / 2.0f, wideStrength * green / 2.0f, wideStrength * blue / 2.0f, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 1);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, tightColour);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, wideColour);
    WeighStage(GL_COMBINER0_NV, GL_TEXTURE0_ARB, GL_CONSTANT_COLOR0_NV, GL_TEXTURE1_ARB, GL_CONSTANT_COLOR1_NV, GL_SPARE0_NV, GL_NONE);
    FinishWithSpares(false);
    constexpr float NO_OFFSETS[2][2] = {};
    DrawOffsetQuad(2, NO_OFFSETS);
    EndUnits(2);
    BeginPass(nullptr);
    glBindTexture(GL_TEXTURE_2D, capture.texture);
    const GLfloat halfFlash[4] = {flash[0] / 2.0f, flash[1] / 2.0f, flash[2] / 2.0f, 0.0f};
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_ADD);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_CONSTANT);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, halfFlash);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 2.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    DrawTextureQuad(capture.texture, 0.0f, 0.0f);
    glDisable(GL_BLEND);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    BeginScreenSpace();
}

}  // namespace

void DrawAfterglow(float tight, float wideStrength, float red, float green, float blue)
{
    constexpr float NO_FLASH[3] = {0.0f, 0.0f, 0.0f};
    DrawGlowAndFlash(tight, wideStrength, red, green, blue, NO_FLASH);
}

void DrawAfterglowWithFlash(float tight, float wide, const float (&flash)[3])
{
    DrawGlowAndFlash(tight, wide, 1.0f, 1.0f, 1.0f, flash);
}

}  // namespace render
