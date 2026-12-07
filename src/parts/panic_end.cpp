// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// PANICEND remastered: the television switched off. The 1993 part (WILDF's PANIC/SHUTDOWN.C, the port's panicend.cpp)
// took TECHNO's troll and, in its 70 Hz frames: squeezed the picture into a thinner and thinner band while its palette
// ran to white (frames 3 to 14), shrank the white line left on the middle row from both ends to the centre, three
// pixels a frame (to frame 61), pulsed the dot left there with cos(3 turns x n / 120) for 60 frames, waited a second,
// and the loader kept the screen black until the music's next order.
//
// Here the same on a picture tube: the picture collapses into a line of light with scanlines and an overexposed glow,
// the line closes to a dot that pulses as the 1993 one did and lingers, and the picture's ghost fades on the
// phosphor. The glow is the afterglow (render/afterglow.hpp); the picture is TECHNO's troll scene (troll_scene.hpp), its
// snow still falling as it collapses.

#include <GL/gl.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "parts/parts.hpp"
#include "parts/troll_scene.hpp"
#include "render/afterglow.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;

// --- The 1993 script, in 70 Hz frames since the part began

constexpr double COLLAPSE_START = 3.0;
constexpr double LINE_START = 14.0;
constexpr double DOT_START = 61.0;
constexpr double DOT_END = 121.0;
constexpr double LINGER_END = 191.0;  // the dot's last light, a second after its pulse
constexpr double GHOST_FADE = 30.0;   // the frames the picture's ghost takes to fade to a third

// TECHNO's scene, carried on: the troll landed this many seconds before PANICEND began.
constexpr float SECONDS_SINCE_LANDING = 6.706f;

// --- Textures

// Scanlines: every fourth line of the screen darker, multiplied over the collapsing picture.
GLuint MakeScanlines()
{
    constexpr int SIZE = 4;
    const uint8_t rows[SIZE] = {255, 235, 120, 200};
    std::vector<uint8_t> texels(SIZE * SIZE);
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++)
            texels[static_cast<size_t>(y * SIZE + x)] = rows[y];
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8, SIZE, SIZE, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return texture;
}

GLuint scanlines = 0;
GLuint softDot = 0;
bool glowReady = false;

// --- Drawing

void DrawRectangle(float left, float top, float right, float bottom)
{
    glVertex2f(left, top);
    glVertex2f(right, top);
    glVertex2f(right, bottom);
    glVertex2f(left, bottom);
}

// The scanlines multiplied over a band of the screen.
void DrawScanlines(float top, float bottom)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, scanlines);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_ZERO);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, top / 4.0f);
    glVertex2f(0.0f, top);
    glTexCoord2f(SCREEN_WIDTH / 4.0f, top / 4.0f);
    glVertex2f(SCREEN_WIDTH, top);
    glTexCoord2f(SCREEN_WIDTH / 4.0f, bottom / 4.0f);
    glVertex2f(SCREEN_WIDTH, bottom);
    glTexCoord2f(0.0f, bottom / 4.0f);
    glVertex2f(0.0f, bottom);
    glEnd();
    glDisable(GL_BLEND);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
}

// The troll's scene at seconds since he landed, squeezed to heightShare of the screen, running to white by whiteShare,
// stretched a little sideways as a tube's picture does when its deflection fails, its snow dimmed to snow.
void DrawCollapsingPicture(float seconds, float heightShare, float whiteShare, float snow, bool forGlow)
{
    parts::TrollView view;
    view.secondsSinceLanding = seconds;
    view.heightShare = heightShare;
    view.stretch = 1.0f + 0.08f * whiteShare;
    view.snow = snow;
    view.forGlow = forGlow;
    parts::DrawTrollScene(view);
    if (whiteShare <= 0.0f)
        return;
    float halfHeight = SCREEN_HEIGHT / 2.0f * heightShare;
    float top = SCREEN_HEIGHT / 2.0f - halfHeight;
    float bottom = SCREEN_HEIGHT / 2.0f + halfHeight;
    if (!forGlow && heightShare > 0.05f)
        DrawScanlines(top, bottom);
    // The run to white: white added over the band, a blue-white overexposure.
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDisable(GL_TEXTURE_2D);
    glColor4f(whiteShare * 0.95f, whiteShare, whiteShare, 1.0f);
    glBegin(GL_QUADS);
    DrawRectangle(0.0f, top, SCREEN_WIDTH, bottom);
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// A line of light across the middle row, widthShare of the screen wide, brightness 0 to 1.
void DrawLine(float widthShare, float brightness)
{
    float halfWidth = SCREEN_WIDTH / 2.0f * widthShare;
    float centreY = SCREEN_HEIGHT / 2.0f;
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDisable(GL_TEXTURE_2D);
    glBegin(GL_QUADS);
    // A blue-white halo a few lines tall, and the white core.
    glColor4f(0.25f * brightness, 0.35f * brightness, 0.55f * brightness, 1.0f);
    DrawRectangle(SCREEN_WIDTH / 2.0f - halfWidth - 6.0f, centreY - 7.0f, SCREEN_WIDTH / 2.0f + halfWidth + 6.0f, centreY + 7.0f);
    glColor4f(brightness, brightness, brightness, 1.0f);
    DrawRectangle(SCREEN_WIDTH / 2.0f - halfWidth, centreY - 2.0f, SCREEN_WIDTH / 2.0f + halfWidth, centreY + 2.0f);
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The dot in the middle: a soft halo of size pixels and a white core, brightness 0 to 1.
void DrawDot(float size, float brightness)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, softDot);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_QUADS);
    const float layers[3][4] = {
        {size * 4.0f, 0.35f, 0.5f, 0.8f},  // halo: its size, red, green, blue
        {size * 1.6f, 0.8f, 0.9f, 1.0f},
        {size * 0.6f, 1.0f, 1.0f, 1.0f},
    };
    for (const auto &layer : layers) {
        float half = layer[0] / 2.0f;
        glColor4f(layer[1], layer[2], layer[3], brightness);
        glTexCoord2f(0.0f, 0.0f);
        glVertex2f(SCREEN_WIDTH / 2.0f - half, SCREEN_HEIGHT / 2.0f - half);
        glTexCoord2f(1.0f, 0.0f);
        glVertex2f(SCREEN_WIDTH / 2.0f + half, SCREEN_HEIGHT / 2.0f - half);
        glTexCoord2f(1.0f, 1.0f);
        glVertex2f(SCREEN_WIDTH / 2.0f + half, SCREEN_HEIGHT / 2.0f + half);
        glTexCoord2f(0.0f, 1.0f);
        glVertex2f(SCREEN_WIDTH / 2.0f - half, SCREEN_HEIGHT / 2.0f + half);
    }
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The picture's ghost on the phosphor after it collapsed: a faint blue-green afterimage, fading.
void DrawGhost(double frames, float seconds)
{
    if (frames < LINE_START)
        return;
    auto fade = static_cast<float>(std::exp(-(frames - LINE_START) / GHOST_FADE));
    if (fade < 0.01f)
        return;
    parts::DrawTrollGhost(seconds, 0.04f * fade, 0.1f * fade, 0.09f * fade);
}

