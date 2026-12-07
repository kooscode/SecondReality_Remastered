// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// BEGLOGO remastered: the title picture. The 1993 part (PSI's BEG/BEG.C, the port's beglogo.cpp) turns the screen white
// for 32 VGA ticks, then fades its palette from white to the picture's over 128 ticks. Here the same flash and fade
// reveal the redrawn picture 03 (or the 1993 one), drifting slowly closer, while light rays stream out of it from behind
// the beast's head (a radial blur made small in render targets: three passes of four zoomed copies, 64 in all) and
// die away as the fade ends; a blizzard blows across in front (scene/snow_storm.hpp), carried on by GLENZ.

#include <GL/gl.h>
#include <GL/glext.h>
#include <xodk.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "parts/parts.hpp"
#include "render/picture.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"
#include "scene/snow_storm.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr int TITLE_PICTURE = 3;

// --- The 1993 timing

constexpr double WHITE_SECONDS = 32.0 / demo::VGA_HZ;
constexpr double FADE_SECONDS = 128.0 / demo::VGA_HZ;

float Ease(double seconds, double start, double end)
{
    double share = std::clamp((seconds - start) / (end - start), 0.0, 1.0);
    return static_cast<float>(share * share * (3.0 - 2.0 * share));
}

// --- The picture

const render::Picture *title = nullptr;

// The part of the picture the screen shows, zoom times larger about the middle, in texture coordinates: the picture's
// full height at its own shape; a picture narrower than 16:9 has its edge colours stretched to the sides (the 1993
// picture's white).
struct Window {
    float left;
    float top;
    float right;
    float bottom;
};

Window ShownPart(float zoom)
{
    float aspect = static_cast<float>(title->width) / static_cast<float>(title->height);
    float across = SCREEN_WIDTH / SCREEN_HEIGHT / aspect / zoom;
    float down = 1.0f / zoom;
    return Window{0.5f - across / 2.0f, 0.5f - down / 2.0f, 0.5f + across / 2.0f, 0.5f + down / 2.0f};
}

void DrawTitle(float zoom)
{
    Window shown = ShownPart(zoom);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, title->texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    render::DrawTexturedQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, shown.left, shown.top, shown.right, shown.bottom);
    glDisable(GL_TEXTURE_2D);
}

// --- The light rays

constexpr int RAY_WIDTH = 512;
constexpr int RAY_HEIGHT = 256;
// Where the rays come from, on the screen (0 to 1 each way): behind the beast's head.
constexpr float RAY_CENTRE_X = 0.5f;
constexpr float RAY_CENTRE_Y = 0.36f;
constexpr float RAY_STEP = 1.011f;

std::array<render::RenderTarget, 2> rayTargets;

// The picture, its brightness squared so its light parts stream most, blurred out from the centre: the rays' texture.
GLuint MakeRays(float zoom)
{
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    render::BeginRenderTarget(rayTargets[0]);
    glBindTexture(GL_TEXTURE_2D, title->texture);
    Window shown = ShownPart(zoom);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    render::DrawTexturedQuad(0.0f, 0.0f, 1.0f, 1.0f, shown.left, shown.top, shown.right, shown.bottom);
    glEnable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_ZERO);
    render::DrawTexturedQuad(0.0f, 0.0f, 1.0f, 1.0f, shown.left, shown.top, shown.right, shown.bottom);
    glDisable(GL_BLEND);
    return render::BlurRadially(rayTargets, RAY_CENTRE_X, RAY_CENTRE_Y, RAY_STEP);
}

void DrawRays(GLuint rays, float strength)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, rays);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glColor4f(strength * 0.8f, strength * 0.9f, strength, 1.0f);
    render::DrawTexturedQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The flash

void DrawWhite(float alpha)
{
    if (alpha <= 0.0f)
        return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.96f, 0.98f, 1.0f, alpha);
    render::DrawTexturedQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
}

// --- Snow

// The blizzard over the title (scene/snow_storm.hpp), as much of it as BLIZZARD_START shows; GLENZ carries it on over
// the same picture, its time running on from this part's.
constexpr float BLIZZARD_START = 0.6f;
constexpr std::array<scene::SnowDepth, 3> SNOW_DEPTHS = {scene::FAR_SNOW, scene::MID_SNOW, scene::NEAR_SNOW};
GLuint flakeTexture = 0;

void DrawSnow(double seconds, float visibility)
{
    auto time = static_cast<float>(seconds);
    for (const scene::SnowDepth &depth : SNOW_DEPTHS)
        scene::DrawSnowDepth(flakeTexture, depth, time, BLIZZARD_START, visibility);
}

}  // namespace

namespace parts {

void PrepareBeglogo()
{
    render::PreparePicture(TITLE_PICTURE);
}

void StartBeglogo()
{
    title = &render::LoadPicture(TITLE_PICTURE);
    for (render::RenderTarget &target : rayTargets)
        target = render::CreateRenderTarget(RAY_WIDTH, RAY_HEIGHT);
    flakeTexture = render::MakeSoftDotTexture(32);
}

void DrawBeglogo(const demo::PartTime &time)
{
    double seconds = time.seconds;
    glClearColor(0.96f, 0.98f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (title->texture == 0 || seconds < WHITE_SECONDS) {
        render::BeginScreenSpace();
        return;
    }
    float revealed = Ease(seconds, WHITE_SECONDS, WHITE_SECONDS + FADE_SECONDS);
    float zoom = 1.0f + 0.035f * static_cast<float>(seconds / time.length);
    bool rays = rayTargets[0].framebuffer != 0 && rayTargets[1].framebuffer != 0;
    GLuint rayTexture = rays ? MakeRays(zoom) : 0;
    render::BeginScreenSpace();
    DrawTitle(zoom);
    if (rays)
        DrawRays(rayTexture, 0.12f + 0.9f * (1.0f - revealed));
    DrawSnow(seconds, revealed);
    DrawWhite(std::pow(1.0f - revealed, 1.6f));
}

void StopBeglogo()
{
    for (render::RenderTarget &target : rayTargets)
        render::FreeRenderTarget(target);
    glDeleteTextures(1, &flakeTexture);
    flakeTexture = 0;
    // The title stays loaded: GLENZ opens on it (glenz.cpp) and frees it.
}

}  // namespace parts
