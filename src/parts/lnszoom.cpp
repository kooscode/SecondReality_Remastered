// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// LNS&ZOOM remastered: the face, the lens and the rotozoomer. The 1993 part (PSI's LENS/MAIN.C, the port's lnszoom.cpp)
// reveals the face from a slanted line outward to both sides, holds it, moves a glass lens over it along a path from
// its data (LENS_EXP.BIN, 715 points at 70 Hz), then turns and zooms the face as a repeating tile along a second path
// (2000 steps of origin and rotation), fading to white at its end. Here the redrawn face (picture 06, or the 1993 one)
// is revealed by two glowing fronts; the lens comes earlier, bouncing about the screen (the user's wish), and leaves
// when the 1993 one did, the rotozoomer starting on its 1993 frame; the lens is a glass ball that
// refracts the face through a fine polar mesh, each colour channel by a slightly different amount (dispersion), with a
// blue tint, a Fresnel rim, a specular highlight, its shadow and the caustic it focuses; the rotozoomer is one quad over
// the whole 720p screen with the face as a mipmapped, anisotropically filtered tile, read at three
// moments of the frame's sixtieth of a second for motion blur, on three texture units in one pass.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <random>
#include <vector>
#include <xodk.hpp>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/compressed_texture.hpp"
#include "render/picture.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr int FACE_PICTURE = 6;

float Ease(double seconds, double start, double end)
{
    double share = std::clamp((seconds - start) / (end - start), 0.0, 1.0);
    return static_cast<float>(share * share * (3.0 - 2.0 * share));
}

// --- The 1993 script, in seconds into the part (measured on the 1993 demo: the port's headless build)

constexpr double REVEAL_START = 0.028;
constexpr int ZOOM_FRAMES = 2000;
constexpr double PART_SECONDS = 305.6518 - 260.2505;

// The 1993 lens came at 6.58 s and followed its 10 s path until it had fallen off the bottom of the screen at 16.137 s;
// the face held alone until the rotozoomer's first frame at 16.865 s, which then ran its 2000 frames to the part's end.
constexpr double ZOOM_START = 16.865;

// --- The remaster's script: the lens comes earlier than 1993's (the user's wish), bouncing about the screen from right
// after the reveal, its last bounce falling on through the bottom of the screen (as the 1993 lens fell out), gone just
// as the rotozoomer starts; the rotozoomer plays its whole 1993 path at the 1993 seconds, so the part ends at its 1993
// second.
constexpr double LENS_START = 2.4;
constexpr double LENS_END = ZOOM_START;
constexpr double ZOOM_SPEED = ZOOM_FRAMES / ((PART_SECONDS - ZOOM_START) * demo::VGA_HZ);
// The rotozoomer starts brighter for 16 ticks and fades to white over its last 128.
constexpr double ZOOM_FLASH_TICKS = 16.0;
constexpr double ZOOM_WHITE_TICKS = 128.0;

// --- The 1993 screen on the 16:9 one

// The 1993 picture's 320 x 200 pixels filled a 4:3 screen: here the 960 x 720 in the middle.
float ScreenX(float x)
{
    return 160.0f + 3.0f * x;
}

float ScreenY(float y)
{
    return 3.6f * y;
}

const render::Picture *face = nullptr;

// The face over the screen at its own shape, its full height; a 4:3 picture leaves the sides black, as in 1993.
float FaceWidth()
{
    return SCREEN_HEIGHT * static_cast<float>(face->width) / static_cast<float>(face->height);
}

float FaceLeft()
{
    return (SCREEN_WIDTH - FaceWidth()) / 2.0f;
}

// The face's texture coordinates at a point of the screen.
void FaceAt(float x, float y, float *u, float *v)
{
    *u = (x - FaceLeft()) / FaceWidth();
    *v = y / SCREEN_HEIGHT;
}

void BindFace()
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, face->texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

void DrawFace()
{
    BindFace();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    render::DrawTexturedQuad(FaceLeft(), 0.0f, FaceLeft() + FaceWidth(), SCREEN_HEIGHT, 0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_TEXTURE_2D);
}

// --- Soft spots (shadows, highlights, glows)

GLuint dotTexture = 0;

// A soft round spot of radius around x, y in the colour given, blended as set before.
void DrawSpot(float x, float y, float radiusX, float radiusY, float red, float green, float blue, float alpha)
{
    glColor4f(red, green, blue, alpha);
    render::DrawTexturedQuad(x - radiusX, y - radiusY, x + radiusX, y + radiusY, 0.0f, 0.0f, 1.0f, 1.0f);
}

void BeginSpots(GLenum source, GLenum destination)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, dotTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(source, destination);
}

