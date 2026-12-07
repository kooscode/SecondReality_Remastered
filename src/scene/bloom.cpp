// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Bloom (bloom.hpp). The frame is drawn into a framebuffer object of the screen's size (a linear texture and depth
// buffer: XODK's glCopyTexSubImage reads the colour buffer back on the processor, far too slow for every frame), put
// on the screen, shrunk into a 256 x 128 framebuffer object through four filtered taps (each reading 2 x 2 texels, a
// box of 5 x 6 pixels) while the register combiners keep only the light over the threshold, blurred there across and
// down twice in growing steps (four taps a pass, between two textures), and added over the screen, stretched with
// filtering. Only the first and last passes cover the screen. With light drawn again (CreateLightBloom) the frame is
// drawn on the screen and what shines drawn again into the small target, which the threshold pass reads instead.

#include "scene/bloom.hpp"

#include <GL/gl.h>
#include <GL/glext.h>

namespace scene {

namespace {

constexpr int FRAME_WIDTH = 1280;
constexpr int FRAME_HEIGHT = 720;
constexpr int GLOW_WIDTH = 256;
constexpr int GLOW_HEIGHT = 128;

GLuint frameTexture = 0;
GLuint frameDepth = 0;
GLuint frameFramebuffer = 0;
GLuint glowTextures[2] = {0, 0};
GLuint glowFramebuffers[2] = {0, 0};
GLuint glowDepth = 0;  // the small target's depth buffer, for light drawn again (CreateLightBloom)
bool created = false;
float lightStrength = 1.0f;  // MakeBloomLight's
bool lightPending = false;   // made and not yet put in a picture (DrawPictureWithBloomLight)

GLuint MakeTexture(int width, int height, GLenum internalFormat, GLenum format)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), width, height, 0, format, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// --- The passes

// One general combiner stage's RGB: A x B + C x D into output, scaled; alpha unused.
void SetStage(int stage, GLenum a, GLenum aMapping, GLenum b, GLenum bMapping, GLenum c, GLenum cMapping, GLenum d, GLenum dMapping, GLenum output,
              GLenum scale)
{
    auto combiner = static_cast<GLenum>(GL_COMBINER0_NV + stage);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_A_NV, a, aMapping, GL_RGB);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_B_NV, b, bMapping, GL_RGB);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_C_NV, c, cMapping, GL_RGB);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_D_NV, d, dMapping, GL_RGB);
    glCombinerOutputNV(combiner, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, output, scale, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(combiner, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
}

// The combiners averaging the four units, then with a threshold above 0 keeping what is over it, doubled.
void SetUpAverage(float threshold)
{
    constexpr GLenum SAME = GL_UNSIGNED_IDENTITY_NV;
    constexpr GLenum ONE = GL_UNSIGNED_INVERT_NV;
    static const GLfloat QUARTER[4] = {0.25f, 0.25f, 0.25f, 1.0f};
    const GLfloat cut[4] = {threshold, threshold, threshold, 1.0f};
    SetStage(0, GL_TEXTURE0_ARB, SAME, GL_CONSTANT_COLOR0_NV, SAME, GL_TEXTURE1_ARB, SAME, GL_CONSTANT_COLOR0_NV, SAME, GL_SPARE0_NV, GL_NONE);
    SetStage(1, GL_TEXTURE2_ARB, SAME, GL_CONSTANT_COLOR0_NV, SAME, GL_TEXTURE3_ARB, SAME, GL_CONSTANT_COLOR0_NV, SAME, GL_SPARE1_NV, GL_NONE);
    SetStage(2, GL_SPARE0_NV, SAME, GL_ZERO, ONE, GL_SPARE1_NV, SAME, GL_ZERO, ONE, GL_SPARE0_NV, GL_NONE);
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, QUARTER);
    glCombinerStageParameterfvNV(GL_COMBINER1_NV, GL_CONSTANT_COLOR0_NV, QUARTER);
    int stages = 3;
    if (threshold > 0.0f) {
        SetStage(3, GL_SPARE0_NV, SAME, GL_ZERO, ONE, GL_CONSTANT_COLOR0_NV, GL_SIGNED_NEGATE_NV, GL_ZERO, ONE, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV);
        glCombinerStageParameterfvNV(GL_COMBINER3_NV, GL_CONSTANT_COLOR0_NV, cut);
        stages = 4;
    }
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, stages);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    // Final: spare 0 as it is (below 0 clamps to 0), opaque.
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, ONE, GL_ALPHA);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

