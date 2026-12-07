// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// TUNNELI remastered: the dot tunnel in real 3D. The 1993 part (TRUG's TUNNELI/TUN10.PAS, the port's tunneli.cpp) moves
// 101 rings of 64 dots along a path from two tables, one new ring a 70 Hz tick, each ring as large as 16384 / (7k + 95)
// pixels at its depth k, in bands of full and three-quarter brightness 8 ticks long, fading with depth; after 958 ticks
// no new ring is lit, and at 1060 ticks the part ends. Here the same rings and path stand in 3D space, interpolated
// between ticks for smooth motion at 60 frames a second, and wider so the nearest sweep past the sides of the 16:9 screen:
// each dot a soft point sprite with a glow around it and a contrail fading back along the tunnel, in rainbow colours
// that run along the tunnel and turn with time, the rings twisting slowly. The camera rides on the fifth ring as the
// original's view did.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"

namespace {

// --- The 1993 timing and path

constexpr int END_TICKS = 1060;
constexpr int LAST_LIT_RING = END_TICKS - 102;  // the first ring spawned at or after this tick stays dark
constexpr int RING_SLOTS = 100;                 // ring k (0 near, 99 far) was spawned 100 - k ticks ago
constexpr int NEAREST_RING = 0;  // the 1993 part drew from 4; nearer ones fill the 16:9 sides
constexpr int FARTHEST_RING = 80;
constexpr int CAMERA_RING = 5;

// The path's tables (TUN_SINIT.BIN): 4097 words, then 2049.
int16_t pathSines[4097];
int16_t pathCosines[2049];

bool LoadPath()
{
    const std::vector<uint8_t> &file = demo::LoadDataFile("TUN_SINIT.BIN");
    if (file.size() < sizeof(pathSines) + sizeof(pathCosines) - 2)
        return false;
    std::memcpy(pathSines, file.data(), sizeof(pathSines));
    std::memcpy(pathCosines, file.data() + sizeof(pathSines), sizeof(pathCosines) - 2);
    return true;
}

// A table read at a fractional index, wrapping at its power-of-two length, between its two neighbours.
float ReadBetween(const int16_t *table, int mask, double index)
{
    double floor = std::floor(index);
    auto whole = static_cast<int64_t>(floor);
    float share = static_cast<float>(index - floor);
    float first = table[static_cast<size_t>(whole & mask)];
    float second = table[static_cast<size_t>((whole + 1) & mask)];
    return first + (second - first) * share;
}

// Where the ring spawned at tick n is centred, in the 1993 screen's pixels (320 x 200).
struct PathPoint {
    float x;
    float y;
};

// Before tick 0 the path holds its first point: its cosine table is not periodic (it climbs to 127 at its end), so reading
// it below 0 wrapped to the far end and jerked the tunnel sideways once the rings from before the part had passed.
PathPoint PathAt(double n)
{
    n = std::max(n, 0.0);
    float x = -ReadBetween(pathSines, 4095, 3.0 * n);
    float y = ReadBetween(pathSines, 4095, 2.0 * n) - ReadBetween(pathCosines, 2047, n) + pathSines[0];
    return PathPoint{x, y};
}

// The ring spawned at tick n: its brightness band (1 or 0.75), or 0 while dark. The rings before the part's first tick
// are lit too, so the tunnel is whole from the first frame (fading in) instead of flying in from its far end.
float BandOf(int64_t n)
{
    if (n < -RING_SLOTS || n >= LAST_LIT_RING)
        return 0.0f;
    return ((n + 1) & 15) > 7 ? 0.75f : 1.0f;
}

// --- The tunnel in 3D

// The 1993 ring's depth 7k + 95 in the units where its radius is 1 and the view's half height is 1 at distance 1: its
// 16384 / (7k + 95) pixels against the screen's 120 (half of 240, the 4:3 height of 320).
constexpr double DEPTH_SCALE = 120.0 / 16384.0;
constexpr int DOTS = 96;
// The rings' radius against the 1993 one (1): wider, so the nearest sweep past the sides of the 16:9 screen.
constexpr float RING_RADIUS = 1.7f;
constexpr float FIELD_OF_VIEW_DEGREES = 90.0f;

// A point of a dot or a contrail: its place and its colour in bytes, 16 bytes in all, as the client arrays are copied
// to the GPU every frame.
struct Vertex {
    float position[3];
    uint8_t colour[4];
};

// The most rings drawn at once: those from the nearest to the farthest slot, and one more between ticks.
constexpr int MOST_RINGS = FARTHEST_RING - NEAREST_RING + 2;

// This frame's dots and their contrails (two points each), and how many of each.
std::array<Vertex, MOST_RINGS * DOTS> dots;
std::array<Vertex, MOST_RINGS * DOTS * 2> lines;
size_t dotCount = 0;
size_t lineCount = 0;

// The cosine and sine of each dot's place around its ring.
std::array<float, DOTS> dotCosines;
std::array<float, DOTS> dotSines;

void MakeDotDirections()
{
    for (int index = 0; index < DOTS; index++) {
        float step = 2.0f * std::numbers::pi_v<float> * static_cast<float>(index) / DOTS;
        dotCosines[static_cast<size_t>(index)] = std::cos(step);
        dotSines[static_cast<size_t>(index)] = std::sin(step);
    }
}

uint8_t ToByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

float DepthOf(double ring)
{
    return static_cast<float>((7.0 * ring + 95.0) * DEPTH_SCALE);
}

// A hue (0 to 1 around the colour wheel) at full saturation, times brightness: each channel ramps up and down across the
// six sixths of the wheel.
void Rainbow(float hue, float brightness, float *colour)
{
    float wheel = (hue - std::floor(hue)) * 6.0f;
    const float centres[3] = {0.0f, 2.0f, 4.0f};  // where red, green and blue are full
    for (int channel = 0; channel < 3; channel++) {
        float distance = std::fabs(wheel - centres[channel]);
        distance = std::min(distance, 6.0f - distance);
        float level = std::clamp(2.0f - distance, 0.0f, 1.0f);
        // A little white in every colour, so the dots' cores burn bright.
        colour[channel] = brightness * (0.25f + 0.75f * level);
    }
    colour[3] = 1.0f;
}

// The colour of the ring spawned at spawn, at depth ring (NEAREST_RING to FARTHEST_RING), seconds into the part: its hue
// runs around the colour wheel along the tunnel and turns with time; its brightness is its band, fading with depth as
// the 1993 palette did (64 - ring / 1.3 of 64).
constexpr double FADE_IN_SECONDS = 0.6;

void RingColour(int64_t spawn, double ring, float band, double seconds, float *colour)
{
    float fadeIn = static_cast<float>(std::min(1.0, seconds / FADE_IN_SECONDS));
    float fade = static_cast<float>((64.0 - ring / 1.3) / 64.0) * band * fadeIn;
    float hue = static_cast<float>(0.003 * static_cast<double>(spawn) - 0.0175 * seconds);
    Rainbow(hue, fade, colour);
}

// How far back along the tunnel a dot's contrail reaches, in rings, and its alpha at the dot (0.7).
constexpr double CONTRAIL_RINGS = 7.0;
constexpr uint8_t CONTRAIL_ALPHA = 179;

// The rings at time ticks: every dot, and its contrail back along the tunnel, fading out.
void BuildTunnel(double ticks)
{
    dotCount = 0;
    lineCount = 0;
    double seconds = ticks / demo::VGA_HZ;
    PathPoint camera = PathAt(ticks - RING_SLOTS + CAMERA_RING);
    // Each ring by the tick it was spawned at: its path point and band are its own, only its depth moves between ticks.
    double age = ticks - RING_SLOTS;
    auto farthest = static_cast<int64_t>(std::floor(age + FARTHEST_RING));
    for (int64_t spawn = farthest; spawn - age >= NEAREST_RING; spawn--) {
        double depthRing = static_cast<double>(spawn) - age;
        float band = BandOf(spawn);
        if (band <= 0.0f)
            continue;
        float depth = DepthOf(depthRing);
        float trailDepth = DepthOf(depthRing + CONTRAIL_RINGS);
        PathPoint centre = PathAt(static_cast<double>(spawn));
        float offsetX = (centre.x - camera.x) / 120.0f;
        float offsetY = -(centre.y - camera.y) / 100.0f;
        float colour[4];
        RingColour(spawn, depthRing, band, seconds, colour);
        if (dotCount + DOTS > dots.size())
            break;
        float twist = static_cast<float>(0.004 * ticks + 0.02 * static_cast<double>(spawn));
        float trailTwist = twist - static_cast<float>(0.004 * CONTRAIL_RINGS);
        // Each dot turned by the twist: its direction's cosine and sine through the twist's.
        float twistCosine = RING_RADIUS * std::cos(twist);
        float twistSine = RING_RADIUS * std::sin(twist);
        float trailCosine = RING_RADIUS * std::cos(trailTwist);
        float trailSine = RING_RADIUS * std::sin(trailTwist);
        const uint8_t red = ToByte(colour[0]);
        const uint8_t green = ToByte(colour[1]);
        const uint8_t blue = ToByte(colour[2]);
        float centreX = offsetX * depth;
        float centreY = offsetY * depth;
        float trailX = offsetX * trailDepth;
        float trailY = offsetY * trailDepth;
        for (size_t index = 0; index < DOTS; index++) {
            float cosine = dotCosines[index];
            float sine = dotSines[index];
            float x = centreX + cosine * twistCosine - sine * twistSine;
            float y = centreY + sine * twistCosine + cosine * twistSine;
            dots[dotCount++] = Vertex{{x, y, -depth}, {red, green, blue, 255}};
            lines[lineCount++] = Vertex{{x, y, -depth}, {red, green, blue, CONTRAIL_ALPHA}};
            lines[lineCount++] = Vertex{{trailX + cosine * trailCosine - sine * trailSine, trailY + sine * trailCosine + cosine * trailSine, -trailDepth},
                                        {red, green, blue, 0}};
        }
    }
}

void DrawVertices(const Vertex *vertices, size_t count, GLenum mode)
{
    if (count == 0)
        return;
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(Vertex), vertices->position);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(Vertex), vertices->colour);
    glDrawArrays(mode, 0, static_cast<GLsizei>(count));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

