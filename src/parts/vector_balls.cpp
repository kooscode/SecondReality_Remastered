// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// MINVBALL remastered: the vector balls over the floor. In the 1993 part (PSI's DOTS/MAIN.C, the port's minvball.cpp)
// 512 balls fall under gravity and bounce on a grey floor while the view sways from side to side; each 70 Hz tick one ball,
// in a shuffled order, is put back somewhere new: first on a 3D curve that sinks from high above (a string of balls
// pouring down), then on a wide ring above the floor tossed upward, then on a pulsing ring on the floor shot up (a
// fountain), then anywhere in a box (rain) while gravity fades to nothing and the view spins ever faster; then the screen
// flashes white and fades. Here the same script runs on the same ticks (interpolated between them for 60 frames a
// second) in 3D at the 1993 camera, widened to 16:9: each ball a glowing glass sphere (a point sprite, depth-tested)
// in colours that drift around the whole wheel over the part (spread a little across the formation, moved on at each
// bounce), with a bright core, a caustic, a highlight and a soft glow round it (no bloom over the screen and no trails,
// so the balls stay apart), a soft shadow under it, and its mirror
// image in a wet slate floor (scene/wet_floor.hpp: bump-lit, glinting, sharp in its puddles) that mirrors more toward the horizon and
// fades into the haze; smoke lit by the balls' colours billows low from both sides (scene/smoke_banks.hpp). The part
// opens with the second half of the camera's swing round from PLZPART's cube (scene/turn_between_parts.hpp).

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>
#include <xodk.hpp>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/frame_statistics.hpp"
#include "render/noise.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "scene/smoke_banks.hpp"
#include "scene/turn_between_parts.hpp"
#include "scene/wet_floor.hpp"