void EndSpots()
{
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The eyes' glow, pulsing: where the eyes are in the picture (0 to 1 each way), redrawn or 1993.
void DrawEyes(double seconds, float strength)
{
    float eyeY = face->redrawn ? 0.535f : 0.55f;
    std::array<float, 2> eyeX = face->redrawn ? std::array<float, 2>{0.405f, 0.592f} : std::array<float, 2>{0.415f, 0.585f};
    float pulse = 0.75f + 0.25f * std::sin(static_cast<float>(seconds) * 2.4f);
    BeginSpots(GL_SRC_ALPHA, GL_ONE);
    for (float x : eyeX) {
        float screenX = FaceLeft() + x * FaceWidth();
        float screenY = eyeY * SCREEN_HEIGHT;
        DrawSpot(screenX, screenY, 95.0f, 70.0f, 1.0f, 0.5f, 0.12f, 0.22f * pulse * strength);
        DrawSpot(screenX, screenY, 30.0f, 22.0f, 1.0f, 0.85f, 0.4f, 0.35f * pulse * strength);
    }
    EndSpots();
}

// --- The reveal

constexpr int REVEAL_BANDS = 60;
constexpr float FRONT_GLOW = 46.0f;

// Where the two fronts are on the 1993 row y, ticks after the reveal began: each starts on the slanted line through
// x = 170 and moves out at the 1993 speed of its row (6 steps a tick of (23 + y / 5) / 64 pixels, rounded down to
// eighths in 1993), the right one faster lower down, the left one faster higher up.
void FrontsAt(float y, float ticks, float *left, float *right)
{
    float start = 170.0f + (100.0f - y) * 50.0f / 64.0f;
    *right = ScreenX(start + ticks * 6.0f * (23.0f + y / 5.0f - 3.5f) / 64.0f);
    *left = ScreenX(start - ticks * 6.0f * (23.0f + (199.0f - y) / 5.0f - 3.5f) / 64.0f);
}

void DrawReveal(double seconds)
{
    auto ticks = static_cast<float>((seconds - REVEAL_START) * demo::VGA_HZ);
    if (ticks <= 0.0f)
        return;
    BindFace();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_QUADS);
    for (int band = 0; band < REVEAL_BANDS; band++) {
        float top = SCREEN_HEIGHT * static_cast<float>(band) / REVEAL_BANDS;
        float bottom = SCREEN_HEIGHT * static_cast<float>(band + 1) / REVEAL_BANDS;
        float topLeft = 0.0f;
        float topRight = 0.0f;
        float bottomLeft = 0.0f;
        float bottomRight = 0.0f;
        FrontsAt(top / 3.6f, ticks, &topLeft, &topRight);
        FrontsAt(bottom / 3.6f, ticks, &bottomLeft, &bottomRight);
        const std::array<std::array<float, 2>, 4> corners = {{{topLeft, top}, {bottomLeft, bottom}, {bottomRight, bottom}, {topRight, top}}};
        for (const auto &corner : corners) {
            float u = 0.0f;
            float v = 0.0f;
            FaceAt(corner[0], corner[1], &u, &v);
            glTexCoord2f(u, v);
            glVertex2f(corner[0], corner[1]);
        }
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
    // The fronts glow, warm, fading out behind them as they leave the screen.
    float strength = 1.0f - Ease(ticks, 60.0, 140.0);
    if (strength <= 0.0f)
        return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_QUADS);
    for (int band = 0; band < REVEAL_BANDS; band++) {
        float top = SCREEN_HEIGHT * static_cast<float>(band) / REVEAL_BANDS;
        float bottom = SCREEN_HEIGHT * static_cast<float>(band + 1) / REVEAL_BANDS;
        std::array<float, 2> topFronts{};
        std::array<float, 2> bottomFronts{};
        FrontsAt(top / 3.6f, ticks, &topFronts[0], &topFronts[1]);
        FrontsAt(bottom / 3.6f, ticks, &bottomFronts[0], &bottomFronts[1]);
        for (int side = 0; side < 2; side++) {
            float outward = side == 0 ? -FRONT_GLOW : FRONT_GLOW;
            float inward = -outward * 0.6f;
            const std::array<float, 3> offsets = {inward, 0.0f, outward};
            const std::array<float, 3> alphas = {0.0f, 0.85f * strength, 0.0f};
            for (int part = 0; part < 2; part++) {
                glColor4f(1.0f, 0.78f, 0.45f, alphas[static_cast<size_t>(part)]);
                glVertex2f(topFronts[static_cast<size_t>(side)] + offsets[static_cast<size_t>(part)], top);
                glVertex2f(bottomFronts[static_cast<size_t>(side)] + offsets[static_cast<size_t>(part)], bottom);
                glColor4f(1.0f, 0.78f, 0.45f, alphas[static_cast<size_t>(part + 1)]);
                glVertex2f(bottomFronts[static_cast<size_t>(side)] + offsets[static_cast<size_t>(part + 1)], bottom);
                glVertex2f(topFronts[static_cast<size_t>(side)] + offsets[static_cast<size_t>(part + 1)], top);
            }
        }
    }
    glEnd();
    glDisable(GL_BLEND);
}

// --- The rotozoomer's path (LENS_EXP.BIN: a word, the 1993 lens path's word count, then that path's x, y pairs, which
// the remaster's bouncing lens does not follow, then the rotozoomer's x, y, xa, ya fours)

std::vector<int16_t> zoomPath;