// The dots once large and faint (their glow), once small and bright: 1.44 times their first size, the glow 1.1 times as
// strong (the user's wishes). Point sprites stop at 63 pixels on the NV2A, so the glow stays at 63 and is made brighter
// by the area it could not grow.
constexpr float GROWTH = 1.2f * 1.2f;
constexpr float WANTED_GLOW_SIZE = 48.0f * GROWTH;
constexpr float GLOW_SIZE = 63.0f;
constexpr float GLOW_ALPHA = 0.16f * 1.1f * (WANTED_GLOW_SIZE / GLOW_SIZE) * (WANTED_GLOW_SIZE / GLOW_SIZE);
constexpr auto GLOW_ALPHA_BYTE = static_cast<uint8_t>(GLOW_ALPHA * 255.0f + 0.5f);
constexpr float CORE_SIZE = 15.0f * GROWTH;

GLuint dotTexture = 0;
bool pathLoaded = false;

// The glows are soft, so they are drawn at half the screen's size each way (a quarter of the fill) into glowTarget, which
// then covers the screen instead of a clear: the dots, their glow and contrails are all added, in any order.
constexpr int GLOW_WIDTH = 640;
constexpr int GLOW_HEIGHT = 360;

render::RenderTarget glowTarget;

void DrawDots(GLuint dot, float sizeScale, uint8_t alpha, float size)
{
    render::BeginDots(dot, 1.0f);
    for (size_t index = 0; index < dotCount; index++)
        dots[index].colour[3] = alpha;
    glPointSize(size * sizeScale);
    DrawVertices(dots.data(), dotCount, GL_POINTS);
    render::EndDots();
}