namespace {

using xodk::math::Vector3;

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr float TURN = 2.0f * std::numbers::pi_v<float>;

float Mix(float from, float to, float share)
{
    return from + (to - from) * share;
}

float SmoothStep(float edge0, float edge1, float value)
{
    float share = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

// --- The 1993 script

// The 1993 part fades its floor in for 130 ticks (measured on it with the port's headless build) before its first tick.
constexpr double LOOP_START_SECONDS = 1.855;

// The ticks at which the balls are put back in a new way, and the end.
constexpr int RING_TICK = 500;
constexpr int FOUNTAIN_TICK = 900;
constexpr int RAIN_TICK = 1700;
constexpr int SPIN_TICK = 1900;  // the view starts to spin and gravity to fade
constexpr int FLASH_TICK = 2360;
constexpr int WHITE_TICK = 2400;
constexpr int LAST_TICK = 2450;

constexpr int BALLS = 512;
constexpr int BOUNCE_LEVEL = 8105;  // where a ball's fall turns (1993 units, y down)
constexpr float BOUNCE_HUE_STEP = 0.02f;  // how far a bounce moves a ball's colour on (turns of the wheel)

// A ball: where it is, how fast it falls, and the tick it was last put back (so its motion is not drawn across the
// jump).
struct Ball {
    int x;
    int y;
    int z;
    int fall;
    int placedTick;
    float hue;  // its own offset on the colour wheel (0 to 1 a turn): the formation's gradient, nudged at each bounce
};

// The script's state after the last tick run.
struct Script {
    std::array<Ball, BALLS> balls;
    std::array<int, BALLS> order;  // the shuffled order balls are put back in
    int tick;
    int curve;     // the 1993 part's counter along the curves
    int next;      // the next place in order
    int gravity;
    int dropper;   // how high the string starts
    int sway;      // the view's swing counter
    int spin;      // the view's angle once it spins (1024 a turn)
    int spinSpeed;
    int angle;     // the view's angle this tick (1024 a turn)
    uint32_t seed;
};

Script script;

// The view's angle and every ball's place after the last two ticks, for drawing between them.
constexpr int HISTORY = 2;

struct TickPicture {
    std::array<Vector3, BALLS> places;
    float angle;
};

std::array<TickPicture, HISTORY> history;

// The C library rand() the 1993 part used, a linear congruential generator: 0 to 32767.
int Random()
{
    script.seed = script.seed * 214013u + 2531011u;
    return static_cast<int>((script.seed >> 16) & 0x7FFF);
}

// The 1993 parts' sine: 256 at a quarter of 1024.
int Sine1024(int index)
{
    return static_cast<int>(256.0 * std::sin(static_cast<double>(index & 1023) * std::numbers::pi * 2.0 / 1024.0));
}

int Cosine1024(int index)
{
    return Sine1024(index + 256);
}

void RecordTick()
{
    TickPicture &picture = history[static_cast<size_t>(script.tick % HISTORY)];
    for (int index = 0; index < BALLS; index++) {
        const Ball &ball = script.balls[static_cast<size_t>(index)];
        picture.places[static_cast<size_t>(index)] = Vector3{static_cast<float>(ball.x), static_cast<float>(ball.y), static_cast<float>(ball.z)};
    }
    picture.angle = static_cast<float>(script.angle);
}

void ResetScript()
{
    script.tick = 0;
    script.curve = 0;
    script.next = 0;
    script.gravity = 0;
    script.dropper = 22000;
    script.sway = 0;
    script.spin = 0;
    script.spinSpeed = -64;
    script.angle = 0;
    script.seed = 1;
    for (int index = 0; index < BALLS; index++)
        script.order[static_cast<size_t>(index)] = index;
    for (int swap = 0; swap < 500; swap++)
        std::swap(script.order[static_cast<size_t>(Random() % BALLS)], script.order[static_cast<size_t>(Random() % BALLS)]);
    for (int index = 0; index < BALLS; index++) {
        float hue = static_cast<float>(Random()) / 32767.0f;
        script.balls[static_cast<size_t>(index)] = Ball{0, 2560 - script.dropper, 0, 0, 0, hue};
    }
    RecordTick();
}

// Puts ball back where the script says at this tick.
void PlaceBall(Ball &ball)
{
    int tick = script.tick;
    int curve = script.curve;
    if (tick < RING_TICK) {
        ball.x = Sine1024(curve * 11) * 40;
        ball.y = Cosine1024(curve * 13) * 10 - script.dropper;
        ball.z = Sine1024(curve * 17) * 40;
        ball.fall = 0;
        ball.hue = 0.5f + 0.5f * std::sin(static_cast<float>(curve) * 0.021f);
    } else if (tick < FOUNTAIN_TICK) {
        ball.x = Cosine1024(curve * 15) * 55;
        ball.y = script.dropper;
        ball.z = Sine1024(curve * 15) * 55;
        ball.fall = -260;
        ball.hue = 0.5f + 0.45f * std::sin(static_cast<float>(curve) * 0.05f);
    } else if (tick < RAIN_TICK) {
        int radius = Sine1024(tick) / 8;
        ball.x = Cosine1024(curve * 66) * radius;
        ball.y = 8000;
        ball.z = Sine1024(curve * 66) * radius;
        ball.fall = -300;
        ball.hue = 0.5f + 0.5f * std::sin(static_cast<float>(tick) * 0.011f);
    } else {
        ball.x = Random() - 16384;
        ball.y = 8000 - Random() / 2;
        ball.z = Random() - 16384;
        ball.fall = 0;
        ball.hue = static_cast<float>(Random()) / 32767.0f;
        if (tick > SPIN_TICK && (tick & 31) == 0 && script.gravity > 0)
            script.gravity--;
    }
    ball.placedTick = tick;
}

// One 70 Hz tick of the 1993 part: a ball put back, the view turned, every ball moved.
void RunTick()
{
    script.tick++;
    if (script.tick == RING_TICK)
        script.curve = 0;
    Ball &placed = script.balls[static_cast<size_t>(script.order[static_cast<size_t>(script.next)])];
    script.next = (script.next + 1) % BALLS;
    if (script.tick < FLASH_TICK)
        PlaceBall(placed);
    if (script.dropper > 4000)
        script.dropper -= 100;
    script.angle = script.spin;
    script.sway += 2;
    if (script.tick > SPIN_TICK) {
        script.spin += script.spinSpeed / 64;
        script.spinSpeed--;
    } else {
        script.spin = Sine1024(script.sway);
    }
    script.curve++;
    if (script.tick == 1)
        script.gravity = 3;
    for (Ball &ball : script.balls) {
        ball.fall += script.gravity;
        int y = ball.y + ball.fall;
        if (y >= BOUNCE_LEVEL) {
            ball.fall = (-ball.fall * 13) >> 4;
            ball.hue += BOUNCE_HUE_STEP;
            y += ball.fall;
        }
        ball.y = y;
    }
    RecordTick();
}

// Runs the script up to tick (never back).
void RunScriptTo(int tick)
{
    tick = std::min(tick, LAST_TICK);
    while (script.tick < tick)
        RunTick();
}

// --- The scene in 3D

// The 1993 camera: a point at depth d = z' + 36000 (z' along the view once turned) shows at 160 + 288 x' / d,
// 100 + 256 y / d on the 320 x 200 screen; here the same vertical view, widened to 16:9.
constexpr float CAMERA_DISTANCE = 36000.0f;
constexpr double VIEW_HALF_HEIGHT = 100.0 / 256.0;
constexpr float FLOOR_LEVEL = 8192.0f;  // the 1993 shadows' plane
constexpr float BALL_RADIUS = 250.0f;
// The balls are drawn so that they touch the floor where they turn.
constexpr float BALL_LIFT = FLOOR_LEVEL - BOUNCE_LEVEL - BALL_RADIUS;
// A ball's diameter in pixels at the camera's distance, and the sprites' sizes from it.
constexpr float BALL_PIXELS = 2.0f * BALL_RADIUS * (SCREEN_HEIGHT / 2.0f) / static_cast<float>(VIEW_HALF_HEIGHT) / CAMERA_DISTANCE;

// How the view is turned: the 1993 view's angle about the vertical through the middle, and the camera's own turn to
// its right about the eye (the swing round from PLZPART's cube), both in radians.
struct View {
    float angle;
    float turn;
};

struct SpriteVertex {
    float position[3];
    float colour[4];
};

struct ShadowVertex {
    float position[3];
    float texture[2];
    float colour[4];
};

std::vector<SpriteVertex> ballSprites;
std::vector<SpriteVertex> mirrorSprites;
// How near each ball (and its mirror image) is, 0 to 1: the near ones glow a little more.
std::vector<float> ballNearness;
std::vector<float> mirrorNearness;
std::vector<ShadowVertex> shadowQuads;

// The colours drift around the whole wheel over the part, starting at the 1993 cyan; a ball's own offset spreads a
// little of the wheel across the formation.
constexpr float HUE_TURNS_A_SECOND = 0.035f;
constexpr float HUE_START = 0.5f;
constexpr float FORMATION_SPREAD = 0.22f;
// How bright the balls are: below full, so their colours stay saturated and they read apart in the dark.
constexpr float BALL_LIGHT = 0.72f;

// A ball's colour at hue (turns of the wheel), saturated with a little white, as bright as light (BALL_LIGHT times):
// each channel ramps up and down across the six sixths of the wheel.
Vector3 BallColour(float hue, float light)
{
    float wheel = (hue - std::floor(hue)) * 6.0f;
    const float centres[3] = {0.0f, 2.0f, 4.0f};  // where red, green and blue are full
    float channels[3];
    for (int channel = 0; channel < 3; channel++) {
        float distance = std::fabs(wheel - centres[channel]);
        distance = std::min(distance, 6.0f - distance);
        channels[channel] = 0.08f + 0.92f * std::clamp(2.0f - distance, 0.0f, 1.0f);
    }
    return Vector3{channels[0], channels[1], channels[2]} * light;
}

// The haze: how much of a point at eye depth is lost in it.
float HazeAt(float depth)
{
    return 0.85f * SmoothStep(28000.0f, 90000.0f, depth);
}

// The sprites and shadows at tick (fractional: the balls between their places at the ticks around it).
void BuildBalls(double tick, float light)
{
    ballSprites.clear();
    mirrorSprites.clear();
    ballNearness.clear();
    mirrorNearness.clear();
    shadowQuads.clear();
    int current = script.tick;
    auto share = static_cast<float>(std::clamp(tick - static_cast<double>(current - 1), 0.0, 1.0));
    const TickPicture &now = history[static_cast<size_t>(current % HISTORY)];
    const TickPicture &before = history[static_cast<size_t>((current + HISTORY - 1) % HISTORY)];
    float angle = Mix(before.angle, now.angle, share) * TURN / 1024.0f;
    float sine = std::sin(angle);
    float cosine = std::cos(angle);
    // The balls not yet put back anywhere all start in one place: one of them stands for them all.
    bool startShown = false;
    for (int index = 0; index < BALLS; index++) {
        const Ball &ball = script.balls[static_cast<size_t>(index)];
        if (ball.placedTick == 0) {
            if (startShown)
                continue;
            startShown = true;
        }
        Vector3 place = now.places[static_cast<size_t>(index)];
        bool moved = ball.placedTick < current && current > 0;
        if (moved)
            place = before.places[static_cast<size_t>(index)] + share * (place - before.places[static_cast<size_t>(index)]);
        place.y += BALL_LIFT;
        float depth = place.z * cosine - place.x * sine + CAMERA_DISTANCE;
        float haze = HazeAt(depth);
        float hue = HUE_START + HUE_TURNS_A_SECOND * static_cast<float>(tick / demo::VGA_HZ) + FORMATION_SPREAD * ball.hue;
        Vector3 colour = BallColour(hue, BALL_LIGHT * light * (1.0f - haze));
        ballSprites.push_back(SpriteVertex{{place.x, place.y, place.z}, {colour.x, colour.y, colour.z, 1.0f}});
        float nearness = SmoothStep(46000.0f, 24000.0f, depth);
        ballNearness.push_back(nearness);
        // The mirror image in the polished floor: about half as bright as the ball, darker the farther below the floor it
        // lies (the light travels twice the ball's height).
        Vector3 mirrored{place.x, 2.0f * FLOOR_LEVEL - place.y, place.z};
        float below = 2.0f * std::max(FLOOR_LEVEL - place.y, 0.0f);
        float mirrorLight = 0.9f * std::exp(-below / 26000.0f);
        Vector3 mirrorColour = colour * mirrorLight;
        mirrorSprites.push_back(SpriteVertex{{mirrored.x, mirrored.y, mirrored.z}, {mirrorColour.x, mirrorColour.y, mirrorColour.z, 1.0f}});
        mirrorNearness.push_back(nearness * mirrorLight);

        // The shadow: wider and fainter the higher the ball, none once too faint to see (its fill is not free).
        float above = std::max(FLOOR_LEVEL - place.y - BALL_RADIUS, 0.0f);
        float strength = 0.7f * light * std::clamp(1.0f - above / 14000.0f, 0.0f, 1.0f) * (1.0f - haze);
        if (strength > 0.06f) {
            float size = BALL_RADIUS * (1.3f + above / 8000.0f);
            const float corners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
            for (const float *corner : corners) {
                shadowQuads.push_back(ShadowVertex{{place.x + corner[0] * size, FLOOR_LEVEL, place.z + corner[1] * size},
                                                   {(corner[0] + 1.0f) / 2.0f, (corner[1] + 1.0f) / 2.0f},
                                                   {0.0f, 0.0f, 0.0f, strength}});
            }
        }
    }
}

// --- Textures

// A glowing glass sphere lit from above, left and in front, as light to add: a bright core in a body dim enough to
// see the floor, the smoke and other balls through it, the light gathered into a caustic low on its far side, a little
// light bounced from the floor below, its rim fading softly to nothing (premultiplied: black outside), so it flows
// into the halo round it with no dark or hard edge. Rows run from the sprite's top.
GLuint MakeSphereTexture(int size)
{
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 4));
    const Vector3 light = xodk::math::Normalize(Vector3{-0.5f, 0.6f, 0.62f});
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float across = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            float up = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f;
            float distance = across * across + up * up;
            uint8_t *texel = &texels[static_cast<size_t>((y * size + x) * 4)];
            if (distance >= 1.0f) {
                texel[0] = 0;
                texel[1] = 0;
                texel[2] = 0;
                texel[3] = 0;
                continue;
            }
            Vector3 normal{across, up, std::sqrt(1.0f - distance)};
            float diffuse = std::max(xodk::math::Dot(normal, light), 0.0f);
            float bounce = 0.1f * std::max(-normal.y, 0.0f);
            float core = 0.75f * std::exp(-distance * 3.5f);
            float causticX = across - 0.28f;
            float causticY = up + 0.36f;
            float caustic = 0.3f * std::exp(-(causticX * causticX + causticY * causticY) * 9.0f);
            float level = std::clamp(0.3f + 0.2f * diffuse + bounce + 0.8f * core + caustic, 0.0f, 1.0f);
            float edge = 1.0f - SmoothStep(0.8f, 1.0f, std::sqrt(distance));
            auto value = static_cast<uint8_t>(level * edge * 255.0f);
            texel[0] = value;
            texel[1] = value;
            texel[2] = value;
            texel[3] = 255;
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    return texture;
}