bool LoadPaths()
{
    const std::vector<uint8_t> &file = demo::LoadDataFile("LENS_EXP.BIN");
    if (file.size() < 4)
        return false;
    int16_t firstWords = 0;
    std::memcpy(&firstWords, file.data() + 2, 2);
    size_t words = (file.size() - 4) / 2;
    if (firstWords < 0 || words < static_cast<size_t>(firstWords) + ZOOM_FRAMES * 4)
        return false;
    std::vector<int16_t> all(words);
    std::memcpy(all.data(), file.data() + 4, words * 2);
    zoomPath.assign(all.begin() + firstWords, all.begin() + firstWords + ZOOM_FRAMES * 4);
    return true;
}

// A path's value at a fractional step, between its two neighbours.
float PathValue(const std::vector<int16_t> &path, int stride, int field, double step, int steps)
{
    double clamped = std::clamp(step, 0.0, static_cast<double>(steps - 1));
    auto first = static_cast<int>(clamped);
    int second = std::min(first + 1, steps - 1);
    auto share = static_cast<float>(clamped - first);
    float from = path[static_cast<size_t>(first * stride + field)];
    float to = path[static_cast<size_t>(second * stride + field)];
    return from + (to - from) * share;
}

// --- The lens

constexpr float LENS_RADIUS = 215.0f;
constexpr int LENS_RINGS = 24;
constexpr int LENS_SEGMENTS = 64;
// How far in from the rim a point of the face is seen: the ball magnifies its middle. Red bends least.
constexpr std::array<float, 3> LENS_MAGNIFICATION = {0.6f, 0.55f, 0.5f};

// Where on the face the lens shows the point at radius share r of its own: r (m + (1 - m) r^2) of its radius out.
float Refracted(float r, float magnification)
{
    return r * (magnification + (1.0f - magnification) * r * r);
}

// The glass as a polar grid of (LENS_RINGS + 1) x (LENS_SEGMENTS + 1) points, drawn as indexed triangles: each
// point's direction, its share of the radius, and per frame its position and the face's texture coordinates there.
struct GlassVertex {
    float position[2];
    float texture[2];
    float colour[4];
};

constexpr int GLASS_POINTS = (LENS_RINGS + 1) * (LENS_SEGMENTS + 1);

std::array<float, LENS_SEGMENTS + 1> glassCosines;
std::array<float, LENS_SEGMENTS + 1> glassSines;
std::vector<GlassVertex> glassVertices;
std::vector<uint16_t> glassIndices;

void MakeGlassGrid()
{
    for (int segment = 0; segment <= LENS_SEGMENTS; segment++) {
        float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(segment) / LENS_SEGMENTS;
        glassCosines[static_cast<size_t>(segment)] = std::cos(angle);
        glassSines[static_cast<size_t>(segment)] = std::sin(angle);
    }
    glassVertices.assign(GLASS_POINTS, GlassVertex{});
    glassIndices.clear();
    for (int ring = 0; ring < LENS_RINGS; ring++) {
        for (int segment = 0; segment < LENS_SEGMENTS; segment++) {
            auto inner = static_cast<uint16_t>(ring * (LENS_SEGMENTS + 1) + segment);
            auto outer = static_cast<uint16_t>(inner + LENS_SEGMENTS + 1);
            const std::array<uint16_t, 6> triangles = {inner, outer, static_cast<uint16_t>(outer + 1), inner, static_cast<uint16_t>(outer + 1),
                                                       static_cast<uint16_t>(inner + 1)};
            glassIndices.insert(glassIndices.end(), triangles.begin(), triangles.end());
        }
    }
}

void DrawLensGlass(float centreX, float centreY, float visibility)
{
    BindFace();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(GlassVertex), glassVertices.data()->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(GlassVertex), glassVertices.data()->texture);
    glColorPointer(4, GL_FLOAT, sizeof(GlassVertex), glassVertices.data()->colour);
    for (int channel = 0; channel < 3; channel++) {
        float magnification = LENS_MAGNIFICATION[static_cast<size_t>(channel)];
        for (int ring = 0; ring <= LENS_RINGS; ring++) {
            float r = static_cast<float>(ring) / LENS_RINGS;
            float seen = Refracted(r, magnification) * LENS_RADIUS;
            // The 1993 lens tinted the face blue, more so towards its rim.
            float tint = 0.86f - 0.22f * r * r;
            for (int segment = 0; segment <= LENS_SEGMENTS; segment++) {
                GlassVertex &vertex = glassVertices[static_cast<size_t>(ring * (LENS_SEGMENTS + 1) + segment)];
                float cosine = glassCosines[static_cast<size_t>(segment)];
                float sine = glassSines[static_cast<size_t>(segment)];
                vertex.position[0] = centreX + r * LENS_RADIUS * cosine;
                vertex.position[1] = centreY + r * LENS_RADIUS * sine;
                FaceAt(centreX + seen * cosine, centreY + seen * sine, &vertex.texture[0], &vertex.texture[1]);
                vertex.colour[0] = tint;
                vertex.colour[1] = 0.6f + 0.4f * tint;
                vertex.colour[2] = 1.0f;
                vertex.colour[3] = visibility;
            }
        }
        glColorMask(channel == 0, channel == 1, channel == 2, GL_FALSE);
        glDrawRangeElements(GL_TRIANGLES, 0, GLASS_POINTS - 1, static_cast<GLsizei>(glassIndices.size()), GL_UNSIGNED_SHORT, glassIndices.data());
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The rim: light bent along the glass's edge (Fresnel), brightest at the edge.
void DrawLensRim(float centreX, float centreY, float visibility)
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_TRIANGLE_STRIP);
    for (int segment = 0; segment <= LENS_SEGMENTS; segment++) {
        float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(segment) / LENS_SEGMENTS;
        // Lit from the top left: that side of the rim brighter.
        float lit = 0.6f + 0.4f * -std::cos(angle + 0.8f);
        glColor4f(0.55f, 0.75f, 1.0f, 0.0f);
        glVertex2f(centreX + 0.8f * LENS_RADIUS * std::cos(angle), centreY + 0.8f * LENS_RADIUS * std::sin(angle));
        glColor4f(0.6f, 0.8f, 1.0f, 0.4f * lit * visibility);
        glVertex2f(centreX + LENS_RADIUS * std::cos(angle), centreY + LENS_RADIUS * std::sin(angle));
    }
    glEnd();
    glDisable(GL_BLEND);
}