void DrawLines()
{
    glShadeModel(GL_SMOOTH);
    glLineWidth(2.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    DrawVertices(lines.data(), lineCount, GL_LINES);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;

// The tunnel's projection over a viewport of width x height.
void SetUpView(int width, int height)
{
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    double top = 0.1 * std::tan(FIELD_OF_VIEW_DEGREES * std::numbers::pi / 360.0);
    double right = top * SCREEN_WIDTH / SCREEN_HEIGHT;
    glFrustum(-right, right, -top, top, 0.1, 100.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}


// The glows into glowTarget, then over the whole screen, replacing what was there.
void DrawGlows()
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowTarget.framebuffer);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    SetUpView(GLOW_WIDTH, GLOW_HEIGHT);
    DrawDots(dotTexture, 0.5f, GLOW_ALPHA_BYTE, GLOW_SIZE);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    render::BeginScreenSpace();
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, glowTarget.texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    render::DrawTexturedQuad(0.0f, 0.0f, static_cast<float>(SCREEN_WIDTH), static_cast<float>(SCREEN_HEIGHT), 0.0f, 1.0f, 1.0f, 0.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
}

// The cut from GLENZ: a white flash that fades into the tunnel, bright at once and gone after FLASH_SECONDS.
constexpr double FLASH_SECONDS = 0.7;

void DrawFlash(double seconds)
{
    if (seconds >= FLASH_SECONDS)
        return;
    auto left = static_cast<float>(1.0 - seconds / FLASH_SECONDS);
    float level = left * left;
    render::BeginScreenSpace();
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glColor4f(level, level, level * 0.95f, 1.0f);
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(static_cast<float>(SCREEN_WIDTH), 0.0f);
    glVertex2f(static_cast<float>(SCREEN_WIDTH), static_cast<float>(SCREEN_HEIGHT));
    glVertex2f(0.0f, static_cast<float>(SCREEN_HEIGHT));
    glEnd();
    glDisable(GL_BLEND);
}

// The cut to TECHNO: the screen brightens to white over its last FLASH_OUT_SECONDS (TECHNO's circles come out of the
// white), faster at its end. left: seconds until the part ends.
constexpr double FLASH_OUT_SECONDS = 0.45;

void DrawFlashOut(double left)
{
    if (left >= FLASH_OUT_SECONDS)
        return;
    auto share = static_cast<float>(1.0 - std::max(left, 0.0) / FLASH_OUT_SECONDS);
    render::BeginScreenSpace();
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1.0f, 1.0f, 1.0f, share * share);
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(static_cast<float>(SCREEN_WIDTH), 0.0f);
    glVertex2f(static_cast<float>(SCREEN_WIDTH), static_cast<float>(SCREEN_HEIGHT));
    glVertex2f(0.0f, static_cast<float>(SCREEN_HEIGHT));
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// Whether PrepareTunnel has run, and its last step.
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;

}  // namespace

namespace parts {

void PrepareTunnel()
{
    if (prepared)
        return;
    prepared = true;
    demo::preparation::RunInBackground([] {
        pathLoaded = LoadPath();
        MakeDotDirections();
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        dotTexture = render::MakeSoftDotTexture(32);
        glowTarget = render::CreateRenderTarget(GLOW_WIDTH, GLOW_HEIGHT);
    });
}

void StartTunnel()
{
    PrepareTunnel();
    demo::preparation::Finish(preparedTicket);
}

void DrawTunnel(const demo::PartTime &time)
{
    if (!pathLoaded || glowTarget.framebuffer == 0) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    if (!pathLoaded)
        return;
    BuildTunnel(time.ticks);
    if (glowTarget.framebuffer != 0)
        DrawGlows();
    SetUpView(SCREEN_WIDTH, SCREEN_HEIGHT);
    DrawLines();
    if (glowTarget.framebuffer == 0)
        DrawDots(dotTexture, 1.0f, GLOW_ALPHA_BYTE, GLOW_SIZE);
    DrawDots(dotTexture, 1.0f, 255, CORE_SIZE);
    DrawFlash(time.seconds);
    DrawFlashOut(time.length - time.seconds);
}

void StopTunnel()
{
    glDeleteTextures(1, &dotTexture);
    dotTexture = 0;
    render::FreeRenderTarget(glowTarget);
    prepared = false;
}

}  // namespace parts