// The sphere's highlight alone, white, for adding over it.
GLuint MakeHighlightTexture(int size)
{
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 4));
    const Vector3 half = xodk::math::Normalize(xodk::math::Normalize(Vector3{-0.5f, 0.6f, 0.62f}) + Vector3{0.0f, 0.0f, 1.0f});
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float across = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            float up = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f;
            float distance = across * across + up * up;
            float level = 0.0f;
            if (distance < 1.0f) {
                Vector3 normal{across, up, std::sqrt(1.0f - distance)};
                level = std::pow(std::max(xodk::math::Dot(normal, half), 0.0f), 36.0f);
            }
            uint8_t *texel = &texels[static_cast<size_t>((y * size + x) * 4)];
            texel[0] = 255;
            texel[1] = 255;
            texel[2] = 255;
            texel[3] = static_cast<uint8_t>(level * 255.0f);
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    return texture;
}

// --- The floor

// Wet slate in squares of TILE across (two by two in its textures, STONE_SIZE texels across: small, as this part's
// floor is dark): two close dark tones, grained, pitted and worn, with puddles that mirror the balls sharply.
constexpr float TILE = 4000.0f;
constexpr int STONE_SIZE = 256;
constexpr scene::StoneColours SLATE{{0.17f, 0.18f, 0.22f}, {0.3f, 0.31f, 0.36f}, {0.09f, 0.095f, 0.12f}, {0.22f, 0.23f, 0.28f},
                                    {0.03f, 0.03f, 0.035f}, 0.8f, 0.9f};