// --- The lens's bounce

// A glass ball dropped in from just above the screen, bouncing on the screen's floor and off its sides under gravity, in
// screen pixels and seconds. Nothing adds to its energy: each bounce keeps a share of its speed (a little different each
// time), so the bounces grow lower and quicker (left long enough, the ball would roll to a stop on the floor), and each
// floor contact turns it a little to one side or the other, as a spinning ball does, the less the lower the bounce. The
// pace is a little floatier than the one the user first approved (the user's wish).
constexpr float GRAVITY = 1035.0f;
constexpr double BOUNCE_STEP = 1.0 / 240.0;
constexpr double BOUNCE_SECONDS = LENS_END - LENS_START;
constexpr float DROP_Y = -0.4f * LENS_RADIUS;                  // the ball's middle when dropped
constexpr float DROP_SIDEWAYS = 484.0f;
constexpr std::array<float, 2> RESTITUTIONS = {0.89f, 0.925f};  // the share of its speed a bounce keeps
constexpr float SIDEWAYS_TURN = 80.0f;                         // the most the first bounce changes the sideways speed by
constexpr float BOUNCE_FRICTION = 0.97f;                       // the share of the sideways speed a bounce keeps
constexpr float WALL_RESTITUTION = 0.85f;
constexpr float RESTING_BOUNCE = 50.0f;                        // a slower bounce stops: the ball rolls on the floor
constexpr float ROLLING_SLOWING = 0.8f;                        // the share of its speed rolling loses a second
constexpr uint32_t BOUNCE_SEED = 1993;

struct LensPlace {
    float x;
    float y;
};

// The lens's middle at each BOUNCE_STEP after the drop, simulated once.
std::vector<LensPlace> lensPath;

// A number between low and high from the seeded generator.
float Between(std::mt19937 &random, float low, float high)
{
    return low + (high - low) * static_cast<float>(random() >> 8) / 16777216.0f;
}

// A floor contact of the simulation: when, and how fast the ball came down.
struct FloorContact {
    float seconds;
    float speed;
};

// Simulates the ball into lensPath; at floor contact number fallThrough (none when past the last) it does not bounce but
// falls on through the screen's floor. Returns the floor contacts it bounced on.
std::vector<FloorContact> SimulateLens(size_t fallThrough)
{
    constexpr float FLOOR = SCREEN_HEIGHT - 0.82f * LENS_RADIUS;
    constexpr float LEFT_WALL = 0.82f * LENS_RADIUS;
    constexpr float RIGHT_WALL = SCREEN_WIDTH - 0.82f * LENS_RADIUS;
    constexpr auto STEP = static_cast<float>(BOUNCE_STEP);
    const float rollingKeeps = std::exp(-ROLLING_SLOWING * STEP);
    std::mt19937 random(BOUNCE_SEED);
    auto steps = static_cast<size_t>(BOUNCE_SECONDS / BOUNCE_STEP) + 2;
    lensPath.clear();
    lensPath.reserve(steps);
    float x = 380.0f;
    float y = DROP_Y;
    float speedX = DROP_SIDEWAYS;
    float speedY = 0.0f;
    float firstBounce = 0.0f;
    bool rolling = false;
    bool floorGone = false;
    std::vector<FloorContact> contacts;
    for (size_t step = 0; step < steps; step++) {
        lensPath.push_back(LensPlace{x, y});
        if (rolling) {
            speedX *= rollingKeeps;
        } else {
            speedY += GRAVITY * STEP;
            y += speedY * STEP;
        }
        x += speedX * STEP;
        if (!rolling && !floorGone && y > FLOOR && speedY > 0.0f && contacts.size() == fallThrough) {
            floorGone = true;
        } else if (!rolling && !floorGone && y > FLOOR && speedY > 0.0f) {
            contacts.push_back(FloorContact{static_cast<float>(step) * STEP, speedY});
            // Back above the floor by as much as it went below it, so the bounce has no flat step.
            y = FLOOR - (y - FLOOR);
            speedY = -speedY * Between(random, RESTITUTIONS[0], RESTITUTIONS[1]);
            if (firstBounce == 0.0f)
                firstBounce = -speedY;
            speedX = speedX * BOUNCE_FRICTION + Between(random, -SIDEWAYS_TURN, SIDEWAYS_TURN) * -speedY / firstBounce;
            if (-speedY < RESTING_BOUNCE) {
                y = FLOOR;
                speedY = 0.0f;
                rolling = true;
            }
        }
        if (x < LEFT_WALL && speedX < 0.0f) {
            x = LEFT_WALL + (LEFT_WALL - x);
            speedX = -speedX * WALL_RESTITUTION;
        }
        if (x > RIGHT_WALL && speedX > 0.0f) {
            x = RIGHT_WALL - (x - RIGHT_WALL);
            speedX = -speedX * WALL_RESTITUTION;
        }
    }
    return contacts;
}