// The 1993 dot's pulse: cos over three half turns in 60 frames, from full to dark, full, dark.
float DotPulse(double frames)
{
    double turn = (frames - DOT_START) / 120.0 * 3.0 * 2.0 * std::numbers::pi;
    return static_cast<float>((std::cos(turn) * 31.0 + 32.0) / 63.0);
}

// The whole picture at frames since the part began.
void DrawSwitchOff(double frames, bool forGlow)
{
    float seconds = SECONDS_SINCE_LANDING + static_cast<float>(frames / demo::VGA_HZ);
    if (frames < COLLAPSE_START) {
        DrawCollapsingPicture(seconds, 1.0f, 0.0f, 1.0f, forGlow);
        return;
    }
    DrawGhost(frames, seconds);
    if (frames < LINE_START) {
        // Squeezed from the whole height to a line, faster at first, as the 1993 band shrank by a sixth a frame.
        auto share = static_cast<float>((frames - COLLAPSE_START) / (LINE_START - COLLAPSE_START));
        float height = std::pow(0.006f, std::pow(share, 0.6f));
        DrawCollapsingPicture(seconds, height, std::pow(share, 0.7f), 1.0f - share, forGlow);
        return;
    }
    if (frames < DOT_START) {
        // The line closes from both ends, a little faster as it goes.
        auto share = static_cast<float>((frames - LINE_START) / (DOT_START - LINE_START));
        float width = 1.08f * (1.0f - std::pow(share, 1.25f));
        DrawLine(std::max(width, 0.004f), 1.0f);
        DrawDot(24.0f, 0.4f + 0.6f * share);
        return;
    }
    if (frames < DOT_END) {
        DrawDot(24.0f, DotPulse(frames));
        return;
    }
    // The dot lingers on the phosphor, fading out.
    auto linger = static_cast<float>(std::clamp(1.0 - (frames - DOT_END) / (LINGER_END - DOT_END), 0.0, 1.0));
    if (linger > 0.0f)
        DrawDot(20.0f, 0.3f * linger * linger);
}

}  // namespace

namespace parts {

void StartPanicEnd()
{
    LoadTrollScene();
    scanlines = MakeScanlines();
    softDot = render::MakeSoftDotTexture(64);
    glowReady = render::CreateAfterglow();
}

void DrawPanicEnd(const demo::PartTime &time)
{
    double frames = time.ticks;
    if (glowReady && frames < LINGER_END) {
        render::BeginAfterglowCapture();
        DrawSwitchOff(frames, true);
        render::EndAfterglowCapture(frames < COLLAPSE_START ? 0.55f : 0.0f);
    }
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    render::BeginScreenSpace();
    DrawSwitchOff(frames, false);
    if (glowReady && frames < LINGER_END) {
        float strength = frames < COLLAPSE_START ? 0.45f : 0.9f;
        render::DrawAfterglow(strength, strength, 0.85f, 0.92f, 1.0f);
    }
}

void StopPanicEnd()
{
    FreeTrollScene();
    glDeleteTextures(1, &scanlines);
    glDeleteTextures(1, &softDot);
    scanlines = 0;
    softDot = 0;
    render::DestroyAfterglow();
    glowReady = false;
}

}  // namespace parts