// The floor is laid each frame in front of the eye, from the bottom of the view to the far clip (or the haze), its grid fine enough
// that the reflection's screen coordinates, worked out at its corners, stay true between them; its squares stay put in
// the world.
constexpr int FLOOR_COLUMNS = 32;
constexpr int FLOOR_ROWS = 40;
constexpr float FLOOR_NEAREST = 17000.0f;
constexpr float FLOOR_FARTHEST = 190000.0f;

// The lamp whose highlights glint on the wet floor, in the eye's axes: high up and far beyond the balls.
constexpr Vector3 LAMP{-30000.0f, -60000.0f, 160000.0f};

std::vector<scene::WetFloorVertex> floorGrid;
std::vector<uint16_t> floorIndices;
GLuint floorBuffer = 0;

// The wet patches: the noise at each of its 256 x 256 cells (WET_CELL across, repeating), worked out the first time a
// floor vertex lands in it; below 0 until then.
constexpr float WET_CELL = 700.0f;
std::vector<float> wetCells;

float WetnessAt(float x, float z)
{
    if (wetCells.empty())
        wetCells.assign(256 * 256, -1.0f);
    int column = static_cast<int>(x / WET_CELL + 8192.0f) % 256;
    int row = static_cast<int>(z / WET_CELL + 8192.0f) % 256;
    float &cell = wetCells[static_cast<size_t>(row * 256 + column)];
    if (cell < 0.0f)
        cell = 0.6f + 0.4f * SmoothStep(0.35f, 0.65f, render::TiledNoise(column, row, 256, 83));
    return cell;
}