// The ball's path: its last bounce the one after which, falling on through the floor instead of bouncing, it is out
// of the bottom of the screen by the time the rotozoomer starts (the latest such, so it falls out just before).
void MakeLensPath()
{
    constexpr float FLOOR = SCREEN_HEIGHT - 0.82f * LENS_RADIUS;
    constexpr float DROP_OUT = SCREEN_HEIGHT + LENS_RADIUS - FLOOR;
    std::vector<FloorContact> contacts = SimulateLens(SIZE_MAX);
    size_t fallThrough = 0;
    for (size_t contact = 0; contact < contacts.size(); contact++) {
        float speed = contacts[contact].speed;
        float falling = (-speed + std::sqrt(speed * speed + 2.0f * GRAVITY * DROP_OUT)) / GRAVITY;
        if (contacts[contact].seconds + falling <= static_cast<float>(BOUNCE_SECONDS))
            fallThrough = contact;
    }
    static_cast<void>(SimulateLens(fallThrough));
}

// Where the lens is, seconds after it was dropped: between the two simulated steps around that moment, so it moves
// smoothly whatever the frame's time.
LensPlace LensAt(double since)
{
    double step = std::clamp(since / BOUNCE_STEP, 0.0, static_cast<double>(lensPath.size() - 1));
    auto first = static_cast<size_t>(step);
    size_t second = std::min(first + 1, lensPath.size() - 1);
    auto share = static_cast<float>(step - static_cast<double>(first));
    const LensPlace &from = lensPath[first];
    const LensPlace &to = lensPath[second];
    return LensPlace{from.x + (to.x - from.x) * share, from.y + (to.y - from.y) * share};
}