// Draws source over the whole of the bound target (0 to 1 both ways) with the four units reading it at offsets (in
// the source's 0 to 1 coordinates).
void DrawTaps(GLuint source, const float offsets[4][2])
{
    for (int unit = 0; unit < 4; unit++) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, source);
        glEnable(GL_TEXTURE_2D);
    }
    static const float CORNERS[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    glBegin(GL_QUADS);
    for (const auto &corner : CORNERS) {
        for (int unit = 0; unit < 4; unit++)
            glMultiTexCoord2f(static_cast<GLenum>(GL_TEXTURE0 + unit), corner[0] + offsets[unit][0], corner[1] + offsets[unit][1]);
        glVertex2f(corner[0], corner[1]);
    }
    glEnd();
    for (int unit = 3; unit >= 0; unit--) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glDisable(GL_TEXTURE_2D);
    }
}

// A quad over the whole target, 0 to 1 both ways, with its texture coordinates the same.
void DrawWhole()
{
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f, 0.0f);
    glVertex2f(1.0f, 0.0f);
    glTexCoord2f(1.0f, 1.0f);
    glVertex2f(1.0f, 1.0f);
    glTexCoord2f(0.0f, 1.0f);
    glVertex2f(0.0f, 1.0f);
    glEnd();
}

// A blur pass from one glow texture into the other: four taps along (across, down) at 1 and 3 steps each way.
void Blur(int from, float across, float down)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowFramebuffers[1 - from]);
    const float offsets[4][2] = {{-3.0f * across, -3.0f * down}, {-1.0f * across, -1.0f * down}, {1.0f * across, 1.0f * down}, {3.0f * across, 3.0f * down}};
    DrawTaps(glowTextures[from], offsets);
}

// The state the passes over the glow textures need.
void StartPasses()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_ALPHA_TEST);
}

// Blurs glow texture from across and down, then again twice as wide; the result is in the same texture.
void BlurTwice(int from)
{
    SetUpAverage(0.0f);
    constexpr float TEXEL_ACROSS = 1.0f / GLOW_WIDTH;
    constexpr float TEXEL_DOWN = 1.0f / GLOW_HEIGHT;
    Blur(from, TEXEL_ACROSS, 0.0f);
    Blur(1 - from, 0.0f, TEXEL_DOWN);
    Blur(from, 2.0f * TEXEL_ACROSS, 0.0f);
    Blur(1 - from, 0.0f, 2.0f * TEXEL_DOWN);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
}

// Adds glow texture index over the screen, strength times.
void AddGlow(int index, float strength)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, FRAME_WIDTH, FRAME_HEIGHT);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, glowTextures[index]);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glColor4f(strength, strength, strength, 1.0f);
    DrawWhole();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
}

// Makes the two glow textures and their framebuffer objects; false when one is not complete.
bool MakeGlowTargets()
{
    bool complete = true;
    for (int index = 0; index < 2; index++) {
        glowTextures[index] = MakeTexture(GLOW_WIDTH, GLOW_HEIGHT, GL_RGBA8, GL_BGRA);
        glGenFramebuffersEXT(1, &glowFramebuffers[index]);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowFramebuffers[index]);
        glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, glowTextures[index], 0);
        complete = complete && glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
    }
    return complete;
}

}  // namespace

bool CreateBloom()
{
    if (created)
        return true;
    frameTexture = MakeTexture(FRAME_WIDTH, FRAME_HEIGHT, GL_RGBA8, GL_BGRA);
    glGenRenderbuffersEXT(1, &frameDepth);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, frameDepth);
    glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_DEPTH_COMPONENT24, FRAME_WIDTH, FRAME_HEIGHT);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, 0);
    glGenFramebuffersEXT(1, &frameFramebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, frameFramebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, frameTexture, 0);
    glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, frameDepth);
    bool complete = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
    complete = MakeGlowTargets() && complete;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    created = true;
    if (!complete)
        DestroyBloom();
    return complete;
}

void DestroyBloom()
{
    if (!created)
        return;
    glDeleteFramebuffersEXT(2, glowFramebuffers);
    glDeleteTextures(2, glowTextures);
    glDeleteFramebuffersEXT(1, &frameFramebuffer);
    glDeleteRenderbuffersEXT(1, &frameDepth);
    glDeleteRenderbuffersEXT(1, &glowDepth);
    glDeleteTextures(1, &frameTexture);
    glowDepth = 0;
    frameFramebuffer = 0;
    frameDepth = 0;
    glowFramebuffers[0] = 0;
    glowFramebuffers[1] = 0;
    glowTextures[0] = 0;
    glowTextures[1] = 0;
    frameTexture = 0;
    created = false;
}

void BeginBloomFrame()
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, created ? frameFramebuffer : 0);
    glViewport(0, 0, FRAME_WIDTH, FRAME_HEIGHT);
}