// The floor for view: a soft light near the eye tinted by the balls' colour (glow), darker away from it, as the 1993
// floor's rows darkened toward the horizon (the haze, drawn as fog, takes the far floor), the share it mirrors rising
// toward the horizon and in wet patches.
void BuildFloor(const View &view, float light, Vector3 glow, float farthest)
{
    floorGrid.clear();
    // A point of the eye's axes in the world, distance from the middle (0 for a direction), the turns' sines worked out once.
    float turnSine = std::sin(-view.turn);
    float turnCosine = std::cos(-view.turn);
    float angleSine = std::sin(view.angle);
    float angleCosine = std::cos(view.angle);
    auto eyeToWorld = [&](Vector3 point, float distance) {
        Vector3 unturned{point.x * turnCosine - point.z * turnSine, point.y, point.x * turnSine + point.z * turnCosine};
        unturned.z -= distance;
        return Vector3{unturned.x * angleCosine - unturned.z * angleSine, unturned.y, unturned.x * angleSine + unturned.z * angleCosine};
    };
    const float halfWidth = static_cast<float>(VIEW_HALF_HEIGHT) * SCREEN_WIDTH / SCREEN_HEIGHT * 1.15f;
    for (int row = 0; row <= FLOOR_ROWS; row++) {
        float share = static_cast<float>(row) / FLOOR_ROWS;
        float depth = Mix(FLOOR_NEAREST, farthest, share * share);
        for (int column = 0; column <= FLOOR_COLUMNS; column++) {
            Vector3 eye{Mix(-halfWidth, halfWidth, static_cast<float>(column) / FLOOR_COLUMNS) * depth, FLOOR_LEVEL, depth};
            Vector3 world = eyeToWorld(eye, CAMERA_DISTANCE);
            Vector3 toEye = xodk::math::Normalize(-eye);
            Vector3 toLamp = xodk::math::Normalize(LAMP - eye);
            float grazing = 1.0f - std::fabs(toEye.y);
            float wetness = WetnessAt(world.x, world.z);
            float level = 0.5f * light * (0.22f - 0.15f * SmoothStep(14000.0f, 80000.0f, depth));
            Vector3 lit = level * (Vector3{0.8f, 0.85f, 1.0f} + 0.5f * glow);
            scene::WetFloorVertex vertex{};
            vertex.position[0] = world.x;
            vertex.position[1] = world.y;
            vertex.position[2] = world.z;
            vertex.stone[0] = world.x / (2.0f * TILE);
            vertex.stone[1] = world.z / (2.0f * TILE);
            vertex.screen[0] = 0.5f + 0.5f * eye.x / eye.z / (static_cast<float>(VIEW_HALF_HEIGHT) * SCREEN_WIDTH / SCREEN_HEIGHT);
            vertex.screen[1] = 0.5f - 0.5f * eye.y / eye.z / static_cast<float>(VIEW_HALF_HEIGHT);
            vertex.light[0] = lit.x;
            vertex.light[1] = lit.y;
            vertex.light[2] = lit.z;
            vertex.light[3] = (0.5f + 0.5f * grazing * grazing) * wetness;
            scene::SetHalfway(vertex, eyeToWorld(xodk::math::Normalize(toEye + toLamp), 0.0f));
            floorGrid.push_back(vertex);
        }
    }
    if (floorIndices.empty()) {
        for (int row = 0; row < FLOOR_ROWS; row++) {
            for (int column = 0; column < FLOOR_COLUMNS; column++) {
                auto corner = static_cast<uint16_t>(row * (FLOOR_COLUMNS + 1) + column);
                floorIndices.insert(floorIndices.end(), {corner, static_cast<uint16_t>(corner + 1),
                                                         static_cast<uint16_t>(corner + FLOOR_COLUMNS + 2), corner,
                                                         static_cast<uint16_t>(corner + FLOOR_COLUMNS + 2),
                                                         static_cast<uint16_t>(corner + FLOOR_COLUMNS + 1)});
            }
        }
    }
    if (floorBuffer == 0)
        glGenBuffers(1, &floorBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, floorBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(floorGrid.size() * sizeof(scene::WetFloorVertex)), floorGrid.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// --- Drawing

GLuint sphereTexture = 0;
GLuint highlightTexture = 0;
GLuint glowTexture = 0;
scene::WetStone slate;
GLuint smokeTexture = 0;

// The balls mirrored in the floor, drawn as the eye sees them below it, read by the floor where its slopes push it.
constexpr int REFLECTION_WIDTH = 512;
constexpr int REFLECTION_HEIGHT = 256;
render::RenderTarget reflectionTarget;

// The smoke, drawn small and added over the screen (scene::BeginSmallSmoke).
constexpr int SMOKE_TARGET_WIDTH = 512;
constexpr int SMOKE_TARGET_HEIGHT = 256;
render::RenderTarget smokeTarget;

// The height of what is drawn into over the screen's: the sprites' sizes in pixels scale with it.
float pixelScale = 1.0f;

void SetUpScreenSpace()
{
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
}

void DrawScreenQuad(float top, float bottom, const float *topColour, const float *bottomColour)
{
    glBegin(GL_QUADS);
    glColor4fv(topColour);
    glVertex2f(0.0f, top);
    glVertex2f(SCREEN_WIDTH, top);
    glColor4fv(bottomColour);
    glVertex2f(SCREEN_WIDTH, bottom);
    glVertex2f(0.0f, bottom);
    glEnd();
}

// The haze's colour at the horizon.
constexpr float HAZE[3] = {0.012f, 0.022f, 0.03f};

// The smoke banks: GLENZ's SMOKE_SCALE times as large (this floor lies that much farther below the eye), the nearest
// SMOKE_NEAR_DEPTH away, lit by the balls' colours at SMOKE_LIGHT.
constexpr float SMOKE_SCALE = 5.0f;
constexpr float SMOKE_NEAR_DEPTH = 30000.0f;
constexpr float SMOKE_DEPTH_STEP = 16000.0f;
constexpr float SMOKE_LIGHT = 0.39f;

// The night above the floor: the screen cleared to the haze (which the floor fades into below the horizon), black
// overhead.
void DrawBackdrop(float light)
{
    glClearColor(HAZE[0] * light, HAZE[1] * light, HAZE[2] * light, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    SetUpScreenSpace();
    const float top[4] = {0.0f, 0.0f, 0.01f * light, 1.0f};
    const float horizon[4] = {HAZE[0] * light, HAZE[1] * light, HAZE[2] * light, 1.0f};
    DrawScreenQuad(0.0f, SCREEN_HEIGHT / 2.0f, top, horizon);
}

// The 1993 camera turned as view says, into a viewport of width x height.
void SetUpCamera(const View &view, int width, int height)
{
    glViewport(0, 0, width, height);
    pixelScale = static_cast<float>(height) / SCREEN_HEIGHT;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    constexpr double NEAR = 500.0;
    double right = VIEW_HALF_HEIGHT * SCREEN_WIDTH / SCREEN_HEIGHT * NEAR;
    glFrustum(-right, right, -VIEW_HALF_HEIGHT * NEAR, VIEW_HALF_HEIGHT * NEAR, NEAR, 200000.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    // The camera's own turn about the eye; the 1993 world has y down and z away from the eye; the view turns about the
    // vertical through the middle.
    glRotatef(view.turn * 360.0f / TURN, 0.0f, 1.0f, 0.0f);
    glScalef(1.0f, -1.0f, -1.0f);
    glTranslatef(0.0f, 0.0f, CAMERA_DISTANCE);
    glRotatef(view.angle * 360.0f / TURN, 0.0f, 1.0f, 0.0f);
}

// The modelview of the eye's own axes (y down, z away), not turned with the camera: for what hangs by the eye and stays
// still on the screen while the camera turns.
void SetUpEyeAxes()
{
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glScalef(1.0f, -1.0f, -1.0f);
}

void DrawSprites(const std::vector<SpriteVertex> &sprites)
{
    if (sprites.empty())
        return;
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(SpriteVertex), sprites.data()->position);
    glColorPointer(4, GL_FLOAT, sizeof(SpriteVertex), sprites.data()->colour);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(sprites.size()));
    render::CountDraw(static_cast<int>(sprites.size() * 2));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

// The balls: the sphere sprite added as light over their glows (so each ball flows into its halo and overlapping balls
// add up like lights), depth tested against the floor (when depthTested: targets have no depth buffer).
void DrawSolidBalls(const std::vector<SpriteVertex> &sprites, bool depthTested)
{
    render::BeginDots(sphereTexture, CAMERA_DISTANCE);
    glBlendFunc(GL_ONE, GL_ONE);
    if (depthTested)
        glEnable(GL_DEPTH_TEST);
    else
        glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glPointSize(BALL_PIXELS * pixelScale);
    DrawSprites(sprites);
    render::EndDots();
}

// The highlights on sprites, white and added, behind nearer balls (when depthTested): on the nearer half of the balls
// (nearness, one a sprite), fading out toward the farther half, whose small highlights are not worth their fill.
std::vector<SpriteVertex> highlightSprites;

void DrawHighlights(const std::vector<SpriteVertex> &sprites, const std::vector<float> &nearness, float light, bool depthTested)
{
    highlightSprites.clear();
    for (size_t index = 0; index < sprites.size(); index++) {
        if (nearness[index] <= 0.0f)
            continue;
        SpriteVertex sprite = sprites[index];
        sprite.colour[0] = 1.0f;
        sprite.colour[1] = 1.0f;
        sprite.colour[2] = 1.0f;
        sprite.colour[3] = 0.8f * light * std::min(4.0f * nearness[index], 1.0f);
        highlightSprites.push_back(sprite);
    }
    render::BeginDots(highlightTexture, CAMERA_DISTANCE);
    if (depthTested)
        glEnable(GL_DEPTH_TEST);
    else
        glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glPointSize(BALL_PIXELS * pixelScale);
    DrawSprites(highlightSprites);
    render::EndDots();
}

// A glow round each of sprites, size times a ball across, added (into a target, which has no depth); the near ones
// (nearness, one a sprite) a little stronger. Round the balls (GLOW_SIZE) it is a soft halo the ball's own light flows
// into, clear on the screen without melting neighbours together; in the floor's mirror wider (MIRROR_GLOW_SIZE), so
// the wet stone shows the balls' light under them.
constexpr float GLOW_SIZE = 2.6f;
constexpr float MIRROR_GLOW_SIZE = 3.0f;
std::vector<SpriteVertex> glowSprites;

void DrawGlows(const std::vector<SpriteVertex> &sprites, const std::vector<float> &nearness, float light, float size)
{
    glowSprites = sprites;
    for (size_t index = 0; index < glowSprites.size(); index++)
        glowSprites[index].colour[3] = (0.37f + 0.15f * nearness[index]) * light;
    render::BeginDots(glowTexture, CAMERA_DISTANCE);
    glDisable(GL_DEPTH_TEST);
    glPointSize(BALL_PIXELS * size * pixelScale);
    DrawSprites(glowSprites);
    render::EndDots();
}

// Where the haze starts and where it is whole, as thick as fogIn (0 to 1) has made it.
float HazeStart(float fogIn)
{
    return Mix(150000.0f, 24000.0f, fogIn);
}

float HazeEnd(float fogIn)
{
    return Mix(400000.0f, 110000.0f, fogIn);
}

// The wet floor over the balls' reflection, fogged into the haze far away (as thick as fogIn, 0 to 1, has made it),
// writing depth.
void DrawFloor(float light, float fogIn)
{
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    const Vector3 haze{HAZE[0] * light, HAZE[1] * light, HAZE[2] * light};
    scene::DrawWetFloor(slate, reflectionTarget.texture, floorBuffer, static_cast<GLuint>(floorGrid.size()), floorIndices,
                        scene::WetFloorLight{Vector3{0.3f, 0.32f, 0.4f} * light, haze, HazeStart(fogIn), HazeEnd(fogIn)});
}

// The soft shadows, darkening the floor (drawn on it, so no depth test).
void DrawShadows()
{
    if (shadowQuads.empty())
        return;
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, glowTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(ShadowVertex), shadowQuads.data()->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(ShadowVertex), shadowQuads.data()->texture);
    glColorPointer(4, GL_FLOAT, sizeof(ShadowVertex), shadowQuads.data()->colour);
    glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(shadowQuads.size()));
    render::CountDraw(static_cast<int>(shadowQuads.size() / 2));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The end: the 1993 palette ran up to a blue-white over 40 ticks, then the whole screen was one grey fading to black.
void DrawFlash(double tick)
{
    if (tick < FLASH_TICK)
        return;
    SetUpScreenSpace();
    glEnable(GL_BLEND);
    if (tick < WHITE_TICK) {
        auto since = static_cast<float>(tick - FLASH_TICK);
        glBlendFunc(GL_ONE, GL_ONE);
        const float white[4] = {std::min(since * 3.0f / 63.0f, 1.0f), std::min(since * 3.0f / 63.0f, 1.0f), std::min(since * 4.0f / 63.0f, 1.0f), 1.0f};
        DrawScreenQuad(0.0f, SCREEN_HEIGHT, white, white);
    } else {
        float level = std::max(63.0f - 2.0f * static_cast<float>(tick - WHITE_TICK), 0.0f) / 63.0f;
        glBlendFunc(GL_ONE, GL_ZERO);
        const float grey[4] = {level, level, level, 1.0f};
        DrawScreenQuad(0.0f, SCREEN_HEIGHT, grey, grey);
    }
    glDisable(GL_BLEND);
}

// The smoke banks (as thick as density has made them, drifting by seconds, lit leftColour and rightColour) and the
// balls' glows (when glows) into the smoke's target, then added over the screen; leaves the screen bound with its
// camera set for view. The glows gather there in 32 bits a channel: added straight onto the 16-bit screen their faint
// edges would round away to nothing. The balls drawn over them afterwards hide their middles.
void DrawSmokeAndGlows(const View &view, float density, float seconds, Vector3 leftColour, Vector3 rightColour, bool glows, float light)
{
    if (smokeTarget.framebuffer == 0 || (density <= 0.0f && !glows))
        return;
    scene::BeginSmallSmoke(smokeTarget);
    SetUpCamera(view, SMOKE_TARGET_WIDTH, SMOKE_TARGET_HEIGHT);
    SetUpEyeAxes();
    scene::DrawSmokeBanks(smokeTexture, scene::SmokeLayout{SMOKE_SCALE, SMOKE_NEAR_DEPTH, SMOKE_DEPTH_STEP}, FLOOR_LEVEL, 1.0f, density, seconds,
                          leftColour, rightColour);
    if (glows) {
        SetUpCamera(view, SMOKE_TARGET_WIDTH, SMOKE_TARGET_HEIGHT);
        DrawGlows(ballSprites, ballNearness, light, GLOW_SIZE);
    }
    scene::AddSmallSmoke(smokeTarget, SCREEN_WIDTH, SCREEN_HEIGHT);
    SetUpCamera(view, SCREEN_WIDTH, SCREEN_HEIGHT);
}

// Leaves the GL as the next part expects it.
void RestoreState()
{
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_DEPTH_TEST);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glPointSize(1.0f);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

// The preparation (demo/preparation.hpp): the slate's texels until they are its textures, whether it is queued, and its
// last step.
scene::WetStoneTexels slateTexels;
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;

// Draws once with every texture and the floor's buffer, into the reflection's target, cleared again: the GPU takes the
// textures' first use now rather than on the part's first frame (sdk/PERFORMANCE.md, "First uses cost").
void WarmUp()
{
    if (reflectionTarget.framebuffer == 0)
        return;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, reflectionTarget.framebuffer);
    View view{0.0f, 0.0f};
    SetUpCamera(view, REFLECTION_WIDTH, REFLECTION_HEIGHT);
    BuildFloor(view, 1.0f, Vector3{1.0f, 1.0f, 1.0f}, FLOOR_FARTHEST);
    // The floor reads the glow texture where its reflection would be: the target cannot read itself.
    glDisable(GL_DEPTH_TEST);
    scene::DrawWetFloor(slate, glowTexture, floorBuffer, static_cast<GLuint>(floorGrid.size()), floorIndices,
                        scene::WetFloorLight{Vector3{1.0f, 1.0f, 1.0f}, Vector3{0.0f, 0.0f, 0.0f}, 24000.0f, 110000.0f});
    std::vector<SpriteVertex> sprites{SpriteVertex{{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}}};
    std::vector<float> nearness{1.0f};
    DrawSolidBalls(sprites, false);
    DrawHighlights(sprites, nearness, 1.0f, false);
    DrawGlows(sprites, nearness, 1.0f, GLOW_SIZE);
    SetUpEyeAxes();
    scene::DrawSmokeBanks(smokeTexture, scene::SmokeLayout{SMOKE_SCALE, SMOKE_NEAR_DEPTH, SMOKE_DEPTH_STEP}, FLOOR_LEVEL, 1.0f, 1.0f, 0.0f,
                          Vector3{1.0f, 1.0f, 1.0f}, Vector3{1.0f, 1.0f, 1.0f});
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    RestoreState();
}

}  // namespace