void DrawLens(double seconds)
{
    LensPlace place = LensAt(seconds - LENS_START);
    float centreX = place.x;
    float centreY = place.y;
    // It comes in; it leaves by falling out of the bottom of the screen.
    float visibility = Ease(seconds, LENS_START, LENS_START + 0.3);
    if (seconds >= LENS_END)
        return;
    if (visibility <= 0.0f)
        return;
    // Its shadow on the face, down and to the right, with the light it focuses in its middle.
    BeginSpots(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawSpot(centreX + 0.16f * LENS_RADIUS, centreY + 0.22f * LENS_RADIUS, 1.25f * LENS_RADIUS, 1.2f * LENS_RADIUS, 0.0f, 0.0f, 0.05f,
             0.55f * visibility);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawSpot(centreX + 0.42f * LENS_RADIUS, centreY + 0.55f * LENS_RADIUS, 0.5f * LENS_RADIUS, 0.42f * LENS_RADIUS, 1.0f, 0.85f, 0.6f,
             0.35f * visibility);
    EndSpots();
    DrawLensGlass(centreX, centreY, visibility);
    DrawLensRim(centreX, centreY, visibility);
    BeginSpots(GL_SRC_ALPHA, GL_ONE);
    DrawSpot(centreX - 0.38f * LENS_RADIUS, centreY - 0.42f * LENS_RADIUS, 0.42f * LENS_RADIUS, 0.36f * LENS_RADIUS, 1.0f, 1.0f, 1.0f,
             0.45f * visibility);
    DrawSpot(centreX - 0.4f * LENS_RADIUS, centreY - 0.45f * LENS_RADIUS, 0.11f * LENS_RADIUS, 0.09f * LENS_RADIUS, 1.0f, 1.0f, 1.0f,
             0.95f * visibility);
    DrawSpot(centreX + 0.5f * LENS_RADIUS, centreY + 0.55f * LENS_RADIUS, 0.12f * LENS_RADIUS, 0.1f * LENS_RADIUS, 0.7f, 0.85f, 1.0f,
             0.35f * visibility);
    EndSpots();
}

// --- The rotozoomer

// The tile: the picture's face, as large in its tile as the 1993 face was in the 1993 tile (three quarters of its width),
// with the picture's spheres from both sides of it, at under half their size, in the gap before the next face. The tile is
// square, 256 of the 1993 path's texels each way as the 1993 tile was, so the faces repeat as densely as in 1993. The
// picture's dark background is crushed to black and the face's edges are faded into it, so tiles meet without seams.
constexpr int TILE_WIDTH = 2048;
constexpr int TILE_HEIGHT = 1024;
constexpr float FACE_LEFT = 0.215f;        // the face from ear to ear, shares of the picture's width
constexpr float FACE_RIGHT = 0.775f;
constexpr float FACE_SHARE = 0.75f;        // the face's share of the tile's width
constexpr float SPHERES_WIDTH = 0.205f;    // the spheres at each side of the picture, a share of its width
constexpr float SPHERES_SCALE = 0.45f;     // their size in the tile against their size in the picture
constexpr int BLUR_SAMPLES = 3;

GLuint tileTexture = 0;
render::CompressedTexels tileTexels;  // made by the preparation until they are tileTexture

uint32_t SampleBetween(const xodk::graphics::image::Image &pixels, float x, float y)
{
    x = std::clamp(x, 0.0f, static_cast<float>(pixels.width - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(pixels.height - 1));
    auto left = static_cast<uint32_t>(x);
    auto top = static_cast<uint32_t>(y);
    uint32_t right = std::min(left + 1, pixels.width - 1);
    uint32_t bottom = std::min(top + 1, pixels.height - 1);
    float across = x - static_cast<float>(left);
    float down = y - static_cast<float>(top);
    uint32_t result = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        auto channel = [&pixels, shift](uint32_t column, uint32_t row) {
            return static_cast<float>((pixels.pixels[row * pixels.width + column] >> shift) & 0xFF);
        };
        float upper = channel(left, top) + (channel(right, top) - channel(left, top)) * across;
        float lower = channel(left, bottom) + (channel(right, bottom) - channel(left, bottom)) * across;
        result |= static_cast<uint32_t>(upper + (lower - upper) * down + 0.5f) << shift;
    }
    return result;
}

// Adds a colour of the picture, at across, down (0 to 1 each way), times weight, to red, green and blue.
void AddPicture(const xodk::graphics::image::Image &pixels, float across, float down, float weight, std::array<float, 3> *colour)
{
    uint32_t pixel = SampleBetween(pixels, across * static_cast<float>(pixels.width) - 0.5f, down * static_cast<float>(pixels.height) - 0.5f);
    for (size_t channel = 0; channel < 3; channel++)
        (*colour)[channel] += weight * static_cast<float>((pixel >> (16 - 8 * channel)) & 0xFF);
}

float EdgeFade(float position, float near, float far)
{
    return Ease(position, 0.0, near) * (1.0f - Ease(position, 1.0f - far, 1.0));
}

// The face's colour at x, y of the tile, in picture heights from its top left corner; black outside the face.
std::array<float, 3> TileFace(const xodk::graphics::image::Image &pixels, float aspect, float tileSide, float x, float y)
{
    std::array<float, 3> colour{};
    float across = (x - tileSide / 2.0f) / aspect + (FACE_LEFT + FACE_RIGHT) / 2.0f;
    float down = y - (tileSide - 1.0f) / 2.0f;
    float alongFace = (across - FACE_LEFT) / (FACE_RIGHT - FACE_LEFT);
    if (alongFace <= 0.0f || alongFace >= 1.0f || down <= 0.0f || down >= 1.0f)
        return colour;
    // The head's top fades quickly, the neck slowly.
    AddPicture(pixels, across, down, EdgeFade(alongFace, 0.03f, 0.03f) * EdgeFade(down, 0.03f, 0.14f), &colour);
    return colour;
}

// The spheres' colour at x, y of the tile: the picture's left spheres just before the face, its right ones just after
// it, twice each down the tile; black elsewhere. Four samples a texel, as the spheres are drawn smaller than the picture.
std::array<float, 3> TileSpheres(const xodk::graphics::image::Image &pixels, float aspect, float tileSide, float x, float y)
{
    std::array<float, 3> colour{};
    float stripWidth = SPHERES_WIDTH * aspect * SPHERES_SCALE;
    float faceHalfWidth = (FACE_RIGHT - FACE_LEFT) * aspect / 2.0f;
    float period = tileSide / 2.0f;
    float down = (std::fmod(y, period) - (period - SPHERES_SCALE) / 2.0f) / SPHERES_SCALE;
    if (down <= 0.0f || down >= 1.0f)
        return colour;
    const std::array<float, 2> starts = {tileSide / 2.0f - faceHalfWidth - stripWidth, tileSide / 2.0f + faceHalfWidth};
    const std::array<float, 2> firstAcross = {0.0f, 1.0f - SPHERES_WIDTH};
    for (size_t side = 0; side < 2; side++) {
        float into = std::fmod(x - starts[side] + tileSide, tileSide);
        if (into >= stripWidth)
            continue;
        float across = firstAcross[side] + into / (aspect * SPHERES_SCALE);
        float texelAcross = tileSide / TILE_WIDTH / (aspect * SPHERES_SCALE);
        float texelDown = tileSide / TILE_HEIGHT / SPHERES_SCALE;
        for (int sample = 0; sample < 4; sample++) {
            float sampleAcross = across + texelAcross * (static_cast<float>(sample % 2) - 0.5f) / 2.0f;
            float sampleDown = down + texelDown * (static_cast<float>(sample / 2) - 0.5f) / 2.0f;
            AddPicture(pixels, sampleAcross, sampleDown, 0.25f, &colour);
        }
    }
    return colour;
}

// The tile's texels, compressed; none when the face cannot be read. Any thread, once face is loaded.
render::CompressedTexels MakeTile()
{
    xodk::graphics::image::Image pixels;
    if (face->texture == 0 || !render::ReadPicturePixels(FACE_PICTURE, &pixels))
        return {};
    // In picture heights: the picture's width, and the tile's side, which holds the face at its share.
    float aspect = static_cast<float>(face->width) / static_cast<float>(face->height);
    float tileSide = (FACE_RIGHT - FACE_LEFT) * aspect / FACE_SHARE;
    std::vector<uint8_t> tile(static_cast<size_t>(TILE_WIDTH * TILE_HEIGHT * 4), 0);
    for (int ty = 0; ty < TILE_HEIGHT; ty++) {
        float y = (static_cast<float>(ty) + 0.5f) * tileSide / TILE_HEIGHT;
        for (int tx = 0; tx < TILE_WIDTH; tx++) {
            float x = (static_cast<float>(tx) + 0.5f) * tileSide / TILE_WIDTH;
            std::array<float, 3> faceColour = TileFace(pixels, aspect, tileSide, x, y);
            std::array<float, 3> spheresColour = TileSpheres(pixels, aspect, tileSide, x, y);
            uint8_t *texel = &tile[static_cast<size_t>((ty * TILE_WIDTH + tx) * 4)];
            for (size_t channel = 0; channel < 3; channel++) {
                // Black below 20 of 255: the picture's faint starry background goes, the face's shadows stay.
                float value = std::max(faceColour[channel], spheresColour[channel]);
                texel[channel] = static_cast<uint8_t>(std::clamp((value - 20.0f) * 255.0f / 235.0f, 0.0f, 255.0f) + 0.5f);
            }
            texel[3] = 255;
        }
    }
    pixels.pixels = std::vector<uint32_t>();
    return render::CompressMipmapped(std::move(tile), TILE_WIDTH, TILE_HEIGHT, false);
}

GLuint UploadTile(const render::CompressedTexels &texels)
{
    GLuint texture = render::UploadCompressed(texels);
    if (texture == 0)
        return 0;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    // The 1993 path turns and zooms the tile without slanting it: two samples cover its footprint.
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 2.0f);
    return texture;
}