void FinishBloomFrame(float threshold, float strength)
{
    if (!created)
        return;
    StartPasses();

    // The frame onto the screen.
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, frameTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    DrawWhole();
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);

    // Shrink with the threshold: each tap 2 x 2 texels at a quarter step from the middle of the 5 x 6 box.
    glViewport(0, 0, GLOW_WIDTH, GLOW_HEIGHT);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowFramebuffers[0]);
    constexpr float PIXEL_ACROSS = 1.0f / FRAME_WIDTH;
    constexpr float PIXEL_DOWN = 1.0f / FRAME_HEIGHT;
    const float shrink[4][2] = {{-1.25f * PIXEL_ACROSS, -1.4f * PIXEL_DOWN},
                                {1.25f * PIXEL_ACROSS, -1.4f * PIXEL_DOWN},
                                {-1.25f * PIXEL_ACROSS, 1.4f * PIXEL_DOWN},
                                {1.25f * PIXEL_ACROSS, 1.4f * PIXEL_DOWN}};
    SetUpAverage(threshold);
    DrawTaps(frameTexture, shrink);
    // Blur across and down, then again twice as wide; added back over the frame.
    BlurTwice(0);
    AddGlow(0, strength);
}

bool CreateLightBloom()
{
    if (created)
        return true;
    bool complete = MakeGlowTargets();
    glGenRenderbuffersEXT(1, &glowDepth);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, glowDepth);
    glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_DEPTH_COMPONENT24, GLOW_WIDTH, GLOW_HEIGHT);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, 0);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowFramebuffers[0]);
    glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, glowDepth);
    complete = complete && glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    created = true;
    if (!complete)
        DestroyBloom();
    return complete;
}

void BeginBloomLight()
{
    if (!created)
        return;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowFramebuffers[0]);
    glViewport(0, 0, GLOW_WIDTH, GLOW_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void MakeBloomLight(float threshold, float strength)
{
    if (!created)
        return;
    StartPasses();
    // The light over the threshold into the other target, texel for texel (a wider tap would dim small lights under the
    // threshold).
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowFramebuffers[1]);
    const float same[4][2] = {};
    SetUpAverage(threshold);
    DrawTaps(glowTextures[0], same);
    BlurTwice(1);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, FRAME_WIDTH, FRAME_HEIGHT);
    glDepthMask(GL_TRUE);
    lightStrength = strength;
    lightPending = true;
}

void AddBloomLight()
{
    if (!created || !lightPending)
        return;
    lightPending = false;
    StartPasses();
    AddGlow(1, lightStrength);
}

void FinishBloomLight(float threshold, float strength)
{
    MakeBloomLight(threshold, strength);
    AddBloomLight();
}

bool DrawPictureWithBloomLight(GLuint picture, float right, float top)
{
    if (!created || !lightPending)
        return false;
    lightPending = false;
    constexpr GLenum SAME = GL_UNSIGNED_IDENTITY_NV;
    constexpr GLenum ONE = GL_UNSIGNED_INVERT_NV;
    const GLfloat strength[4] = {lightStrength, lightStrength, lightStrength, 1.0f};
    // The picture + the glow x strength, opaque.
    SetStage(0, GL_TEXTURE0_ARB, SAME, GL_ZERO, ONE, GL_TEXTURE1_ARB, SAME, GL_CONSTANT_COLOR0_NV, SAME, GL_SPARE0_NV, GL_NONE);
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, strength);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 1);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, ONE, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, ONE, GL_ALPHA);
    glEnable(GL_REGISTER_COMBINERS_NV);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, picture);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, glowTextures[1]);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    // The screen with y down (as render::BeginScreenSpace sets it); the glow texture's rows run up.
    glBegin(GL_QUADS);
    const float corners[4][2] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
    for (const auto &corner : corners) {
        glMultiTexCoord2f(GL_TEXTURE0, corner[0] * right, (1.0f - corner[1]) * top);
        glMultiTexCoord2f(GL_TEXTURE1, corner[0], 1.0f - corner[1]);
        glVertex2f(corner[0] * FRAME_WIDTH, corner[1] * FRAME_HEIGHT);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    return true;
}

void AddBloomLightWhereDrawn()
{
    if (!created)
        return;
    StartPasses();
    // A quad at a depth just short of the far end, passing only where something nearer was drawn.
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, glowTextures[1]);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glColor4f(lightStrength, lightStrength, lightStrength, 1.0f);
    constexpr float NEAR_THE_END = -0.99998f;  // glOrtho's z, -1 to 1 nearest to farthest reversed
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(0.0f, 0.0f, NEAR_THE_END);
    glTexCoord2f(1.0f, 0.0f);
    glVertex3f(1.0f, 0.0f, NEAR_THE_END);
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(1.0f, 1.0f, NEAR_THE_END);
    glTexCoord2f(0.0f, 1.0f);
    glVertex3f(0.0f, 1.0f, NEAR_THE_END);
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
}

}  // namespace scene