namespace parts {

void PrepareVectorBalls()
{
    if (prepared)
        return;
    prepared = true;
    // The small textures and the targets first, behind PLZPART's white start; the slate's texels are worked out on the
    // worker, then made textures and drawn with once. Each step between frames is kept short, as the later ones fall
    // in the plasma, which has no frame time to spare.
    demo::preparation::RunBetweenFrames([] {
        sphereTexture = MakeSphereTexture(64);
        highlightTexture = MakeHighlightTexture(64);
        glowTexture = render::MakeSoftDotTexture(64);
    });
    demo::preparation::RunBetweenFrames([] {
        smokeTexture = scene::MakeSmokeTexture();
    });
    demo::preparation::RunBetweenFrames([] {
        reflectionTarget = render::CreateRenderTarget(REFLECTION_WIDTH, REFLECTION_HEIGHT);
        smokeTarget = render::CreateRenderTarget(SMOKE_TARGET_WIDTH, SMOKE_TARGET_HEIGHT);
    });
    demo::preparation::RunInBackground([] {
        slateTexels = scene::MakeWetStoneTexels(SLATE, STONE_SIZE);
    });
    demo::preparation::RunBetweenFrames([] {
        slate = scene::UploadWetStone(slateTexels);
        slateTexels = scene::WetStoneTexels{};
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        WarmUp();
        RestoreState();
    });
}

void StartVectorBalls()
{
    ResetScript();
    PrepareVectorBalls();
    demo::preparation::Finish(preparedTicket);
    RestoreState();
}

void DrawVectorBalls(const demo::PartTime &time)
{
    double tick = (time.seconds - LOOP_START_SECONDS) * demo::VGA_HZ;
    float light = std::clamp(static_cast<float>(time.seconds / LOOP_START_SECONDS), 0.0f, 1.0f);
    if (tick >= WHITE_TICK) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        DrawFlash(tick);
        RestoreState();
        return;
    }
    // The second half of the camera's swing round from PLZPART's cube.
    View view{0.0f, scene::TurnBetweenParts(time.seconds + scene::TURN_SECONDS / 2.0) - std::numbers::pi_v<float>};
    bool ballsShown = tick >= 0.0;
    if (ballsShown) {
        RunScriptTo(static_cast<int>(std::floor(tick)) + 1);
        BuildBalls(tick, light);
        const TickPicture &now = history[static_cast<size_t>(script.tick % HISTORY)];
        const TickPicture &before = history[static_cast<size_t>((script.tick + HISTORY - 1) % HISTORY)];
        auto share = static_cast<float>(std::clamp(tick - static_cast<double>(script.tick - 1), 0.0, 1.0));
        view.angle = Mix(before.angle, now.angle, share) * TURN / 1024.0f;
    }
    // The balls' colour now, for the light they throw on the floor and the smoke, and either side of it.
    float hue = HUE_START + HUE_TURNS_A_SECOND * static_cast<float>(std::max(tick, 0.0) / demo::VGA_HZ) + 0.5f * FORMATION_SPREAD;
    Vector3 glow = BallColour(hue, 1.0f);