// The tile's texture coordinate at 1993 sample k (0 to 160 across) of row j (0 to 100 down), the 1993 inner loop's
// stepping: along a row u grows by ya / 1024 texels a sample and v falls by xa / 1024; each row starts 1.2 times
// (307 / 256) that further along xa, ya. The tile is 256 texels each way.
void ZoomAt(float originX, float originY, float xa, float ya, float k, float j, float *u, float *v)
{
    constexpr float STEP = 64.0f / 65536.0f;
    constexpr float ROW = 307.0f / 256.0f;
    *u = (originX + (j + 1.0f) * xa * STEP * ROW + k * ya * STEP) / 256.0f;
    *v = (originY + (j + 1.0f) * ya * STEP * ROW - k * xa * STEP) / 256.0f;
}

// The tile's corners at path step: their texture coordinates, top left, bottom left, bottom right, top right.
std::array<std::array<float, 2>, 4> ZoomCornersAt(double step)
{
    float originX = PathValue(zoomPath, 4, 0, step, ZOOM_FRAMES);
    float originY = PathValue(zoomPath, 4, 1, step, ZOOM_FRAMES);
    float xa = PathValue(zoomPath, 4, 2, step, ZOOM_FRAMES);
    float ya = PathValue(zoomPath, 4, 3, step, ZOOM_FRAMES);
    // The screen's edges in 1993 samples: two pixels of 320 across a sample, the 4:3 middle 960 pixels wide.
    constexpr float LEFT = -160.0f / 6.0f;
    constexpr float RIGHT = (SCREEN_WIDTH - 160.0f) / 6.0f;
    const std::array<std::array<float, 2>, 4> samples = {{{LEFT, 0.0f}, {LEFT, 100.0f}, {RIGHT, 100.0f}, {RIGHT, 0.0f}}};
    std::array<std::array<float, 2>, 4> corners{};
    for (size_t corner = 0; corner < corners.size(); corner++)
        ZoomAt(originX, originY, xa, ya, samples[corner][0], samples[corner][1], &corners[corner][0], &corners[corner][1]);
    return corners;
}