    // The balls mirrored in the floor, into the reflection's target.
    if (reflectionTarget.framebuffer != 0) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, reflectionTarget.framebuffer);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        SetUpCamera(view, REFLECTION_WIDTH, REFLECTION_HEIGHT);
        if (ballsShown) {
            DrawSolidBalls(mirrorSprites, false);
            DrawGlows(mirrorSprites, mirrorNearness, light, MIRROR_GLOW_SIZE);
        }
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    }

    DrawBackdrop(light);
    SetUpCamera(view, SCREEN_WIDTH, SCREEN_HEIGHT);
    // The smoke and haze thicken in as the camera turns to the balls and a second after, rather than turning in with it.
    float fogIn = SmoothStep(0.0f, static_cast<float>(scene::TURN_SECONDS / 2.0) + 1.0f, static_cast<float>(time.seconds));
    // The floor ends where the haze is whole: past it the backdrop shows the haze's colour.
    BuildFloor(view, light, glow, std::min(FLOOR_FARTHEST, HazeEnd(fogIn)));
    DrawFloor(light, fogIn);
    if (ballsShown)
        DrawShadows();
    // Smoke billowing low from both sides, lit by the balls' colours a little round the wheel either way, still on the
    // screen while the camera turns.
    DrawSmokeAndGlows(view, fogIn, static_cast<float>(time.seconds), BallColour(hue + 0.12f, SMOKE_LIGHT * light),
                      BallColour(hue - 0.12f, SMOKE_LIGHT * light), ballsShown, light);
    SetUpCamera(view, SCREEN_WIDTH, SCREEN_HEIGHT);
    if (ballsShown) {
        DrawSolidBalls(ballSprites, true);
        DrawHighlights(ballSprites, ballNearness, light, true);
    }
    DrawFlash(tick);
    RestoreState();
}

void StopVectorBalls()
{
    prepared = false;
    glDeleteTextures(1, &sphereTexture);
    glDeleteTextures(1, &highlightTexture);
    glDeleteTextures(1, &glowTexture);
    glDeleteTextures(1, &smokeTexture);
    sphereTexture = 0;
    highlightTexture = 0;
    glowTexture = 0;
    smokeTexture = 0;
    scene::DeleteWetStone(slate);
    render::FreeRenderTarget(reflectionTarget);
    render::FreeRenderTarget(smokeTarget);
    glDeleteBuffers(1, &floorBuffer);
    floorBuffer = 0;
    floorGrid = std::vector<scene::WetFloorVertex>();
    floorIndices = std::vector<uint16_t>();
    wetCells = std::vector<float>();
}

}  // namespace parts