void DrawZoom(double seconds)
{
    double step = (seconds - ZOOM_START) * demo::VGA_HZ * ZOOM_SPEED;
    // Motion blur: the frame's BLUR_SAMPLES moments, one on each texture unit, averaged in the register combiners in
    // one pass over the screen.
    constexpr double FRAME_TICKS = demo::VGA_HZ * ZOOM_SPEED / 60.0;
    std::array<std::array<std::array<float, 2>, 4>, BLUR_SAMPLES> moments;
    for (int sample = 0; sample < BLUR_SAMPLES; sample++)
        moments[static_cast<size_t>(sample)] = ZoomCornersAt(step - FRAME_TICKS * sample / BLUR_SAMPLES);
    for (int unit = BLUR_SAMPLES - 1; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tileTexture);
        // A little sharper than the mipmaps pick: the far tiles keep their detail.
        glTexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, -0.5f);
    }
    constexpr float SHARE = 1.0f / BLUR_SAMPLES;
    const GLfloat share[4] = {SHARE, SHARE, SHARE, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, share);
    // Two moments a stage; a stage's second input is nothing when there are no more moments.
    for (int stage = 0; stage < 2; stage++) {
        GLenum combiner = GL_COMBINER0_NV + static_cast<GLenum>(stage);
        bool second = 2 * stage + 1 < BLUR_SAMPLES;
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB + static_cast<GLenum>(2 * stage), GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_C_NV, second ? GL_TEXTURE1_ARB + static_cast<GLenum>(2 * stage) : GL_ZERO, GL_UNSIGNED_IDENTITY_NV,
                          GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerOutputNV(combiner, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, stage == 0 ? GL_SPARE0_NV : GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE,
                           GL_FALSE);
    }
    // The start's brighter flash and the end's white, mixed in by the final combiner: flat colour x its share +
    // the moments' average x the rest (the average added up in a third stage).
    std::array<GLfloat, 4> flat = {0.0f, 0.0f, 0.0f, 0.0f};
    double white = step - (ZOOM_FRAMES - ZOOM_WHITE_TICKS);
    if (step < ZOOM_FLASH_TICKS)
        flat = {1.0f, 0.95f, 0.85f, static_cast<float>((ZOOM_FLASH_TICKS - step) * 5.0 / 63.0)};
    if (white > 0.0)
        flat = {1.0f, 1.0f, 1.0f, static_cast<float>(std::min(1.0, white / ZOOM_WHITE_TICKS))};
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 3);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, flat.data());
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    const std::array<std::array<float, 2>, 4> screen = {{{0.0f, 0.0f}, {0.0f, SCREEN_HEIGHT}, {SCREEN_WIDTH, SCREEN_HEIGHT}, {SCREEN_WIDTH, 0.0f}}};
    glBegin(GL_QUADS);
    for (size_t corner = 0; corner < screen.size(); corner++) {
        for (size_t sample = 0; sample < moments.size(); sample++)
            glMultiTexCoord2f(GL_TEXTURE0 + static_cast<GLenum>(sample), moments[sample][corner][0], moments[sample][corner][1]);
        glVertex2f(screen[corner][0], screen[corner][1]);
    }
    glEnd();
    glDisable(GL_REGISTER_COMBINERS_NV);
    for (int unit = BLUR_SAMPLES - 1; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glTexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 0.0f);
        glDisable(GL_TEXTURE_2D);
    }
}

bool prepared = false;
bool pathsLoaded = false;
demo::preparation::Ticket preparedTicket = 0;  // the preparation's last step

}  // namespace

namespace parts {

void PrepareLnszoom()
{
    if (prepared)
        return;
    prepared = true;
    render::PreparePicture(FACE_PICTURE);
    demo::preparation::RunBetweenFrames([] {
        face = &render::LoadPicture(FACE_PICTURE);
    });
    demo::preparation::RunInBackground([] {
        tileTexels = MakeTile();
        pathsLoaded = LoadPaths();
        MakeGlassGrid();
        MakeLensPath();
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        tileTexture = UploadTile(tileTexels);
        tileTexels = render::CompressedTexels{};
    });
}

void StartLnszoom()
{
    PrepareLnszoom();
    demo::preparation::Finish(preparedTicket);
    dotTexture = render::MakeSoftDotTexture(64);
}

void DrawLnszoom(const demo::PartTime &time)
{
    double seconds = time.seconds;
    bool zooming = seconds >= ZOOM_START && tileTexture != 0 && face->texture != 0 && pathsLoaded;
    // The rotozoomer writes every pixel, and nothing here tests depth.
    if (!zooming) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    render::BeginScreenSpace();
    if (face->texture == 0 || !pathsLoaded)
        return;
    if (zooming) {
        DrawZoom(seconds);
        return;
    }
    if (seconds < REVEAL_START + 140.0 / demo::VGA_HZ)
        DrawReveal(seconds);
    else
        DrawFace();
    DrawEyes(seconds, Ease(seconds, REVEAL_START + 0.6, REVEAL_START + 2.0));
    if (seconds >= LENS_START)
        DrawLens(seconds);
}

void StopLnszoom()
{
    glDeleteTextures(1, &tileTexture);
    glDeleteTextures(1, &dotTexture);
    tileTexture = 0;
    dotTexture = 0;
    render::ReleasePicture(FACE_PICTURE);
    prepared = false;
}

}  // namespace parts
