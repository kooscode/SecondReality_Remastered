// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// RAYSCRL remastered: the sword out of the water. The 1993 part (TRUG's WATER/DEMO.PAS, the port's rayscrl.cpp) shows a
// raytraced picture of dark blue water rippling round a point, with chrome balls on the right, fading in from black over
// 127 ticks; at the music's cue a strip of 400 columns (a fireball, then a sword wrapped in thorns, then the dust it
// leaves) slides out of the ripples' centre towards the viewer and past them at the top left, one column every third
// tick through a path 158 columns long, mirrored in the balls and the water by precomputed tables; at the next cue the
// palette fades to black over 64 ticks. Here the same shot is a real scene on the 1993 seconds: still, dark water under
// a misty moonlit sky, a low swell and a fine wind texture on it (two dependent reads of a mirror image of the scene, bent
// per pixel through the texture shaders, Fresnel and mist in the register combiners); it stirs, bulges and boils as the
// fire breaks out, splashes, and sends out rings that spread, widen and die away, and every drop that falls back makes
// rings of its own, the wide guard heaving it again, before the surface settles. Chrome and glass orbs float in it,
// each mirroring the world (the sky, the water, the sword, the fire and each other) through a cube map drawn again a
// face or two at a time, with the water's caustics playing on them. The sword is a solid made from its new picture
// (tools/closing_art.py: SWORD.RGBA, SWORD.MESH, SWORD_NORMALS.RGBA), lit per pixel in the register combiners, and it
// burns: it rises out of the water shedding a sheet of water and drops, tongues of flame licking along its edges and
// streaming back from its point, a plume of smoke and a stream of embers trailing it as it flies on past the top left;
// the fire and the moon glowing through a small blurred layer of what shines. Each thing is where its 1993 column would be.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <span>
#include <vector>
#include <xodk.hpp>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/frame_statistics.hpp"
#include "render/glow_targets.hpp"
#include "render/noise.hpp"
#include "render/picture.hpp"
#include "render/raw_art.hpp"
#include "render/reflection_cube.hpp"
#include "render/scatter_random.hpp"
#include "render/sprites.hpp"
#include "scene/bloom.hpp"
#include "scene/glow_billboards.hpp"

namespace {

using xodk::math::Matrix4;
using xodk::math::Vector3;
using xodk::math::Vector4;

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr float PI = std::numbers::pi_v<float>;

float SmoothStep(float edge0, float edge1, float value)
{
    float share = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

// A sine good to a few thousandths, for the water's inner loops (a parabola refined once, after reducing to -pi..pi).
float FastSine(float angle)
{
    constexpr float TURN = 2.0f * PI;
    // Whole turns taken off, rounded to the nearest by truncating (a single conversion; floor is a library call here).
    float turns = angle * (1.0f / TURN);
    angle -= TURN * static_cast<float>(static_cast<int>(turns >= 0.0f ? turns + 0.5f : turns - 0.5f));
    float value = (4.0f / PI) * angle - (4.0f / (PI * PI)) * angle * std::fabs(angle);
    return 0.775f * value + 0.225f * value * std::fabs(value);
}

float FastCosine(float angle)
{
    return FastSine(angle + PI / 2.0f);
}

Vector3 Scatter(uint32_t seed)
{
    return Vector3{render::ScatterRandom(seed) - 0.5f, render::ScatterRandom(seed + 1) - 0.5f, render::ScatterRandom(seed + 2) - 0.5f};
}

uint8_t ToByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// --- The 1993 script, in seconds from the part's start

constexpr float FADE_IN_START = 0.327f;   // the music's first cue
constexpr float FADE_IN_SECONDS = 1.812f; // 127 ticks
constexpr float SCROLL_START = 9.557f;    // the cue the strip starts sliding at
constexpr float FADE_OUT_START = 28.608f;
constexpr float FADE_OUT_SECONDS = 0.913f;  // 64 ticks
constexpr float COLUMNS_A_SECOND = static_cast<float>(demo::VGA_HZ / 3.0);
constexpr float PATH_COLUMNS = 158.0f;

// Where things lie on the strip, in its columns from the first.
constexpr float IGNITION_COLUMN = 88.0f;  // fire bursts out of the water just before the sword's point
// The sword is longer than the 1993 one (its point at column 140), so it fills the frame; its pommel leaves when the
// 1993 one did.
constexpr float SWORD_TIP_COLUMN = 100.0f;
constexpr float SWORD_POMMEL_COLUMN = 262.0f;
constexpr float DUST_END_COLUMN = 360.0f;

// How far along the path (0 at the water, 1 past the viewer) the strip's column is at seconds; below 0 it has not come
// out yet.
float PathShare(float column, float seconds)
{
    return ((seconds - SCROLL_START) * COLUMNS_A_SECOND - column) / PATH_COLUMNS;
}

// The second the strip's column comes out of the water.
float EmergeTime(float column)
{
    return SCROLL_START + column / COLUMNS_A_SECOND;
}

const float IGNITION_TIME = EmergeTime(IGNITION_COLUMN);
const float BREACH_TIME = EmergeTime(SWORD_TIP_COLUMN);
const float POMMEL_OUT_TIME = EmergeTime(SWORD_POMMEL_COLUMN);
// The sword's parts along it (0 its point, 1 its pommel's end), as tools/closing_art.py shapes its solid.
constexpr float GUARD_ALONG = 0.705f;
constexpr float GRIP_ALONG = 0.775f;
constexpr float POMMEL_ALONG = 0.94f;
constexpr float BLADE_HALF_WIDTH = 0.055f;  // the blade's half width, in the sword's lengths

// The sword's half width at along, in its lengths: the blade narrowing to its point, the wide guard, the grip, the
// pommel.
float SwordHalfWidth(float along)
{
    if (along < GUARD_ALONG)
        return BLADE_HALF_WIDTH * std::min(along / 0.12f, 1.0f);
    if (along < GRIP_ALONG)
        return 0.2f;
    if (along < POMMEL_ALONG)
        return 0.035f;
    return 0.05f;
}

// The second the sword's part at along comes out of the water.
float AlongOutTime(float along)
{
    return EmergeTime(SWORD_TIP_COLUMN + along * (SWORD_POMMEL_COLUMN - SWORD_TIP_COLUMN));
}

const float GUARD_OUT_TIME = AlongOutTime(GUARD_ALONG + 0.03f);

// The water starts to stir this long before the fire breaks out.
constexpr float STIR_SECONDS = 2.2f;

// --- The scene's layout

// The camera looks down on the water as in 1993, a little flatter, so a band of stormy sky shows above the horizon
// (the user's wish: the sky, not haze, in the distance).
const Vector3 EYE{0.0f, 5.8f, 11.5f};
const Vector3 LOOK_AT{0.9f, 1.8f, -4.0f};
const Vector3 BREACH{-1.4f, 0.0f, -4.5f};  // where the fire and the sword break the surface
const Vector3 PATH_END{-3.7f, 6.4f, 6.6f};  // just past the screen's top left corner, close to the eye
constexpr float FIELD_OF_VIEW = 0.86f;      // vertical, radians
constexpr float NEAR_DISTANCE = 0.2f;
constexpr float FAR_DISTANCE = 130.0f;

// The moon, low beyond the breach, so its path of light on the water runs behind the sword.
Vector3 MoonDirection()
{
    Vector3 level = xodk::math::Normalize(Vector3{BREACH.x - EYE.x, 0.0f, BREACH.z - EYE.z});
    constexpr float ELEVATION = 0.2f;
    return level * std::cos(ELEVATION) + Vector3{0.0f, std::sin(ELEVATION), 0.0f};
}

const Vector3 MOON_DIRECTION = MoonDirection();
const Vector3 MOON_COLOUR{0.75f, 0.82f, 1.0f};

// The fire's light: where it is and how strong (0 dark, 1 the fireball at its brightest).
struct FireLight {
    Vector3 position;
    float strength;
};

Vector3 PathPoint(float share)
{
    return BREACH + (PATH_END - BREACH) * share;
}

// The camera sways a little and drifts slowly in.
Vector3 EyeAt(float seconds)
{
    float sway = std::sin(seconds * 0.21f);
    return EYE + Vector3{0.5f * sway, 0.12f * std::sin(seconds * 0.33f), -0.04f * seconds};
}

Matrix4 ViewAt(float seconds)
{
    return xodk::math::MakeLookAt(EyeAt(seconds), LOOK_AT, Vector3{0.0f, 1.0f, 0.0f});
}

Matrix4 Projection()
{
    float top = NEAR_DISTANCE * std::tan(FIELD_OF_VIEW / 2.0f);
    float right = top * SCREEN_WIDTH / SCREEN_HEIGHT;
    return xodk::math::MakeFrustum(-right, right, -top, top, NEAR_DISTANCE, FAR_DISTANCE);
}

void LoadProjection()
{
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(Projection().Data());
    glMatrixMode(GL_MODELVIEW);
}

// The camera's right and up directions in the world, from its view matrix's rows.
void CameraAxes(const Matrix4 &view, Vector3 &right, Vector3 &up)
{
    right = Vector3{view.columns[0].x, view.columns[1].x, view.columns[2].x};
    up = Vector3{view.columns[0].y, view.columns[1].y, view.columns[2].y};
}

// --- The sky: a night sky lit by the moon behind the clouds, mist along the horizon

constexpr float SKY_DISTANCE = 60.0f;  // the sky box's half size round its viewer, inside the far plane at its corners
const Vector3 MIST_COLOUR{0.12f, 0.145f, 0.19f};

GLuint skyCube = 0;
GLuint moonTexture = 0;
GLuint haloTexture = 0;

// The sky's colour in direction (unit length, y up). Below the horizon the far water: the sky mirrored, darker.
Vector3 SkyColour(Vector3 direction)
{
    float height = direction.y;
    bool below = height < 0.0f;
    if (below)
        height = -height;
    Vector3 zenith{0.012f, 0.02f, 0.055f};
    Vector3 colour = zenith + (MIST_COLOUR - zenith) * std::pow(1.0f - height, 4.0f);
    float toMoon = std::max(xodk::math::Dot(Vector3{direction.x, height, direction.z}, MOON_DIRECTION), 0.0f);
    float glow = 0.45f * std::pow(toMoon, 60.0f) + 0.16f * std::pow(toMoon, 8.0f);
    colour += MOON_COLOUR * glow;
    // A few stars, seen through the gaps in the clouds (the cloud layers).
    if (!below && height > 0.25f) {
        auto cellX = static_cast<int32_t>(std::floor(direction.x * 160.0f));
        auto cellY = static_cast<int32_t>(std::floor(direction.y * 160.0f));
        auto cellZ = static_cast<int32_t>(std::floor(direction.z * 160.0f));
        uint32_t seed = static_cast<uint32_t>(cellX) * 73856093U ^ static_cast<uint32_t>(cellY) * 19349663U ^ static_cast<uint32_t>(cellZ) * 83492791U;
        float star = render::ScatterRandom(seed);
        if (star > 0.995f)
            colour += Vector3{0.3f, 0.33f, 0.38f} * ((star - 0.995f) / 0.005f);
    }
    // A thin mist right along the horizon.
    colour = colour + (MIST_COLOUR * 1.15f - colour) * std::exp(-height * height * 1600.0f);
    if (below)
        colour = MIST_COLOUR + (colour * 0.55f - MIST_COLOUR) * (1.0f - std::exp(-height * height * 1600.0f));
    return colour;
}

// The moon's face: a pale disc with darker seas, its alpha its outline.
GLuint MakeMoonTexture(int size)
{
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 4));
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            float radius = std::sqrt(u * u + v * v);
            float seas = render::TiledNoise(x, y, size, 19);
            float shade = 0.82f + 0.25f * SmoothStep(0.45f, 0.7f, seas) - 0.18f * radius * radius;
            uint8_t *texel = &texels[static_cast<size_t>((y * size + x) * 4)];
            texel[0] = ToByte(shade * 1.0f);
            texel[1] = ToByte(shade * 0.98f);
            texel[2] = ToByte(shade * 0.92f);
            texel[3] = ToByte(1.0f - SmoothStep(0.88f, 0.98f, radius));
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// The sky box round centre, as any camera there sees it (the mirrored one too); no depth writes.
void DrawSky(Vector3 centre)
{
    static constexpr float CORNERS[6][4][3] = {
        {{1, -1, -1}, {1, -1, 1}, {1, 1, 1}, {1, 1, -1}},     {{-1, -1, 1}, {-1, -1, -1}, {-1, 1, -1}, {-1, 1, 1}},
        {{-1, 1, -1}, {1, 1, -1}, {1, 1, 1}, {-1, 1, 1}},     {{-1, -1, 1}, {1, -1, 1}, {1, -1, -1}, {-1, -1, -1}},
        {{1, -1, 1}, {-1, -1, 1}, {-1, 1, 1}, {1, 1, 1}},     {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}},
    };
    glDepthMask(GL_FALSE);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyCube);
    glEnable(GL_TEXTURE_CUBE_MAP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glBegin(GL_QUADS);
    for (const auto &face : CORNERS) {
        for (const auto &corner : face) {
            glTexCoord3f(corner[0], corner[1], corner[2]);
            glVertex3f(centre.x + corner[0] * SKY_DISTANCE, centre.y + corner[1] * SKY_DISTANCE, centre.z + corner[2] * SKY_DISTANCE);
        }
    }
    glEnd();
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_CUBE_MAP);
    glDepthMask(GL_TRUE);
}

// A quad of texture facing the camera of view at position, half size across, colour times.
void DrawFacingQuad(const Matrix4 &view, Vector3 position, float half, GLuint texture, Vector3 colour, float alpha)
{
    Vector3 right;
    Vector3 up;
    CameraAxes(view, right, up);
    glBindTexture(GL_TEXTURE_2D, texture);
    glColor4f(colour.x, colour.y, colour.z, alpha);
    glBegin(GL_QUADS);
    const float corners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    for (const auto &corner : corners) {
        Vector3 at = position + right * (corner[0] * half) + up * (corner[1] * half);
        glTexCoord2f(0.5f + 0.5f * corner[0], 0.5f + 0.5f * corner[1]);
        glVertex3f(at.x, at.y, at.z);
    }
    glEnd();
}

// The moon and its halo, seen from centre through view.
void DrawMoon(const Matrix4 &view, Vector3 centre)
{
    Vector3 position = centre + MOON_DIRECTION * (SKY_DISTANCE * 0.9f);
    glDepthMask(GL_FALSE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawFacingQuad(view, position, SKY_DISTANCE * 0.2f, haloTexture, MOON_COLOUR, 0.22f);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawFacingQuad(view, position, SKY_DISTANCE * 0.032f, moonTexture, Vector3{1.0f, 1.0f, 1.0f}, 1.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
}

// --- The clouds: a stormy night sky, two layers of rolling cloud drifting their own ways at their own heights, dark
// storm masses with their thin edges silvered by the moon behind them, flickering now and then with lightning inside

constexpr int CLOUD_TEXELS = 256;      // the cloud textures' side
constexpr int CLOUD_GRID = 16;         // a layer's cells across
constexpr float CLOUD_REACH = 110.0f;  // how far a layer reaches round the eye, inside the far plane

// A cloud layer: its height over the water, how many world units its texture repeats in, and its drift (units a
// second along x and z).
struct CloudLayer {
    float height;
    float repeat;
    float driftX;
    float driftZ;
    float density;  // its opacity at most
};

constexpr std::array<CloudLayer, 2> CLOUD_LAYERS = {{
    {17.0f, 70.0f, 2.4f, 1.0f, 1.0f},
    {12.5f, 34.0f, -1.6f, 2.2f, 0.9f},
}};

// A layer's vertex: where, its colour (the moon's light on it and the lightning's) and its texture coordinates.
struct CloudVertex {
    float position[3];
    float colour[4];
    float texture[2];
};

std::array<GLuint, 2> cloudTextures = {0, 0};
std::array<std::vector<uint8_t>, 2> cloudTexels;
std::array<std::vector<CloudVertex>, 2> cloudVertices;
std::vector<uint16_t> cloudIndices;

// A cloud texture (luminance and alpha, repeating): billowing masses (alpha their density) whose thin edges are light
// and whose thick cores are dark, as clouds lit from behind are; seed gives other clouds, fine their finest grain.
std::vector<uint8_t> MakeCloudTexels(int size, int seed, float fine)
{
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 2));
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float masses = render::TiledNoise(x, y, size, seed);
            float billows = render::TiledNoise(x * 2 % size, y * 2 % size, size, seed + 1);
            float grain = render::TiledNoise(x * 4 % size, y * 4 % size, size, seed + 2);
            float density = 0.55f * masses + 0.3f * billows + fine * grain;
            float alpha = SmoothStep(0.38f, 0.64f, density);
            float light = 0.25f + 0.75f * (1.0f - SmoothStep(0.5f, 0.8f, density));
            auto texel = static_cast<size_t>(y * size + x) * 2;
            texels[texel] = ToByte(light);
            texels[texel + 1] = ToByte(alpha);
        }
    }
    return texels;
}

// The lightning at seconds: where in the clouds it flashes (on the higher layer) and how bright (0 dark), a flash every
// few seconds somewhere ahead, flickering twice.
struct Lightning {
    Vector3 position;
    float strength;
};

Lightning LightningAt(float seconds)
{
    constexpr float INTERVAL = 3.7f;
    auto flash = static_cast<uint32_t>(std::floor(seconds / INTERVAL));
    float start = (static_cast<float>(flash) + 0.2f + 0.5f * render::ScatterRandom(flash * 7U + 3U)) * INTERVAL;
    float since = seconds - start;
    if (since < 0.0f || since > 0.45f || render::ScatterRandom(flash * 7U + 5U) < 0.25f)
        return Lightning{Vector3{0.0f, 0.0f, 0.0f}, 0.0f};
    float flicker = std::exp(-since * 22.0f) + 0.7f * std::exp(-std::fabs(since - 0.17f) * 30.0f) + 0.35f * std::exp(-std::fabs(since - 0.31f) * 40.0f);
    float angle = 2.0f * PI * render::ScatterRandom(flash * 7U + 1U);
    float distance = 45.0f + 45.0f * render::ScatterRandom(flash * 7U + 2U);
    Vector3 place{BREACH.x + distance * std::cos(angle), CLOUD_LAYERS[0].height, BREACH.z - std::fabs(distance * std::sin(angle))};
    return Lightning{place, std::min(flicker, 1.0f)};
}

// The layers' grids (the same cells for both), once.
void BuildCloudGrid()
{
    cloudIndices.clear();
    for (int row = 0; row < CLOUD_GRID; row++) {
        for (int column = 0; column < CLOUD_GRID; column++) {
            auto first = static_cast<uint16_t>(row * (CLOUD_GRID + 1) + column);
            auto below = static_cast<uint16_t>(first + CLOUD_GRID + 1);
            for (uint16_t index : {first, static_cast<uint16_t>(first + 1), static_cast<uint16_t>(below + 1), below})
                cloudIndices.push_back(index);
        }
    }
    for (std::vector<CloudVertex> &vertices : cloudVertices)
        vertices.assign(static_cast<size_t>((CLOUD_GRID + 1) * (CLOUD_GRID + 1)), CloudVertex{});
}

// The layers as eye sees them at seconds: round the eye, drifting, lit by the moon behind them (brightest towards it)
// and by the lightning, fading into the mist towards the horizon.
void BuildClouds(float seconds, Vector3 eye)
{
    Lightning lightning = LightningAt(seconds);
    const Vector3 storm{0.035f, 0.045f, 0.07f};
    for (size_t layer = 0; layer < CLOUD_LAYERS.size(); layer++) {
        const CloudLayer &look = CLOUD_LAYERS[layer];
        // The layers churn: each drifts its own way, and its texture turns slowly.
        float turn = 0.012f * seconds * (layer == 0 ? 1.0f : -1.3f);
        float turnCosine = std::cos(turn);
        float turnSine = std::sin(turn);
        for (int row = 0; row <= CLOUD_GRID; row++) {
            for (int column = 0; column <= CLOUD_GRID; column++) {
                float across = (static_cast<float>(column) / CLOUD_GRID * 2.0f - 1.0f) * CLOUD_REACH;
                float along = (static_cast<float>(row) / CLOUD_GRID * 2.0f - 1.0f) * CLOUD_REACH;
                // A dome: the layer curves down towards the eye's height at its rim, so it runs on to the horizon
                // inside the far plane.
                float reach = std::min(std::sqrt(across * across + along * along) / CLOUD_REACH, 1.0f);
                Vector3 place{eye.x + across, look.height - (look.height - eye.y) * 0.92f * reach * reach, eye.z + along};
                CloudVertex &vertex = cloudVertices[layer][static_cast<size_t>(row * (CLOUD_GRID + 1) + column)];
                vertex.position[0] = place.x;
                vertex.position[1] = place.y;
                vertex.position[2] = place.z;
                float u = (place.x - look.driftX * seconds) / look.repeat;
                float v = (place.z - look.driftZ * seconds) / look.repeat;
                vertex.texture[0] = u * turnCosine - v * turnSine;
                vertex.texture[1] = u * turnSine + v * turnCosine;
                Vector3 toward = place - eye;
                float distance = xodk::math::Length(toward);
                float toMoon = std::max(xodk::math::Dot(toward / distance, MOON_DIRECTION), 0.0f);
                Vector3 colour = storm + MOON_COLOUR * (0.12f + 0.75f * std::pow(toMoon, 10.0f));
                if (lightning.strength > 0.0f) {
                    Vector3 fromFlash = place - lightning.position;
                    float reach = std::exp(-xodk::math::Dot(fromFlash, fromFlash) / 900.0f);
                    colour += Vector3{0.75f, 0.8f, 1.0f} * (1.4f * lightning.strength * reach);
                }
                vertex.colour[0] = std::min(colour.x, 1.0f);
                vertex.colour[1] = std::min(colour.y, 1.0f);
                vertex.colour[2] = std::min(colour.z, 1.0f);
                // Thinning out into the mist far off.
                vertex.colour[3] = look.density * (1.0f - SmoothStep(0.85f, 1.0f, reach));
            }
        }
    }
}

// The layers as built, the higher first, blended over the sky; no depth writes.
void DrawClouds()
{
    glDepthMask(GL_FALSE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    for (size_t layer = 0; layer < CLOUD_LAYERS.size(); layer++) {
        const CloudVertex *first = cloudVertices[layer].data();
        glBindTexture(GL_TEXTURE_2D, cloudTextures[layer]);
        glVertexPointer(3, GL_FLOAT, sizeof(CloudVertex), first->position);
        glColorPointer(4, GL_FLOAT, sizeof(CloudVertex), first->colour);
        glTexCoordPointer(2, GL_FLOAT, sizeof(CloudVertex), first->texture);
        glDrawRangeElements(GL_QUADS, 0, static_cast<GLuint>(cloudVertices[layer].size() - 1), static_cast<GLsizei>(cloudIndices.size()),
                            GL_UNSIGNED_SHORT, cloudIndices.data());
    }
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
}

// --- The water's motion: a low swell, and rings from the breach and from every drop that falls back

// A ring train sent out from the breach: when, and how strong.
struct Pulse {
    float time;
    float strength;
};

// A drop falling back into the water, or the end of the sword's guard leaving it: where, when, how strong its rings
// are, and how large (1 a drop's: their waves, speed and life all that many times a drop's).
struct DropRing {
    float x;
    float z;
    float time;
    float strength;
    float scale = 1.0f;
};

std::vector<Pulse> pulses;
std::vector<DropRing> dropRings;  // in order of time
std::vector<DropRing> wideRings;  // the guard's ends

constexpr float RING_SPEED = 2.0f;
constexpr float PULSE_DECAY = 3.4f;  // seconds for a ring train to fall to 1/e
constexpr float DROP_RING_LIFE = 1.3f;
constexpr float DROP_RING_SPEED = 1.3f;
constexpr size_t MAX_PULSES = 64;  // the most ring trains under way at once

void BuildPulses()
{
    pulses.clear();
    pulses.push_back(Pulse{IGNITION_TIME, 0.32f});
    pulses.push_back(Pulse{IGNITION_TIME + 0.25f, 0.16f});
    pulses.push_back(Pulse{BREACH_TIME, 0.26f});
    // The sword sliding out keeps stirring the water round it, as hard as it is wide where it crosses the surface.
    for (float time = BREACH_TIME + 0.25f; time < POMMEL_OUT_TIME; time += 0.25f) {
        float wobble = render::ScatterRandom(static_cast<uint32_t>(time * 1000.0f));
        float along = ((time - SCROLL_START) * COLUMNS_A_SECOND - SWORD_TIP_COLUMN) / (SWORD_POMMEL_COLUMN - SWORD_TIP_COLUMN);
        pulses.push_back(Pulse{time, (0.03f + 0.9f * SwordHalfWidth(along)) * (0.7f + 0.6f * wobble)});
    }
    // The wide guard breaking the surface heaves the water up.
    pulses.push_back(Pulse{GUARD_OUT_TIME, 0.34f});
    pulses.push_back(Pulse{GUARD_OUT_TIME + 0.22f, 0.16f});
    std::sort(pulses.begin(), pulses.end(), [](const Pulse &a, const Pulse &b) {
        return a.time < b.time;
    });
    // The water closing behind the pommel.
    pulses.push_back(Pulse{POMMEL_OUT_TIME + 0.05f, 0.18f});
}

// A ring train as it is at a moment: how far its front has run, how strong it is, how long its train is, and its
// waves' number (radians a unit).
struct PulseNow {
    float front;
    float strength;
    float trainLength;
    float waveNumber;
};

// The ring trains under way at seconds into active, strong enough to show; returns how many.
size_t ActivePulses(float seconds, std::span<PulseNow> active)
{
    size_t count = 0;
    for (const Pulse &pulse : pulses) {
        float age = seconds - pulse.time;
        if (age <= 0.0f || count == active.size())
            break;
        float strength = pulse.strength * std::exp(-age / PULSE_DECAY);
        if (strength < 0.002f)
            continue;
        // Longer waves outrun shorter ones: the rings widen as they spread.
        float wavelength = 0.7f + 0.4f * age;
        active[count++] = PulseNow{RING_SPEED * age, strength, 0.7f + 0.45f * age, 2.0f * PI / wavelength};
    }
    return count;
}

// The breach's own shapes at a distance from it, which do not change: how its rings fall off, and the bulge over the
// fire and the dip round the blade.
struct RingShape {
    float falloff;
    float bulge;
    float dip;
};

RingShape RingShapeAt(float distance)
{
    return RingShape{1.0f / std::sqrt(1.0f + 0.35f * distance), std::exp(-distance * distance / 1.8f), std::exp(-distance * distance / 0.25f)};
}

// How much the water bulges over the fire before the breach, and dips round the blade passing through, at seconds.
struct BreachStir {
    float bulge;
    float dip;
};

BreachStir BreachStirAt(float seconds)
{
    float stir = SmoothStep(IGNITION_TIME - STIR_SECONDS, IGNITION_TIME, seconds) * (1.0f - SmoothStep(IGNITION_TIME, IGNITION_TIME + 0.3f, seconds));
    float passing = SmoothStep(BREACH_TIME, BREACH_TIME + 0.3f, seconds) * (1.0f - SmoothStep(POMMEL_OUT_TIME, POMMEL_OUT_TIME + 0.4f, seconds));
    return BreachStir{0.38f * stir, 0.07f * passing};
}

// The height of the breach's rings at distance from it, shaped by shape, with the trains active and the stir as they are.
float BreachRings(float distance, const RingShape &shape, std::span<const PulseNow> active, const BreachStir &stir)
{
    float height = 0.0f;
    for (const PulseNow &pulse : active) {
        float behind = pulse.front - distance;
        if (behind < -0.4f || behind > 5.0f * pulse.trainLength)
            continue;
        float envelope = behind < 0.0f ? std::exp(-(behind * behind) / 0.05f) : std::exp(-behind / pulse.trainLength);
        height += pulse.strength * envelope * FastSine(pulse.waveNumber * behind);
    }
    // Before the breach the water bulges and boils over the fire; the blade passing through holds a dip round it.
    return height * shape.falloff + stir.bulge * shape.bulge - stir.dip * shape.dip;
}

// How hard the water boils round the breach at seconds (0 still): rising before the fire, settling after it.
float Boiling(float seconds)
{
    float rise = SmoothStep(IGNITION_TIME - STIR_SECONDS, IGNITION_TIME, seconds);
    float fall = 1.0f - SmoothStep(IGNITION_TIME + 0.2f, BREACH_TIME + 1.5f, seconds);
    float passing = 0.35f * SmoothStep(BREACH_TIME, BREACH_TIME + 0.5f, seconds) * (1.0f - SmoothStep(POMMEL_OUT_TIME, POMMEL_OUT_TIME + 0.6f, seconds));
    return std::max(rise * fall, passing);
}

// The long low swell at x, z: its height, and its slopes along x and z.
struct Swell {
    float height;
    float slopeX;
    float slopeZ;
};

// The swell's waves: their direction, wavelength, height and speed.
struct SwellWave {
    float directionX;
    float directionZ;
    float wavelength;
    float amplitude;
    float speed;
};

constexpr int SWELL_WAVES = 3;
constexpr SwellWave WAVES[SWELL_WAVES] = {
    {0.8f, 0.6f, 11.0f, 0.03f, 1.1f},
    {-0.45f, 0.89f, 6.5f, 0.018f, 0.85f},
    {0.97f, -0.24f, 3.1f, 0.006f, 0.6f},
};

Swell SwellAt(float x, float z, float seconds)
{
    Swell swell{0.0f, 0.0f, 0.0f};
    for (const SwellWave &wave : WAVES) {
        float number = 2.0f * PI / wave.wavelength;
        float phase = number * (wave.directionX * x + wave.directionZ * z - wave.speed * seconds);
        swell.height += wave.amplitude * FastSine(phase);
        float slope = wave.amplitude * number * FastCosine(phase);
        swell.slopeX += slope * wave.directionX;
        swell.slopeZ += slope * wave.directionZ;
    }
    return swell;
}

// The water's height at a point (the orbs ride it), with the ring trains active at seconds.
float WaterHeight(float x, float z, float seconds, std::span<const PulseNow> active)
{
    float distance = std::hypot(x - BREACH.x, z - BREACH.z);
    return SwellAt(x, z, seconds).height + BreachRings(distance, RingShapeAt(distance), active, BreachStirAt(seconds));
}

// --- The water's surface: a disc of rings round the breach, fine near it and wider further out

constexpr int WATER_SECTORS = 72;
constexpr float WATER_RADIUS = 95.0f;
constexpr float FINE_RING_STEP = 0.16f;
constexpr float FINE_RADIUS = 7.0f;
constexpr float CHOP_SIZE = 4.5f;         // world units a repeat of the wind's ripples
constexpr float REFLECTION_CHOP = 0.011f; // how far (in the reflection's 0 to 1) the wind's ripples push it
constexpr int FOAM_RINGS_RADIUS = 6;      // the foam is drawn only on the rings this close to the breach

struct WaterVertex {
    float position[3];
    float colour[4];      // the water's own colour, halved (the combiners double it); alpha its Fresnel share
    uint8_t foam[4];      // the foam's light and, in alpha, how much there is
    float chop[2];        // where the wind's ripples are read
    float screen[2];      // where the mirror image is read, 0 to 1 from the bottom left, bent by the slopes
};

// What a vertex of the water keeps from frame to frame: its place in each swell wave (the sine and cosine of the wave's
// phase there at 0 s), and where it reads the wind's ripples before they drift.
struct WaterPlace {
    float swellSine[SWELL_WAVES];
    float swellCosine[SWELL_WAVES];
    float chop[2];
};

std::vector<WaterVertex> waterVertices;
std::vector<WaterPlace> waterPlaces;  // beside waterVertices
// The vertices go to the GPU in a buffer object, each frame's in the other (the GPU may still be drawing the last), one
// copy of the whole: drawn from client memory, the GL's copy of each attribute of each vertex cost a 1.6 some 10 ms a
// frame (2026-12-06).
std::array<GLuint, 2> waterBuffers = {0, 0};
size_t waterBufferTurn = 0;
size_t waterFrame = 0;  // BuildWater's calls, so the outer rings take turns
std::vector<uint16_t> waterIndices;
std::vector<float> waterRings;      // the rings' radii
std::vector<RingShape> ringShapes;  // the breach's shapes at each
std::vector<float> ringHeights;     // this frame's height of the breach's rings at each
std::vector<float> ringSlopes;      // and their slope outwards
std::vector<float> sectorCosines;
std::vector<float> sectorSines;
size_t foamIndexCount = 0;      // the indices of the rings the foam covers, from the first
GLuint chopTexture = 0;         // the wind's ripples as offsets (DSDT)
GLuint foamTexture = 0;
GLuint caustTexture = 0;

void BuildWaterMesh()
{
    waterRings.clear();
    for (float radius = 0.0f; radius < WATER_RADIUS; radius += radius < FINE_RADIUS ? FINE_RING_STEP : radius * 0.065f)
        waterRings.push_back(radius);
    waterRings.push_back(WATER_RADIUS);
    sectorCosines.clear();
    sectorSines.clear();
    for (int sector = 0; sector <= WATER_SECTORS; sector++) {
        float angle = 2.0f * PI * static_cast<float>(sector) / WATER_SECTORS;
        sectorCosines.push_back(std::cos(angle));
        sectorSines.push_back(std::sin(angle));
    }
    waterIndices.clear();
    foamIndexCount = 0;
    for (size_t ring = 0; ring + 1 < waterRings.size(); ring++) {
        for (int sector = 0; sector < WATER_SECTORS; sector++) {
            auto inner = static_cast<uint16_t>(ring * (WATER_SECTORS + 1) + static_cast<size_t>(sector));
            auto outer = static_cast<uint16_t>(inner + WATER_SECTORS + 1);
            for (uint16_t index : {inner, static_cast<uint16_t>(outer + 1), outer, inner, static_cast<uint16_t>(inner + 1), static_cast<uint16_t>(outer + 1)})
                waterIndices.push_back(index);
        }
        if (waterRings[ring + 1] <= static_cast<float>(FOAM_RINGS_RADIUS))
            foamIndexCount = waterIndices.size();
    }
    waterVertices.assign(waterRings.size() * (WATER_SECTORS + 1), WaterVertex{});
    waterPlaces.assign(waterVertices.size(), WaterPlace{});
    for (size_t ring = 0; ring < waterRings.size(); ring++) {
        for (int sector = 0; sector <= WATER_SECTORS; sector++) {
            size_t index = ring * (WATER_SECTORS + 1) + static_cast<size_t>(sector);
            float x = BREACH.x + waterRings[ring] * sectorCosines[static_cast<size_t>(sector)];
            float z = BREACH.z + waterRings[ring] * sectorSines[static_cast<size_t>(sector)];
            waterVertices[index].position[0] = x;
            waterVertices[index].position[2] = z;
            WaterPlace &place = waterPlaces[index];
            for (int wave = 0; wave < SWELL_WAVES; wave++) {
                float phase = 2.0f * PI / WAVES[wave].wavelength * (WAVES[wave].directionX * x + WAVES[wave].directionZ * z);
                place.swellSine[wave] = std::sin(phase);
                place.swellCosine[wave] = std::cos(phase);
            }
            place.chop[0] = x / CHOP_SIZE;
            place.chop[1] = z / CHOP_SIZE;
        }
    }
    ringShapes.clear();
    for (float radius : waterRings)
        ringShapes.push_back(RingShapeAt(radius));
    ringHeights.assign(waterRings.size(), 0.0f);
    ringSlopes.assign(waterRings.size(), 0.0f);
    glGenBuffers(2, waterBuffers.data());
    for (GLuint buffer : waterBuffers) {
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(waterVertices.size() * sizeof(WaterVertex)), nullptr, GL_STREAM_DRAW);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    waterBufferTurn = 0;
}

// The wind's fine ripples: tiling noise of several sizes, as slopes for the offset reads.
std::vector<int8_t> MakeChopTexels(int size)
{
    std::vector<float> heights(static_cast<size_t>(size * size));
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            // Two layers of ripples in one: the second, of its own, twice as fine (it once moved apart, in a second read).
            float coarse = render::TiledNoise(x, y, size, 31);
            float fine = render::TiledNoise(x * 4 % size, y * 4 % size, size, 47);
            float second = render::TiledNoise(x * 2 % size, y * 2 % size, size, 53) + 0.35f * render::TiledNoise(x * 8 % size, y * 8 % size, size, 59);
            heights[static_cast<size_t>(y * size + x)] = 0.7f * (coarse + 0.35f * fine) + 0.35f * second;
        }
    }
    auto heightAt = [&heights, size](int x, int y) {
        return heights[static_cast<size_t>(((y + size) % size) * size + (x + size) % size)];
    };
    std::vector<int8_t> offsets(static_cast<size_t>(size * size * 2));
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float slopeX = (heightAt(x + 1, y) - heightAt(x - 1, y)) * 0.5f * static_cast<float>(size) * 0.25f;
            float slopeY = (heightAt(x, y + 1) - heightAt(x, y - 1)) * 0.5f * static_cast<float>(size) * 0.25f;
            auto texel = static_cast<size_t>(y * size + x);
            offsets[texel * 2 + 0] = static_cast<int8_t>(std::clamp(slopeX, -1.0f, 1.0f) * 127.0f);
            offsets[texel * 2 + 1] = static_cast<int8_t>(std::clamp(slopeY, -1.0f, 1.0f) * 127.0f);
        }
    }
    return offsets;
}

GLuint UploadChopTexture(int size, const std::vector<int8_t> &offsets)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DSDT8_NV, size, size, 0, GL_DSDT_NV, GL_BYTE, offsets.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// A luminance and alpha texture of size x size, repeating, mipmapped.
GLuint UploadRepeatingLuminanceAlpha(int size, const std::vector<uint8_t> &texels)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8_ALPHA8, size, size, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// Foam: clusters of bubbles and lacy streaks, white, its alpha its density.
std::vector<uint8_t> MakeFoamTexels(int size)
{
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 2));
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float clumps = render::TiledNoise(x, y, size, 61);
            float bubbles = render::TiledNoise(x * 4 % size, y * 4 % size, size, 67);
            float lace = 1.0f - std::fabs(render::TiledNoise(x * 2 % size, y * 2 % size, size, 73) * 2.0f - 1.0f);
            float density = SmoothStep(0.35f, 0.75f, clumps) * (0.4f + 0.6f * SmoothStep(0.4f, 0.7f, bubbles)) + 0.5f * std::pow(lace, 6.0f);
            auto texel = static_cast<size_t>(y * size + x) * 2;
            texels[texel] = 255;
            texels[texel + 1] = ToByte(density);
        }
    }
    return texels;
}

// Caustics: the bright net that light bent by a rippling surface draws, the edges between cells of a tiling grid of
// scattered points.
std::vector<uint8_t> MakeCausticTexels(int size)
{
    constexpr int CELLS = 8;
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 2));
    float cell = static_cast<float>(size) / CELLS;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float nearest = 1e9f;
            float second = 1e9f;
            int column = static_cast<int>(static_cast<float>(x) / cell);
            int row = static_cast<int>(static_cast<float>(y) / cell);
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    int cellX = column + dx;
                    int cellY = row + dy;
                    auto seed = static_cast<uint32_t>(((cellX + CELLS) % CELLS) * 131 + ((cellY + CELLS) % CELLS) * 7919);
                    float pointX = (static_cast<float>(cellX) + 0.15f + 0.7f * render::ScatterRandom(seed)) * cell;
                    float pointY = (static_cast<float>(cellY) + 0.15f + 0.7f * render::ScatterRandom(seed + 77)) * cell;
                    float distance = std::hypot(static_cast<float>(x) + 0.5f - pointX, static_cast<float>(y) + 0.5f - pointY);
                    if (distance < nearest) {
                        second = nearest;
                        nearest = distance;
                    } else if (distance < second) {
                        second = distance;
                    }
                }
            }
            float edge = 1.0f - std::clamp((second - nearest) / (cell * 0.35f), 0.0f, 1.0f);
            auto texel = static_cast<size_t>(y * size + x) * 2;
            texels[texel] = ToByte(std::pow(edge, 3.0f));
            texels[texel + 1] = 255;
        }
    }
    return texels;
}

// The drop rings near enough in time to show, newest first, at most MAX_DROP_RINGS.
constexpr int MAX_DROP_RINGS = 14;

int GatherDropRings(float seconds, std::array<DropRing, MAX_DROP_RINGS> &active)
{
    int count = 0;
    for (const DropRing &ring : wideRings) {
        float age = seconds - ring.time;
        if (age > 0.0f && age < DROP_RING_LIFE * ring.scale)
            active[static_cast<size_t>(count++)] = ring;
    }
    auto end = std::upper_bound(dropRings.begin(), dropRings.end(), seconds, [](float time, const DropRing &ring) {
        return time < ring.time;
    });
    for (auto ring = end; ring != dropRings.begin() && count < MAX_DROP_RINGS;) {
        --ring;
        if (seconds - ring->time > DROP_RING_LIFE)
            break;
        active[static_cast<size_t>(count++)] = *ring;
    }
    return count;
}

// How far from a drop's centre its rings reach at most.
float DropRingReach(const DropRing &ring)
{
    return (DROP_RING_SPEED * DROP_RING_LIFE + 0.15f) * ring.scale * ring.scale;
}

// Adds a drop ring's height and slopes to the vertex at x, z.
void AddDropRing(const DropRing &ring, float seconds, float x, float z, float &height, float &slopeX, float &slopeZ)
{
    float age = seconds - ring.time;
    float dx = x - ring.x;
    float dz = z - ring.z;
    float front = DROP_RING_SPEED * ring.scale * age;
    float reach = front + 0.15f * ring.scale;
    if (std::fabs(dx) > reach || std::fabs(dz) > reach)
        return;
    float distance = std::sqrt(dx * dx + dz * dz) + 1e-4f;
    float behind = front - distance;
    float train = 0.9f * ring.scale;
    if (behind < -0.15f * ring.scale || behind > train)
        return;
    float envelope = behind < 0.0f ? 1.0f + behind / (0.15f * ring.scale) : 1.0f - behind / train;
    float strength = ring.strength * envelope * (1.0f - age / (DROP_RING_LIFE * ring.scale)) / (1.0f + 2.0f * distance / ring.scale);
    float NUMBER = 2.0f * PI / (0.3f * ring.scale);
    height += strength * FastSine(NUMBER * behind);
    float slope = -strength * NUMBER * FastCosine(NUMBER * behind);
    slopeX += slope * dx / distance;
    slopeZ += slope * dz / distance;
}

// The water's vertices at seconds: heights and slopes from the swell, the breach's rings, its boiling and the drop
// rings; each one's colour (the deep water, the fire's light on it), its Fresnel share of the mirror image, its foam,
// and where it reads the mirror image and the wind's ripples.
void BuildWater(float seconds, const Matrix4 &viewProjection, Vector3 eye, const FireLight &fireLight)
{
    std::array<PulseNow, MAX_PULSES> pulsesNow;
    std::span<const PulseNow> active(pulsesNow.data(), ActivePulses(seconds, pulsesNow));
    BreachStir stir = BreachStirAt(seconds);
    for (size_t ring = 0; ring < waterRings.size(); ring++)
        ringHeights[ring] = BreachRings(waterRings[ring], ringShapes[ring], active, stir);
    for (size_t ring = 0; ring < waterRings.size(); ring++) {
        size_t before = ring == 0 ? 0 : ring - 1;
        size_t after = std::min(ring + 1, waterRings.size() - 1);
        float span = waterRings[after] - waterRings[before];
        ringSlopes[ring] = span > 0.0f ? (ringHeights[after] - ringHeights[before]) / span : 0.0f;
    }
    std::array<DropRing, MAX_DROP_RINGS> drops;
    int dropCount = GatherDropRings(seconds, drops);
    // Each drop's distance from the breach, so a ring of the surface visits only the drops that can reach it.
    std::array<float, MAX_DROP_RINGS> dropDistances;
    std::array<float, MAX_DROP_RINGS> dropReaches;
    // And its bearing from the breach, in sectors, so a ring visits only the sectors it can reach.
    std::array<float, MAX_DROP_RINGS> dropBearings;
    for (int drop = 0; drop < dropCount; drop++) {
        const DropRing &ring = drops[static_cast<size_t>(drop)];
        dropDistances[static_cast<size_t>(drop)] = std::hypot(ring.x - BREACH.x, ring.z - BREACH.z);
        dropReaches[static_cast<size_t>(drop)] = DropRingReach(ring);
        dropBearings[static_cast<size_t>(drop)] = std::atan2(ring.z - BREACH.z, ring.x - BREACH.x) * (WATER_SECTORS / (2.0f * PI));
    }
    float boiling = Boiling(seconds);
    float splashFoam = std::exp(-std::max(seconds - IGNITION_TIME, 0.0f) / 2.2f) * (seconds > IGNITION_TIME ? 1.0f : 0.0f);
    float guardFoam = std::exp(-std::max(seconds - GUARD_OUT_TIME, 0.0f) / 1.8f) * (seconds > GUARD_OUT_TIME ? 1.0f : 0.0f);
    float chopDrift = seconds * 0.035f;
    const float chopDrifts[2] = {chopDrift, chopDrift * 0.6f};
    // Each swell wave's phase shift at seconds, as a sine and cosine (sin(a - b) = sin a cos b - cos a sin b, the vertex
    // keeping a's), and its steepest slope.
    std::array<float, SWELL_WAVES> shiftSines;
    std::array<float, SWELL_WAVES> shiftCosines;
    std::array<float, SWELL_WAVES> steepest;
    for (size_t wave = 0; wave < SWELL_WAVES; wave++) {
        float number = 2.0f * PI / WAVES[wave].wavelength;
        shiftSines[wave] = std::sin(number * WAVES[wave].speed * seconds);
        shiftCosines[wave] = std::cos(number * WAVES[wave].speed * seconds);
        steepest[wave] = WAVES[wave].amplitude * number;
    }
    const Vector4 &column0 = viewProjection.columns[0];
    const Vector4 &column2 = viewProjection.columns[2];
    const Vector4 &column3 = viewProjection.columns[3];
    waterFrame++;
    for (size_t ring = 0; ring < waterRings.size(); ring++) {
        float distance = waterRings[ring];
        // Beyond the fine rings, every other ring each frame (they move a fraction of a pixel a frame, there): the
        // vertices cost a 1.6 over a microsecond each (2026-12-06).
        if (distance > FINE_RADIUS && (ring + waterFrame) % 2 != 0)
            continue;
        // The drops that reach this ring, and the sectors each reaches: from its first, so many (all of them when it
        // reaches round the whole ring); by the law of cosines, a point at the ring's bearing a from the drop's is in
        // reach where cos a >= (distance^2 + D^2 - reach^2) / (2 distance D).
        std::array<int, MAX_DROP_RINGS> reaching;
        std::array<int, MAX_DROP_RINGS> reachedFirst;
        std::array<int, MAX_DROP_RINGS> reachedCount;
        int reachingCount = 0;
        for (int drop = 0; drop < dropCount; drop++) {
            auto at = static_cast<size_t>(drop);
            float apart = dropDistances[at];
            float reach = dropReaches[at];
            if (std::fabs(apart - distance) >= reach)
                continue;
            auto slot = static_cast<size_t>(reachingCount++);
            reaching[slot] = drop;
            reachedFirst[slot] = 0;
            reachedCount[slot] = WATER_SECTORS;
            if (distance < 1e-3f || apart < 1e-3f)
                continue;
            float cosine = (distance * distance + apart * apart - reach * reach) / (2.0f * distance * apart);
            if (cosine <= -1.0f)
                continue;
            float half = std::acos(std::min(cosine, 1.0f)) * (WATER_SECTORS / (2.0f * PI)) + 1.0f;
            auto first = static_cast<int>(std::floor(dropBearings[at] - half));
            reachedFirst[slot] = first;
            reachedCount[slot] = std::min(static_cast<int>(std::ceil(dropBearings[at] + half)) - first + 1, WATER_SECTORS);
        }
        // Foam: a disc thrown out by the splash, spreading and thinning, and a collar round the blade.
        float foamFront = 0.9f + 3.2f * std::sqrt(std::max(seconds - IGNITION_TIME, 0.0f));
        float foam = splashFoam * SmoothStep(foamFront, foamFront * 0.5f, distance) * 0.55f;
        float guardFront = 1.2f + 3.0f * std::sqrt(std::max(seconds - GUARD_OUT_TIME, 0.0f));
        foam = std::max(foam, guardFoam * SmoothStep(guardFront, guardFront * 0.5f, distance) * 0.5f);
        foam = std::max(foam, boiling * std::exp(-distance * distance / 0.6f));
        // Only the rings near the breach are drawn with foam (foamIndexCount).
        bool foamed = distance <= static_cast<float>(FOAM_RINGS_RADIUS);
        for (int sector = 0; sector <= WATER_SECTORS; sector++) {
            float outwardX = sectorCosines[static_cast<size_t>(sector)];
            float outwardZ = sectorSines[static_cast<size_t>(sector)];
            size_t index = ring * (WATER_SECTORS + 1) + static_cast<size_t>(sector);
            WaterVertex &vertex = waterVertices[index];
            const WaterPlace &place = waterPlaces[index];
            float x = vertex.position[0];
            float z = vertex.position[2];
            float height = ringHeights[ring];
            float slopeX = ringSlopes[ring] * outwardX;
            float slopeZ = ringSlopes[ring] * outwardZ;
            for (size_t wave = 0; wave < SWELL_WAVES; wave++) {
                float sine = place.swellSine[wave] * shiftCosines[wave] - place.swellCosine[wave] * shiftSines[wave];
                float cosine = place.swellCosine[wave] * shiftCosines[wave] + place.swellSine[wave] * shiftSines[wave];
                height += WAVES[wave].amplitude * sine;
                float slope = steepest[wave] * cosine;
                slopeX += slope * WAVES[wave].directionX;
                slopeZ += slope * WAVES[wave].directionZ;
            }
            if (boiling > 0.0f && distance < 2.2f) {
                float angle = 2.0f * PI * static_cast<float>(sector) / WATER_SECTORS;
                float churn = FastSine(3.0f * angle + seconds * 5.0f) * FastSine(distance * 9.0f - seconds * 13.0f) +
                              0.6f * FastSine(5.0f * angle - seconds * 7.0f + 2.0f) * FastSine(distance * 13.0f - seconds * 9.0f);
                float reach = boiling * std::exp(-distance / 0.7f);
                height += 0.06f * reach * churn;
                slopeX += 0.5f * reach * churn * outwardX;
                slopeZ += 0.5f * reach * churn * outwardZ;
            }
            for (size_t reached = 0; reached < static_cast<size_t>(reachingCount); reached++) {
                int past = ((sector - reachedFirst[reached]) % WATER_SECTORS + WATER_SECTORS) % WATER_SECTORS;
                if (reachedCount[reached] >= WATER_SECTORS || past < reachedCount[reached])
                    AddDropRing(drops[static_cast<size_t>(reaching[reached])], seconds, x, z, height, slopeX, slopeZ);
            }
            vertex.position[1] = height;
            Vector3 toEye{eye.x - x, eye.y - height, eye.z - z};
            // The normal is (-slopeX, 1, -slopeZ), near enough unit length for the gentle slopes here.
            float facing = std::clamp((toEye.y - slopeX * toEye.x - slopeZ * toEye.z) / xodk::math::Length(toEye), 0.0f, 1.0f);
            float glance = 1.0f - facing;
            float fresnel = 0.2f + 0.8f * glance * glance * glance;
            // The fire's light: a warm pool on the water beneath it.
            Vector3 toFire = fireLight.position - Vector3{x, height, z};
            float fireDistanceSquared = xodk::math::Dot(toFire, toFire);
            float fireReach = fireLight.strength / (1.0f + 0.2f * fireDistanceSquared);
            vertex.colour[0] = 0.004f + 0.2f * fireReach;
            vertex.colour[1] = 0.01f + 0.08f * fireReach;
            vertex.colour[2] = 0.018f + 0.02f * fireReach;
            vertex.colour[3] = fresnel;
            if (foamed) {
                Vector3 foamLight = MOON_COLOUR * 0.35f + Vector3{1.0f, 0.55f, 0.25f} * (1.6f * fireReach);
                vertex.foam[0] = ToByte(foamLight.x);
                vertex.foam[1] = ToByte(foamLight.y);
                vertex.foam[2] = ToByte(foamLight.z);
                vertex.foam[3] = ToByte(foam);
            }
            vertex.chop[0] = place.chop[0] + chopDrifts[0];
            vertex.chop[1] = place.chop[1] + chopDrifts[1];
            // The mirror image is drawn with the same camera, so a flat surface's reflection is read where the surface
            // is seen (x, 0, z through viewProjection); its slopes push the place aside.
            float clipX = column0.x * x + column2.x * z + column3.x;
            float clipY = column0.y * x + column2.y * z + column3.y;
            float halfOverW = 0.5f / (column0.w * x + column2.w * z + column3.w);
            constexpr float BEND = 0.25f;
            vertex.screen[0] = 0.5f + clipX * halfOverW - slopeX * BEND;
            vertex.screen[1] = 0.5f + clipY * halfOverW + slopeZ * BEND;
        }
    }
}

// The lowest screen row (from the bottom) the sky can show in, seen through viewProjection: a few rows under the
// lowest point on the screen of the water's far rim, below which the water covers everything.
int SkyBottomRow(const Matrix4 &viewProjection)
{
    constexpr float MARGIN_ROWS = 6.0f;
    float lowest = 1.0f;
    size_t rim = (waterRings.size() - 1) * (WATER_SECTORS + 1);
    for (size_t sector = 0; sector <= WATER_SECTORS; sector++) {
        const WaterVertex &vertex = waterVertices[rim + sector];
        Vector4 clip = viewProjection * Vector4{vertex.position[0], 0.0f, vertex.position[2], 1.0f};
        // Only the rim across the screen (and a little beyond, where it runs in from the sides).
        if (clip.w > 0.0f && std::fabs(clip.x) <= 1.3f * clip.w)
            lowest = std::min(lowest, clip.y / clip.w);
    }
    float row = (0.5f + 0.5f * lowest) * SCREEN_HEIGHT - MARGIN_ROWS;
    return std::clamp(static_cast<int>(row), 0, SCREEN_HEIGHT);
}

// A field of WaterVertex as a pointer into the water's buffer object.
const void *WaterField(size_t offset)
{
    return reinterpret_cast<const void *>(offset);
}

// Sends this frame's vertices to the next of the water's buffer objects and leaves it bound, its positions the vertex
// array.
void UseWaterArrays()
{
    glBindBuffer(GL_ARRAY_BUFFER, waterBuffers[waterBufferTurn]);
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(waterVertices.size() * sizeof(WaterVertex)), waterVertices.data());
    waterBufferTurn = 1 - waterBufferTurn;
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(WaterVertex), WaterField(offsetof(WaterVertex, position)));
}

// The texture shader for the water: the wind's ripples bending a read of the mirror image (an offset read of the stage
// before's DSDT texels), as XODK's neon_alley sample reads its puddles. One layer, its texture carrying the ripples of
// two sizes: a second layer of reads cost a 1.6 some 10 ms a frame (2026-12-06).
void BeginWaterTextures(GLuint reflection)
{
    glEnable(GL_TEXTURE_SHADER_NV);
    const GLenum operations[2] = {GL_TEXTURE_2D, GL_OFFSET_TEXTURE_2D_NV};
    const GLuint textures[2] = {chopTexture, reflection};
    const GLfloat offsetMatrix[4] = {REFLECTION_CHOP, 0.0f, 0.0f, REFLECTION_CHOP};
    for (int unit = 0; unit < 2; unit++) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, textures[unit]);
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, operations[unit]);
        if (operations[unit] == GL_OFFSET_TEXTURE_2D_NV) {
            glTexEnvi(GL_TEXTURE_SHADER_NV, GL_PREVIOUS_TEXTURE_INPUT_NV, static_cast<GLint>(GL_TEXTURE0 + unit - 1));
            glTexEnvfv(GL_TEXTURE_SHADER_NV, GL_OFFSET_TEXTURE_MATRIX_NV, offsetMatrix);
        }
    }
    glActiveTexture(GL_TEXTURE0);
}

void EndWaterTextures()
{
    for (int unit = 1; unit >= 0; unit--) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, GL_NONE);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glDisable(GL_TEXTURE_SHADER_NV);
}

// The water's colour in two general combiners: the bent read of the mirror image (halved, as the two reads it replaced
// were averaged and halved), times the vertex's Fresnel share, plus the water's own colour, doubled; the final combiner
// fades it into the mist by the fog factor.
void BeginWaterCombiners()
{
    constexpr GLenum RGB = GL_RGB;
    constexpr GLenum ALPHA = GL_ALPHA;
    constexpr GLenum SAME = GL_UNSIGNED_IDENTITY_NV;
    static const GLfloat HALF[4] = {0.5f, 0.5f, 0.5f, 0.5f};
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, HALF);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, SAME, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER0_NV, ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, SAME, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_C_NV, GL_PRIMARY_COLOR_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER1_NV, ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_FOG, SAME, GL_ALPHA);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_FOG, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

// Mist over the water and on everything far: linear fog in the eye's distance.
void BeginMist()
{
    const GLfloat mist[4] = {MIST_COLOUR.x, MIST_COLOUR.y, MIST_COLOUR.z, 1.0f};
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 30.0f);
    glFogf(GL_FOG_END, 160.0f);
    glFogfv(GL_FOG_COLOR, mist);
}

// The water, reading the mirror image reflection, then its foam added over it near the breach.
void DrawWater(GLuint reflection)
{
    BeginMist();
    BeginWaterTextures(reflection);
    BeginWaterCombiners();
    UseWaterArrays();
    glEnableClientState(GL_COLOR_ARRAY);
    glColorPointer(4, GL_FLOAT, sizeof(WaterVertex), WaterField(offsetof(WaterVertex, colour)));
    const size_t coordinates[2] = {offsetof(WaterVertex, chop), offsetof(WaterVertex, screen)};
    for (int unit = 0; unit < 2; unit++) {
        glClientActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, sizeof(WaterVertex), WaterField(coordinates[unit]));
    }
    glDrawRangeElements(GL_TRIANGLES, 0, static_cast<GLuint>(waterVertices.size() - 1), static_cast<GLsizei>(waterIndices.size()), GL_UNSIGNED_SHORT,
                        waterIndices.data());
    render::CountDraw(static_cast<int>(waterIndices.size() / 3));
    glClientActiveTexture(GL_TEXTURE1);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glClientActiveTexture(GL_TEXTURE0);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    EndWaterTextures();
    glDisable(GL_FOG);
    // The foam, on the same vertices, its coordinates the wind's twice as fine.
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glScalef(2.0f, 2.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, foamTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(WaterVertex), WaterField(offsetof(WaterVertex, foam)));
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glDrawRangeElements(GL_TRIANGLES, 0, static_cast<GLuint>(waterVertices.size() - 1), static_cast<GLsizei>(foamIndexCount), GL_UNSIGNED_SHORT,
                        waterIndices.data());
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// --- The orbs

struct SphereVertex {
    float position[3];
    float normal[3];
};

// A sphere of radius 1: its vertices in a buffer object, its triangles as indices (into the push buffer: the NV2A has no
// index fetch), so the vertex cache shares each vertex between its triangles.
struct SphereMesh {
    GLuint buffer = 0;
    GLuint vertexCount = 0;
    std::vector<uint16_t> indices;
    std::vector<Vector3> points;  // the vertices (and normals), for the clouds worked out on them
};

SphereMesh BuildSphere(int across, int down)
{
    std::vector<SphereVertex> vertices;
    for (int row = 0; row <= down; row++) {
        for (int column = 0; column <= across; column++) {
            float longitude = 2.0f * PI * static_cast<float>(column) / static_cast<float>(across);
            float latitude = PI * static_cast<float>(row) / static_cast<float>(down) - PI / 2.0f;
            Vector3 at{std::cos(latitude) * std::cos(longitude), std::sin(latitude), -std::cos(latitude) * std::sin(longitude)};
            vertices.push_back(SphereVertex{{at.x, at.y, at.z}, {at.x, at.y, at.z}});
        }
    }
    SphereMesh mesh;
    for (int row = 0; row < down; row++) {
        for (int column = 0; column < across; column++) {
            auto a = static_cast<uint16_t>(row * (across + 1) + column);
            auto b = static_cast<uint16_t>(a + 1);
            auto d = static_cast<uint16_t>(a + across + 1);
            auto c = static_cast<uint16_t>(d + 1);
            for (uint16_t index : {a, b, c, a, c, d})
                mesh.indices.push_back(index);
        }
    }
    glGenBuffers(1, &mesh.buffer);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.buffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(SphereVertex)), vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    mesh.vertexCount = static_cast<GLuint>(vertices.size());
    for (const SphereVertex &vertex : vertices)
        mesh.points.push_back(Vector3{vertex.position[0], vertex.position[1], vertex.position[2]});
    return mesh;
}

void DeleteSphere(SphereMesh &mesh)
{
    glDeleteBuffers(1, &mesh.buffer);
    mesh = SphereMesh{};
}

// What an orb is made of: polished chrome, or clear glass that shows the world upside down through it.
enum class OrbMaterial : uint8_t {
    CHROME,
    GLASS,
};

struct Orb {
    float x;
    float z;
    float radius;
    OrbMaterial material;
    int cube;  // the cube map it mirrors: its own (0 to 2) or a neighbour's
};

// Floating in the water, a little over half of each above it; the 1993 picture's three on the right, and a fourth far
// behind them.
constexpr Orb ORBS[4] = {
    {5.6f, -7.5f, 2.4f, OrbMaterial::CHROME, 0},
    {6.4f, 3.4f, 2.3f, OrbMaterial::CHROME, 1},
    {3.3f, -1.6f, 1.0f, OrbMaterial::GLASS, 2},
    {11.5f, -16.0f, 1.3f, OrbMaterial::CHROME, 0},
};
constexpr int ORB_CUBES = 3;
constexpr int CUBE_SIZE = 128;
constexpr float ORB_FLOAT = 0.45f;  // the centre's height over the water, in radii

SphereMesh fineSphere;
SphereMesh coarseSphere;

// The orbs' centres this frame: each rides the water's swell and the rings that reach it.
std::array<Vector3, 4> orbCentres;

void PlaceOrbs(float seconds)
{
    std::array<PulseNow, MAX_PULSES> active;
    size_t count = ActivePulses(seconds, active);
    for (size_t index = 0; index < orbCentres.size(); index++) {
        const Orb &orb = ORBS[index];
        float bob = 0.6f * WaterHeight(orb.x, orb.z, seconds, std::span<const PulseNow>(active.data(), count));
        orbCentres[index] = Vector3{orb.x, orb.radius * ORB_FLOAT + bob, orb.z};
    }
}

// The cube maps the orbs mirror: drawn into a face at a time through a framebuffer object each.
struct OrbCube {
    GLuint texture = 0;
    GLuint framebuffers[6] = {0, 0, 0, 0, 0, 0};
};

std::array<OrbCube, ORB_CUBES> orbCubes;
GLuint cubeDepth = 0;
bool cubesReady = false;
bool cubesFilled = false;
int cubeFrame = 0;

bool CreateOrbCubes()
{
    glGenRenderbuffersEXT(1, &cubeDepth);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, cubeDepth);
    glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_DEPTH_COMPONENT24, CUBE_SIZE, CUBE_SIZE);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, 0);
    bool complete = true;
    for (OrbCube &cube : orbCubes) {
        glGenTextures(1, &cube.texture);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cube.texture);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        // Given as BGRA, the order the GPU draws in: an RGBA texture is turned round when first drawn into
        // (render/render_target.cpp).
        for (int face = 0; face < 6; face++) {
            glTexImage2D(static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), 0, GL_RGBA8, CUBE_SIZE, CUBE_SIZE, 0, GL_BGRA, GL_UNSIGNED_BYTE,
                         nullptr);
        }
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        glGenFramebuffersEXT(6, cube.framebuffers);
        for (int face = 0; face < 6; face++) {
            glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, cube.framebuffers[face]);
            glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face),
                                      cube.texture, 0);
            glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, cubeDepth);
            complete = complete && glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
        }
    }
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    if (!complete)
        xodk::debug::output::Print("RAYSCRL: the orbs' cube maps cannot be drawn into; they mirror the sky alone\n");
    return complete;
}

void DeleteOrbCubes()
{
    for (OrbCube &cube : orbCubes) {
        glDeleteFramebuffersEXT(6, cube.framebuffers);
        glDeleteTextures(1, &cube.texture);
        cube = OrbCube{};
    }
    glDeleteRenderbuffersEXT(1, &cubeDepth);
    cubeDepth = 0;
    cubesReady = false;
    cubesFilled = false;
}

// The cube map orb index mirrors.
GLuint OrbReflections(size_t index)
{
    if (!cubesReady)
        return skyCube;
    return orbCubes[static_cast<size_t>(ORBS[index].cube)].texture;
}

void UseSphere(const SphereMesh &mesh)
{
    glBindBuffer(GL_ARRAY_BUFFER, mesh.buffer);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(SphereVertex), nullptr);
    glNormalPointer(GL_FLOAT, sizeof(SphereVertex), reinterpret_cast<const void *>(sizeof(float) * 3));
}

void StopSphere()
{
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void DrawOrbShape(const Matrix4 &view, size_t index, const SphereMesh &mesh)
{
    float radius = ORBS[index].radius;
    Matrix4 model = view * xodk::math::MakeTranslation(orbCentres[index]) * xodk::math::MakeScaling(Vector3{radius, radius, radius});
    glLoadMatrixf(model.Data());
    glDrawRangeElements(GL_TRIANGLES, 0, mesh.vertexCount - 1, static_cast<GLsizei>(mesh.indices.size()), GL_UNSIGNED_SHORT, mesh.indices.data());
    render::CountDraw(static_cast<int>(mesh.indices.size() / 3));
}

// Makes the reflection set up on unit 0 twice as bright as it is (the texture times the colour, doubled), so polished
// metal shows the night's few lights brightly; GL_RGB_SCALE goes back to 1 after the draw.
void BrightenReflection()
{
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 2.0f);
}

// Glass: the world seen through it, upside down and tinted (the cube read the opposite way to a mirror), then a faint
// mirror over it.
void DrawGlassOrb(const Matrix4 &view, size_t index, const SphereMesh &mesh, GLuint cube)
{
    render::BeginReflection(cube, view);
    glMatrixMode(GL_TEXTURE);
    glMultMatrixf(xodk::math::MakeScaling(Vector3{-1.0f, -1.0f, -1.0f}).Data());
    glMatrixMode(GL_MODELVIEW);
    BrightenReflection();
    glColor4f(0.45f, 0.58f, 0.66f, 1.0f);
    DrawOrbShape(view, index, mesh);
    render::EndReflection();
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    render::BeginReflection(cube, view);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);
    glColor4f(0.4f, 0.42f, 0.45f, 1.0f);
    DrawOrbShape(view, index, mesh);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    render::EndReflection();
}

// No cube map is being drawn: DrawOrbs draws every orb.
constexpr int NO_CUBE = -1;

// The orbs seen through view, all but those mirroring drawnCube (the cube map being drawn, which they cannot read);
// the caller sets the winding.
void DrawOrbs(const Matrix4 &view, const SphereMesh &mesh, int drawnCube)
{
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    // The orbs are scaled spheres: their normals must be made unit length again for the reflections and the light.
    glEnable(GL_NORMALIZE);
    UseSphere(mesh);
    for (size_t index = 0; index < orbCentres.size(); index++) {
        if (ORBS[index].cube == drawnCube)
            continue;
        GLuint cube = OrbReflections(index);
        if (ORBS[index].material == OrbMaterial::GLASS) {
            DrawGlassOrb(view, index, mesh, cube);
            continue;
        }
        render::BeginReflection(cube, view);
        BrightenReflection();
        glColor4f(0.78f, 0.82f, 0.9f, 1.0f);
        DrawOrbShape(view, index, mesh);
        render::EndReflection();
        glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    }
    StopSphere();
    glLoadMatrixf(view.Data());
    glDisable(GL_NORMALIZE);
    glDisable(GL_CULL_FACE);
}

// The light the water throws up on the orbs: a moving net of caustics (two layers crossing, read by their positions)
// on the sides turned down to the water, cool from the moon and warm from the fire.
void DrawCaustics(const Matrix4 &view, float seconds, const FireLight &fireLight)
{
    glLoadMatrixf(view.Data());
    const GLfloat position[4] = {0.0f, -1.0f, 0.35f, 0.0f};
    Vector3 light = MOON_COLOUR * 0.3f + Vector3{1.0f, 0.5f, 0.15f} * (0.6f * fireLight.strength);
    const GLfloat diffuse[4] = {light.x, light.y, light.z, 1.0f};
    const GLfloat black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const GLfloat white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, position);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, diffuse);
    glLightfv(GL_LIGHT0, GL_SPECULAR, black);
    glLightfv(GL_LIGHT0, GL_AMBIENT, black);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, black);
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, black);
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, white);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, black);
    for (int unit = 0; unit < 2; unit++) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, caustTexture);
        float drift = seconds * (unit == 0 ? 0.13f : -0.11f);
        const GLfloat planeS[4] = {unit == 0 ? 1.8f : 1.4f, 0.5f, unit == 0 ? 0.6f : -0.9f, drift};
        const GLfloat planeT[4] = {unit == 0 ? -0.6f : 1.0f, 1.2f, unit == 0 ? 1.8f : 1.5f, drift * 0.7f};
        glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
        glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
        glTexGenfv(GL_S, GL_OBJECT_PLANE, planeS);
        glTexGenfv(GL_T, GL_OBJECT_PLANE, planeT);
        glEnable(GL_TEXTURE_GEN_S);
        glEnable(GL_TEXTURE_GEN_T);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_NORMALIZE);
    UseSphere(fineSphere);
    for (size_t index = 0; index < orbCentres.size(); index++)
        DrawOrbShape(view, index, fineSphere);
    StopSphere();
    glDisable(GL_NORMALIZE);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    for (int unit = 1; unit >= 0; unit--) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glDisable(GL_TEXTURE_GEN_S);
        glDisable(GL_TEXTURE_GEN_T);
        glDisable(GL_TEXTURE_2D);
    }
    glDisable(GL_LIGHT0);
    glDisable(GL_LIGHTING);
    glLoadMatrixf(view.Data());
}

// The orbs lit again by the fire, added over their chrome: a warm glow on the side facing it and a bright highlight.
void DrawFireOnOrbs(const Matrix4 &view, const FireLight &light)
{
    if (light.strength <= 0.01f)
        return;
    glLoadMatrixf(view.Data());
    const GLfloat position[4] = {light.position.x, light.position.y, light.position.z, 1.0f};
    const GLfloat diffuse[4] = {0.12f * light.strength, 0.05f * light.strength, 0.01f * light.strength, 1.0f};
    const GLfloat specular[4] = {1.0f * light.strength, 0.75f * light.strength, 0.45f * light.strength, 1.0f};
    const GLfloat black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const GLfloat material[4] = {0.7f, 0.7f, 0.7f, 1.0f};
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, position);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, diffuse);
    glLightfv(GL_LIGHT0, GL_SPECULAR, specular);
    glLightfv(GL_LIGHT0, GL_AMBIENT, black);
    glLightf(GL_LIGHT0, GL_CONSTANT_ATTENUATION, 0.4f);
    glLightf(GL_LIGHT0, GL_QUADRATIC_ATTENUATION, 0.012f);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, black);
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, black);
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, material);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, material);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 24.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_NORMALIZE);
    UseSphere(fineSphere);
    for (size_t index = 0; index < orbCentres.size(); index++)
        DrawOrbShape(view, index, fineSphere);
    StopSphere();
    glDisable(GL_NORMALIZE);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_LIGHT0);
    glDisable(GL_LIGHTING);
    glLightf(GL_LIGHT0, GL_CONSTANT_ATTENUATION, 1.0f);
    glLightf(GL_LIGHT0, GL_QUADRATIC_ATTENUATION, 0.0f);
    glLoadMatrixf(view.Data());
}

// --- Particles: flames as quads turned to the eye, sparks and drops as point sprites

struct ParticleVertex {
    float position[3];
    float colour[4];
    float texture[2];
};

struct PointVertex {
    float position[3];
    float colour[4];
};

// A particle this frame: where, how large (world units for flames), its colour.
struct Particle {
    Vector3 position;
    float size;
    float colour[4];
    Vector3 stretch{0.0f, 0.0f, 0.0f};  // a tongue of flame: from its base at position to its tip; zero for a round puff
};

std::vector<Particle> flames;
std::vector<Particle> sparks;
std::vector<Particle> drops;
std::vector<ParticleVertex> quadVertices;
std::vector<ParticleVertex> tongueVertices;
std::vector<ParticleVertex> streakVertices;
GLuint tongueTexture = 0;
std::vector<PointVertex> pointVertices;
GLuint dotTexture = 0;
GLuint smokeTexture = 0;  // a lumpy puff: flames, steam and smoke

void AddParticleQuad(Vector3 centre, float size, const float *colour, Vector3 right, Vector3 up)
{
    Vector3 across = right * (size / 2.0f);
    Vector3 along = up * (size / 2.0f);
    const Vector3 corners[4] = {centre - across - along, centre + across - along, centre + across + along, centre - across + along};
    const float textures[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (int corner = 0; corner < 4; corner++) {
        quadVertices.push_back(ParticleVertex{{corners[corner].x, corners[corner].y, corners[corner].z},
                                              {colour[0], colour[1], colour[2], colour[3]},
                                              {textures[corner][0], textures[corner][1]}});
    }
}

// A tongue of flame, its base at the bottom (t 0) and its tip at the top: round at the base, narrowing to a point,
// its edges ragged and flickering with noise, brightest down its middle near the base.
GLuint MakeTongueTexture()
{
    constexpr int WIDTH = 32;
    constexpr int HEIGHT = 64;
    std::vector<uint8_t> texels(WIDTH * HEIGHT * 2);
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            float along = (static_cast<float>(y) + 0.5f) / HEIGHT;
            float across = std::fabs((static_cast<float>(x) + 0.5f) / WIDTH * 2.0f - 1.0f);
            float ragged = render::TiledNoise(x * 2 % 64, y, 64, 83);
            float width = std::sqrt(std::min(along / 0.18f, 1.0f)) * std::pow(1.0f - along, 0.8f) * (0.6f + 0.6f * ragged);
            float body = SmoothStep(width, width * 0.45f, across);
            float glow = std::pow(1.0f - along, 0.6f) * (0.7f + 0.3f * render::TiledNoise(x * 4 % 64, y * 2 % 64, 64, 89));
            auto texel = static_cast<size_t>(y * WIDTH + x) * 2;
            texels[texel] = 255;
            texels[texel + 1] = ToByte(body * glow);
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8_ALPHA8, WIDTH, HEIGHT, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// A tongue's quad: from base along stretch, width across it as seen from eye; mirrored (s reversed) when flip is set,
// so tongues are not all alike.
void AddTongueQuad(Vector3 base, Vector3 stretch, float width, const float *colour, Vector3 eye, bool flip)
{
    Vector3 across = xodk::math::Cross(stretch, eye - base);
    float length = xodk::math::Length(across);
    if (length < 1e-5f)
        return;
    across = across * (0.5f * width / length);
    const Vector3 corners[4] = {base - across, base + across, base + stretch + across, base + stretch - across};
    const float textures[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (int corner = 0; corner < 4; corner++) {
        float s = flip ? 1.0f - textures[corner][0] : textures[corner][0];
        tongueVertices.push_back(ParticleVertex{{corners[corner].x, corners[corner].y, corners[corner].z},
                                                {colour[0], colour[1], colour[2], colour[3]},
                                                {s, textures[corner][1]}});
    }
}

// An ember's streak: from base along stretch, width across it as seen from eye, the soft dot drawn along it, fading
// towards its tail.
void AddStreakQuad(Vector3 base, Vector3 stretch, float width, const float *colour, Vector3 eye)
{
    Vector3 across = xodk::math::Cross(stretch, eye - base);
    float length = xodk::math::Length(across);
    if (length < 1e-6f)
        return;
    across = across * (0.5f * width / length);
    Vector3 ahead = xodk::math::Normalize(stretch) * (0.5f * width);
    const Vector3 corners[4] = {base - across, base + across, base + stretch + ahead + across, base + stretch + ahead - across};
    // Faint at the tail, brightest at the head.
    const float textures[4][2] = {{0.0f, 0.05f}, {1.0f, 0.05f}, {1.0f, 0.55f}, {0.0f, 0.55f}};
    for (int corner = 0; corner < 4; corner++) {
        streakVertices.push_back(ParticleVertex{{corners[corner].x, corners[corner].y, corners[corner].z},
                                                {colour[0], colour[1], colour[2], colour[3]},
                                                {textures[corner][0], textures[corner][1]}});
    }
}

void AddPoint(Vector3 position, const float *colour, float dimming)
{
    pointVertices.push_back(PointVertex{{position.x, position.y, position.z}, {colour[0], colour[1], colour[2], colour[3] * dimming}});
}

// Draws the gathered quads (lumpy puffs of flame), tongues of flame and points (soft dots), added over what is there
// (no depth writes); they stay gathered, to be drawn again, until the next GatherParticles.
void DrawGathered(float pointSize)
{
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, smokeTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    if (!quadVertices.empty()) {
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(3, GL_FLOAT, sizeof(ParticleVertex), quadVertices.data()->position);
        glColorPointer(4, GL_FLOAT, sizeof(ParticleVertex), quadVertices.data()->colour);
        glTexCoordPointer(2, GL_FLOAT, sizeof(ParticleVertex), quadVertices.data()->texture);
        glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(quadVertices.size()));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
    }
    if (!streakVertices.empty()) {
        glBindTexture(GL_TEXTURE_2D, dotTexture);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(3, GL_FLOAT, sizeof(ParticleVertex), streakVertices.data()->position);
        glColorPointer(4, GL_FLOAT, sizeof(ParticleVertex), streakVertices.data()->colour);
        glTexCoordPointer(2, GL_FLOAT, sizeof(ParticleVertex), streakVertices.data()->texture);
        glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(streakVertices.size()));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
    }
    if (!tongueVertices.empty()) {
        glBindTexture(GL_TEXTURE_2D, tongueTexture);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(3, GL_FLOAT, sizeof(ParticleVertex), tongueVertices.data()->position);
        glColorPointer(4, GL_FLOAT, sizeof(ParticleVertex), tongueVertices.data()->colour);
        glTexCoordPointer(2, GL_FLOAT, sizeof(ParticleVertex), tongueVertices.data()->texture);
        glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(tongueVertices.size()));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
    }
    if (!pointVertices.empty()) {
        render::BeginDots(dotTexture, 6.0f);
        glPointSize(pointSize);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(3, GL_FLOAT, sizeof(PointVertex), pointVertices.data()->position);
        glColorPointer(4, GL_FLOAT, sizeof(PointVertex), pointVertices.data()->colour);
        glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(pointVertices.size()));
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
        render::EndDots();
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The flames, sparks and drops as the camera of view sees them, every step-th one, dimmed, in place of those gathered
// before. Each flame is moved towards the camera by half its size, so the flames licking along the sword are not cut by
// its steel.
void GatherParticles(const Matrix4 &view, int step, float dimming)
{
    quadVertices.clear();
    tongueVertices.clear();
    streakVertices.clear();
    pointVertices.clear();
    Vector3 right;
    Vector3 up;
    CameraAxes(view, right, up);
    Vector3 back{view.columns[0].z, view.columns[1].z, view.columns[2].z};
    Vector3 eye = (right * view.columns[3].x + up * view.columns[3].y + back * view.columns[3].z) * -1.0f;
    for (size_t index = 0; index < flames.size(); index += static_cast<size_t>(step)) {
        const Particle &flame = flames[index];
        float colour[4] = {flame.colour[0], flame.colour[1], flame.colour[2], flame.colour[3] * dimming * static_cast<float>(step)};
        Vector3 toEye = eye - flame.position;
        float distance = xodk::math::Length(toEye);
        Vector3 pulled = flame.position + toEye * std::min(0.5f * flame.size / std::max(distance, 1e-3f), 0.5f);
        if (xodk::math::Dot(flame.stretch, flame.stretch) > 0.0f)
            AddTongueQuad(pulled, flame.stretch, flame.size, colour, eye, (index & 1U) != 0);
        else
            AddParticleQuad(pulled, flame.size, colour, right, up);
    }
    // Embers: a hot streak along their motion and a soft glow round them.
    for (size_t index = 0; index < sparks.size(); index += static_cast<size_t>(step)) {
        const Particle &spark = sparks[index];
        float glow[4] = {spark.colour[0], spark.colour[1], spark.colour[2], spark.colour[3] * 0.45f};
        AddPoint(spark.position, glow, dimming);
        if (xodk::math::Dot(spark.stretch, spark.stretch) > 1e-6f) {
            float core[4] = {1.0f, std::min(spark.colour[1] + 0.25f, 1.0f), std::min(spark.colour[2] + 0.2f, 1.0f), spark.colour[3] * dimming};
            AddStreakQuad(spark.position - spark.stretch, spark.stretch, 0.06f, core, eye);
        }
    }
    for (size_t index = 0; index < drops.size(); index += static_cast<size_t>(step))
        AddPoint(drops[index].position, drops[index].colour, dimming);
}

// --- The sword: a solid made from the new picture (tools/closing_art.py), lit per pixel

constexpr float SWORD_HALF_HEIGHT = 0.2375f;  // the picture's half height across the sword, in its lengths
constexpr int SWORD_TEXTURE_WIDTH = 1024;
constexpr int SWORD_TEXTURE_HEIGHT = 256;
constexpr int SWORD_NORMALS_WIDTH = 512;
constexpr int SWORD_NORMALS_HEIGHT = 128;

struct SwordVertex {
    float position[3];
    float normal[3];
    float picture[2];
};

GLuint swordTexture = 0;
GLuint swordNormals = 0;
GLuint swordBuffer = 0;
GLuint swordVertexCount = 0;
std::vector<uint16_t> swordFront;
std::vector<uint16_t> swordBack;
GLuint waterLineTexture = 0;  // alpha 0 below the water's level, 1 above: cuts away what of the sword is under it

// Reads SWORD.MESH into a buffer object and its two index lists; false when it is missing or damaged.
bool LoadSwordModel()
{
    std::vector<uint8_t> bytes = render::ReadArtFile("SWORD.MESH");
    uint32_t counts[3] = {0, 0, 0};
    if (bytes.size() < sizeof(counts))
        return false;
    std::memcpy(counts, bytes.data(), sizeof(counts));
    size_t vertexBytes = static_cast<size_t>(counts[0]) * sizeof(SwordVertex);
    size_t indexBytes = (static_cast<size_t>(counts[1]) + counts[2]) * sizeof(uint16_t);
    if (bytes.size() != sizeof(counts) + vertexBytes + indexBytes || counts[0] > 65535) {
        xodk::debug::output::Print("RAYSCRL: SWORD.MESH is damaged\n");
        return false;
    }
    const uint8_t *at = bytes.data() + sizeof(counts);
    glGenBuffers(1, &swordBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, swordBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertexBytes), at, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    swordVertexCount = counts[0];
    at += vertexBytes;
    swordFront.resize(counts[1]);
    std::memcpy(swordFront.data(), at, swordFront.size() * sizeof(uint16_t));
    at += swordFront.size() * sizeof(uint16_t);
    swordBack.resize(counts[2]);
    std::memcpy(swordBack.data(), at, swordBack.size() * sizeof(uint16_t));
    return true;
}

GLuint MakeWaterLineTexture()
{
    constexpr int SIZE = 16;
    std::vector<uint8_t> texels(SIZE * SIZE * 2);
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            texels[static_cast<size_t>((y * SIZE + x) * 2)] = 255;
            texels[static_cast<size_t>((y * SIZE + x) * 2 + 1)] = x >= SIZE / 2 ? 255 : 0;
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8_ALPHA8, SIZE, SIZE, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// Where the sword is at seconds and how it lies: its point, the unit vector from it to the pommel, its length, the way
// its picture's top faces (across) and the way its front faces (facing). It faces the viewer, rolling a little about its
// length as it rises and flies; every view of it (the water's, the orbs') sees it lie the same way.
struct SwordPose {
    Vector3 point;
    Vector3 axis;
    float length;
    Vector3 across;
    Vector3 facing;
};

SwordPose SwordPoseAt(float seconds)
{
    SwordPose pose{};
    pose.point = PathPoint(PathShare(SWORD_TIP_COLUMN, seconds));
    Vector3 pommel = PathPoint(PathShare(SWORD_POMMEL_COLUMN, seconds));
    pose.length = xodk::math::Length(pommel - pose.point);
    pose.axis = (pommel - pose.point) / pose.length;
    Vector3 toEye = EyeAt(seconds) - (pose.point + pommel) * 0.5f;
    Vector3 square = xodk::math::Normalize(toEye - pose.axis * xodk::math::Dot(toEye, pose.axis));
    float roll = 0.5f * std::sin((seconds - BREACH_TIME) * 0.75f) - 0.15f;
    pose.facing = square * std::cos(roll) + xodk::math::Cross(pose.axis, square) * std::sin(roll);
    pose.across = xodk::math::Cross(pose.facing, pose.axis);
    return pose;
}

// The sword is drawn from its point breaking the water until its pommel is well past the viewer.
bool SwordShows(float seconds)
{
    return PathShare(SWORD_TIP_COLUMN, seconds) > 0.0f && PathShare(SWORD_POMMEL_COLUMN, seconds) <= 1.2f;
}

// The sword's solid in the world: x along it from the point, y its picture's top, z its front, in its lengths.
Matrix4 SwordModel(const SwordPose &pose)
{
    Matrix4 model = xodk::math::MakeIdentity();
    const Vector3 columns[3] = {pose.axis * pose.length, pose.across * pose.length, pose.facing * pose.length};
    for (int column = 0; column < 3; column++)
        model.columns[column] = xodk::math::Vector4{columns[column].x, columns[column].y, columns[column].z, 0.0f};
    model.columns[3] = xodk::math::Vector4{pose.point.x, pose.point.y, pose.point.z, 1.0f};
    return model;
}

// The light the sword is shaded with: a cool key from the sky above and behind the viewer, the fire's warm light, and
// a highlight of the key's.
const Vector3 SWORD_KEY = xodk::math::Normalize(Vector3{-0.35f, 0.75f, 0.55f});
const Vector3 SWORD_KEY_COLOUR{0.85f, 0.88f, 0.98f};

// A unit vector of the world in the sword's frame (z times side, -1 for its back), as a combiner constant (0 to 1).
void ToSwordFrame(const SwordPose &pose, Vector3 world, float side, GLfloat *constant)
{
    constant[0] = 0.5f + 0.5f * xodk::math::Dot(world, pose.axis);
    constant[1] = 0.5f + 0.5f * xodk::math::Dot(world, pose.across);
    constant[2] = 0.5f + 0.5f * side * xodk::math::Dot(world, pose.facing);
    constant[3] = 1.0f;
}

// The sword's combiners, per pixel, with N the normal map's (unit 1) and the picture's colour (unit 0):
//   colour = picture x (N.key x key colour + N.fire x fire colour + ambient) x 2 + the sky's reflection (unit 2) x metal
//            + (N.H)^16 x metal x the highlight's colour,
// metal the normal map's alpha; alpha the picture's times the water line's (unit 3), for the alpha test.
void BeginSwordCombiners(const SwordPose &pose, float side, Vector3 viewer, const FireLight &fireLight)
{
    constexpr GLenum RGB = GL_RGB;
    constexpr GLenum ALPHA = GL_ALPHA;
    constexpr GLenum SAME = GL_UNSIGNED_IDENTITY_NV;
    constexpr GLenum EXPAND = GL_EXPAND_NORMAL_NV;
    Vector3 centre = pose.point + pose.axis * (0.5f * pose.length);
    Vector3 toViewer = xodk::math::Normalize(viewer - centre);
    // The flames burn along it and stream back over it: their light falls on its front from above and behind.
    Vector3 toFire = xodk::math::Normalize(pose.facing * 0.8f + Vector3{0.0f, 0.5f, 0.0f} + pose.axis * 0.4f);
    GLfloat key[4];
    GLfloat halfway[4];
    GLfloat fire[4];
    ToSwordFrame(pose, SWORD_KEY, side, key);
    ToSwordFrame(pose, xodk::math::Normalize(SWORD_KEY + toViewer), side, halfway);
    ToSwordFrame(pose, toFire, side, fire);
    const GLfloat keyColour[4] = {SWORD_KEY_COLOUR.x, SWORD_KEY_COLOUR.y, SWORD_KEY_COLOUR.z, 1.0f};
    const GLfloat fireColour[4] = {0.24f * fireLight.strength, 0.11f * fireLight.strength, 0.03f * fireLight.strength, 1.0f};
    static const GLfloat AMBIENT[4] = {0.16f, 0.17f, 0.21f, 1.0f};
    static const GLfloat SHINE[4] = {0.85f, 0.88f, 1.0f, 1.0f};
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 6);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, SHINE);

    // 0: N.key into spare 0 and N.H into spare 1; the picture's alpha times the water line's into spare 0's alpha.
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, key);
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR1_NV, halfway);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, EXPAND, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, EXPAND, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, EXPAND, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, EXPAND, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, RGB, GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_TRUE, GL_TRUE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER0_NV, ALPHA, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, SAME, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER0_NV, ALPHA, GL_VARIABLE_B_NV, GL_TEXTURE3_ARB, SAME, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 1: x the key's colour; (N.H)^2.
    glCombinerStageParameterfvNV(GL_COMBINER1_NV, GL_CONSTANT_COLOR0_NV, keyColour);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, SAME, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER1_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, SAME, GL_BLUE);
    glCombinerInputNV(GL_COMBINER1_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, SAME, GL_BLUE);
    glCombinerOutputNV(GL_COMBINER1_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 2: N.fire into spare 1; (N.H)^4.
    glCombinerStageParameterfvNV(GL_COMBINER2_NV, GL_CONSTANT_COLOR0_NV, fire);
    glCombinerInputNV(GL_COMBINER2_NV, RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, EXPAND, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, EXPAND, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_TRUE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER2_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER2_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER2_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 3: + N.fire x the fire's colour; (N.H)^8.
    glCombinerStageParameterfvNV(GL_COMBINER3_NV, GL_CONSTANT_COLOR0_NV, fireColour);
    glCombinerInputNV(GL_COMBINER3_NV, RGB, GL_VARIABLE_A_NV, GL_SPARE1_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER3_NV, RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER3_NV, RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER3_NV, RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER3_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER3_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER3_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER3_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 4: picture x (the light + ambient), twice; (N.H)^16.
    glCombinerStageParameterfvNV(GL_COMBINER4_NV, GL_CONSTANT_COLOR0_NV, AMBIENT);
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_B_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_C_NV, GL_TEXTURE0_ARB, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, SAME, GL_RGB);
    glCombinerOutputNV(GL_COMBINER4_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER4_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER4_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER4_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 5: + the sky's reflection x metal; the highlight x metal.
    glCombinerInputNV(GL_COMBINER5_NV, RGB, GL_VARIABLE_A_NV, GL_TEXTURE2_ARB, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER5_NV, RGB, GL_VARIABLE_B_NV, GL_TEXTURE1_ARB, SAME, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER5_NV, RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glCombinerInputNV(GL_COMBINER5_NV, RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER5_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER5_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER5_NV, ALPHA, GL_VARIABLE_B_NV, GL_TEXTURE1_ARB, SAME, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER5_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // Final: the highlight x its colour + the rest; alpha for the alpha test.
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_CONSTANT_COLOR0_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_E_TIMES_F_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_SPARE0_NV, SAME, GL_ALPHA);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

// The sword's textures: the picture and its normals by the picture's coordinates, the sky by the reflection of view's
// eye on the vertices' normals (turned back into the world by view's rotation), and the water line by the height in the
// world (its plane given while the modelview is view, so the mirrored view cuts at the same water).
void BeginSwordTextures(const Matrix4 &view)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, swordTexture);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, swordNormals);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE2);
    Matrix4 turnBack = xodk::math::MakeIdentity();
    for (int column = 0; column < 3; column++) {
        turnBack.columns[column].x = (&view.columns[0].x)[column];
        turnBack.columns[column].y = (&view.columns[1].x)[column];
        turnBack.columns[column].z = (&view.columns[2].x)[column];
    }
    glMatrixMode(GL_TEXTURE);
    glLoadMatrixf(turnBack.Data());
    glMatrixMode(GL_MODELVIEW);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyCube);
    glEnable(GL_TEXTURE_CUBE_MAP);
    for (GLenum coordinate : {GL_S, GL_T, GL_R})
        glTexGeni(coordinate, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glEnable(GL_TEXTURE_GEN_R);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, waterLineTexture);
    glEnable(GL_TEXTURE_2D);
    glLoadMatrixf(view.Data());
    const GLfloat height[4] = {0.0f, 8.0f, 0.0f, 0.5f};
    const GLfloat middle[4] = {0.0f, 0.0f, 0.0f, 0.5f};
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    glTexGenfv(GL_S, GL_EYE_PLANE, height);
    glTexGenfv(GL_T, GL_EYE_PLANE, middle);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
}

void EndSwordTextures()
{
    glActiveTexture(GL_TEXTURE3);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE2);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glDisable(GL_TEXTURE_CUBE_MAP);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glActiveTexture(GL_TEXTURE1);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
}

// Draws the sword solid through view, seen from viewer (for its highlights): front and back, alpha-tested to the
// picture's outline and cut at the water, writing depth.
void DrawSword(float seconds, const Matrix4 &view, Vector3 viewer, const FireLight &fireLight)
{
    if (swordTexture == 0 || swordNormals == 0 || swordBuffer == 0 || !SwordShows(seconds))
        return;
    SwordPose pose = SwordPoseAt(seconds);
    BeginSwordTextures(view);
    glLoadMatrixf((view * SwordModel(pose)).Data());
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.5f);
    glBindBuffer(GL_ARRAY_BUFFER, swordBuffer);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(SwordVertex), reinterpret_cast<const void *>(offsetof(SwordVertex, position)));
    glNormalPointer(GL_FLOAT, sizeof(SwordVertex), reinterpret_cast<const void *>(offsetof(SwordVertex, normal)));
    for (int unit = 0; unit < 2; unit++) {
        glClientActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, sizeof(SwordVertex), reinterpret_cast<const void *>(offsetof(SwordVertex, picture)));
    }
    const float sides[2] = {1.0f, -1.0f};
    const std::vector<uint16_t> *caps[2] = {&swordFront, &swordBack};
    for (int cap = 0; cap < 2; cap++) {
        BeginSwordCombiners(pose, sides[cap], viewer, fireLight);
        glDrawRangeElements(GL_TRIANGLES, 0, swordVertexCount - 1, static_cast<GLsizei>(caps[cap]->size()), GL_UNSIGNED_SHORT, caps[cap]->data());
        render::CountDraw(static_cast<int>(caps[cap]->size() / 3));
    }
    for (int unit = 1; unit >= 0; unit--) {
        glClientActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    glDisable(GL_ALPHA_TEST);
    EndSwordTextures();
    glLoadMatrixf(view.Data());
}

// The sheet of water running off the blade as it rises: from the lower edge of the part just out of the water, streaks
// falling back to the surface, thinning as that part rises clear.
constexpr float SHEET_SECONDS = 0.9f;

void DrawWaterSheet(float seconds, const FireLight &fireLight)
{
    if (seconds < BREACH_TIME || seconds > POMMEL_OUT_TIME + SHEET_SECONDS)
        return;
    SwordPose pose = SwordPoseAt(seconds);
    Vector3 point = pose.point;
    Vector3 axis = pose.axis * pose.length;
    Vector3 lowSide = pose.across * (pose.across.y < 0.0f ? pose.length : -pose.length);
    Vector3 colour = MOON_COLOUR * 0.5f + Vector3{1.0f, 0.6f, 0.3f} * (0.7f * fireLight.strength);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, foamTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glBegin(GL_QUADS);
    constexpr int PIECES = 24;
    float runoff = seconds * 2.5f;
    for (int piece = 0; piece < PIECES; piece++) {
        float from = static_cast<float>(piece) / PIECES;
        float to = static_cast<float>(piece + 1) / PIECES;
        auto ageAt = [&](float along) {
            return seconds - EmergeTime(SWORD_TIP_COLUMN + along * (SWORD_POMMEL_COLUMN - SWORD_TIP_COLUMN));
        };
        float ageFrom = ageAt(from);
        float ageTo = ageAt(to);
        if (ageTo <= 0.0f || ageFrom >= SHEET_SECONDS)
            continue;
        Vector3 top[2] = {point + axis * from + lowSide * SwordHalfWidth(from), point + axis * to + lowSide * SwordHalfWidth(to)};
        float alphas[2] = {0.55f * (1.0f - std::clamp(ageFrom / SHEET_SECONDS, 0.0f, 1.0f)) * (ageFrom > 0.0f ? 1.0f : 0.0f),
                           0.55f * (1.0f - std::clamp(ageTo / SHEET_SECONDS, 0.0f, 1.0f))};
        if (top[0].y < 0.0f || top[1].y < 0.0f)
            continue;
        glColor4f(colour.x, colour.y, colour.z, alphas[0] * 0.25f);
        glTexCoord2f(from * 3.0f, runoff);
        glVertex3f(top[0].x, 0.0f, top[0].z);
        glColor4f(colour.x, colour.y, colour.z, alphas[1] * 0.25f);
        glTexCoord2f(to * 3.0f, runoff);
        glVertex3f(top[1].x, 0.0f, top[1].z);
        glColor4f(colour.x, colour.y, colour.z, alphas[1]);
        glTexCoord2f(to * 3.0f, runoff + top[1].y * 0.6f);
        glVertex3f(top[1].x, top[1].y, top[1].z);
        glColor4f(colour.x, colour.y, colour.z, alphas[0]);
        glTexCoord2f(from * 3.0f, runoff + top[0].y * 0.6f);
        glVertex3f(top[0].x, top[0].y, top[0].z);
    }
    glEnd();
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The fire: a burst out of the water, then the sword burning all along its flight

constexpr float BLADE_FLAME_RATE = 760.0f;
constexpr float BLADE_FLAME_LIFE = 0.45f;
constexpr int IGNITION_FLAMES = 170;
constexpr float BURN_END = SCROLL_START + (SWORD_POMMEL_COLUMN + 1.1f * PATH_COLUMNS) / COLUMNS_A_SECOND;

// A flame's colour at age (0 born, 1 gone): white-yellow at the steel, orange, deep red at the tips, faded.
void FlameColour(float age, float brightness, float *colour)
{
    float heat = 1.0f - age;
    colour[0] = 1.0f;
    colour[1] = std::clamp(0.12f + 0.85f * heat * heat, 0.0f, 1.0f);
    colour[2] = std::clamp(0.02f + 0.6f * heat * heat * heat * heat, 0.0f, 1.0f);
    colour[3] = std::clamp(brightness * heat, 0.0f, 1.0f);
}

// A place on the sword at seconds: along it (0 its point, 1 its pommel), across it (-1 to 1 of the blade's width) and
// off its faces (-1 to 1 of a small depth); false while that place is still under the water.
// The sword's pose every sixtieth of a second from its breaking the water, worked out once each: the thousands of
// flames, sparks and puffs born on it each frame look their birth's pose up here.
constexpr float POSE_STEP = 1.0f / 60.0f;
std::vector<SwordPose> recordedPoses;

SwordPose RecordedPose(float seconds)
{
    auto step = static_cast<size_t>(std::max(seconds - BREACH_TIME, 0.0f) / POSE_STEP + 0.5f);
    while (recordedPoses.size() <= step)
        recordedPoses.push_back(SwordPoseAt(BREACH_TIME + static_cast<float>(recordedPoses.size()) * POSE_STEP));
    SwordPose pose = recordedPoses[step];
    // The point exactly where it was then; the turn of the sword as it was at the nearest step.
    pose.point = PathPoint(PathShare(SWORD_TIP_COLUMN, seconds));
    return pose;
}

bool OnSword(float seconds, float along, float across, float off, Vector3 &place)
{
    float column = SWORD_TIP_COLUMN + along * (SWORD_POMMEL_COLUMN - SWORD_TIP_COLUMN);
    if (PathShare(column, seconds) <= 0.0f)
        return false;
    SwordPose pose = RecordedPose(seconds);
    place = pose.point + pose.axis * (along * pose.length) + pose.across * (across * BLADE_HALF_WIDTH * pose.length) +
            pose.facing * (off * 0.02f * pose.length);
    return true;
}

// A swirl for things drifting in hot air: a smooth wander of seed's own, seconds into its life.
Vector3 Turbulence(uint32_t seed, float seconds)
{
    float phase = 6.0f * render::ScatterRandom(seed);
    return Vector3{FastSine(seconds * 3.1f + phase), 0.6f * FastSine(seconds * 2.3f + phase * 1.7f), FastCosine(seconds * 2.7f + phase * 0.6f)};
}

void GatherFlames(float seconds)
{
    flames.clear();
    if (seconds < IGNITION_TIME)
        return;
    // The point glows hottest (first, so views that take every few flames keep it).
    Vector3 point;
    if (seconds < BURN_END && OnSword(seconds, 0.0f, 0.0f, 0.0f, point)) {
        float flicker = 0.85f + 0.15f * std::sin(seconds * 37.0f);
        flames.push_back(Particle{point, 0.45f, {1.0f, 0.92f, 0.7f, 0.4f * flicker}});
    }
    // The burning blade: tongues of flame born along its edges from the moment each part leaves the water, carried along
    // with it more slowly than it flies, so they lick up from it and stream back, rising, swirling and cooling.
    if (seconds >= BREACH_TIME) {
        Vector3 travel = (PATH_END - BREACH) * (COLUMNS_A_SECOND / PATH_COLUMNS);
        SwordPose pose = SwordPoseAt(seconds);
        auto first = static_cast<int>(std::max(0.0f, (seconds - BLADE_FLAME_LIFE - BREACH_TIME) * BLADE_FLAME_RATE));
        auto last = static_cast<int>((std::min(seconds, BURN_END) - BREACH_TIME) * BLADE_FLAME_RATE);
        Vector3 eye = EyeAt(seconds);
        for (int index = first; index <= last; index++) {
            auto seed = static_cast<uint32_t>(index) * 11U + 7U;
            float birth = BREACH_TIME + static_cast<float>(index) / BLADE_FLAME_RATE;
            float life = BLADE_FLAME_LIFE * (0.55f + 0.45f * render::ScatterRandom(seed));
            float elapsed = seconds - birth;
            float age = elapsed / life;
            if (age < 0.0f || age >= 1.0f)
                continue;
            // Along the whole blade to its point; one in five from the point itself, a plume streaming back off it. The
            // blade narrows to its point over its first eighth.
            bool plume = index % 5 == 0;
            float along = plume ? 0.01f * render::ScatterRandom(seed + 1) : 0.74f * render::ScatterRandom(seed + 1);
            float edge = render::ScatterRandom(seed + 2) < 0.5f ? -1.0f : 1.0f;
            float taper = std::min(along / 0.12f, 1.0f);
            float across = plume ? 0.3f * edge * render::ScatterRandom(seed + 3) : edge * taper * (0.85f + 0.35f * render::ScatterRandom(seed + 3));
            Vector3 born;
            if (!OnSword(birth, along, across, 0.0f, born))
                continue;
            // A tongue: its base drifting back from where it was born a little slower than the sword flies, its tip
            // streaming back along the blade towards the hilt and rising, licking and swirling as it goes.
            Particle flame{};
            flame.position = born + travel * (0.85f * elapsed) + Turbulence(seed, elapsed) * (0.2f * elapsed) +
                             Vector3{0.0f, 0.8f * elapsed, 0.0f};
            float distance = xodk::math::Length(flame.position - eye);
            float length = std::min((plume ? 1.0f + 2.2f * age : 0.6f + 1.6f * age) * (1.0f - 0.25f * along), 0.3f * distance);
            Vector3 lick = Turbulence(seed + 5, elapsed * 2.5f);
            flame.stretch = xodk::math::Normalize(pose.axis + Vector3{0.0f, 0.7f, 0.0f} + lick * 0.45f) * length;
            flame.size = std::min((plume ? 0.5f : 0.38f) + 0.25f * age, 0.1f * distance);
            float flicker = 0.7f + 0.3f * FastSine(seconds * 29.0f + static_cast<float>(index) * 1.3f);
            FlameColour(age * (plume ? 0.8f : 1.0f), (plume ? 0.7f : 0.55f) * flicker * std::min(elapsed * 14.0f, 1.0f), flame.colour);
            flames.push_back(flame);
        }
    }
    // The ignition: a fountain of fire out of the water just before the point breaks the surface.
    float sinceIgnition = seconds - IGNITION_TIME;
    if (sinceIgnition < 1.4f) {
        for (int index = 0; index < IGNITION_FLAMES; index++) {
            auto seed = static_cast<uint32_t>(index) * 17U + 90001U;
            float life = 0.6f + 0.7f * render::ScatterRandom(seed);
            float age = sinceIgnition / life;
            if (age >= 1.0f)
                continue;
            Vector3 burst = Scatter(seed + 1) * 4.2f + Vector3{0.0f, 2.4f + 3.0f * render::ScatterRandom(seed + 4), 0.0f};
            Particle flame{};
            flame.position = BREACH + Vector3{0.0f, 0.3f, 0.0f} + burst * sinceIgnition + Vector3{0.0f, -2.2f * sinceIgnition * sinceIgnition, 0.0f};
            flame.size = 0.36f + 0.96f * age;
            FlameColour(age, 0.45f, flame.colour);
            flames.push_back(flame);
        }
    }
}

// --- Smoke: a long plume of dark smoke billowing off the whole blade, underlit by the fire, curling, growing and
// lingering after the sword has gone

constexpr float SMOKE_RATE = 130.0f;
constexpr float SMOKE_LIFE = 3.6f;

std::vector<scene::Glow> smoke;

void GatherSmoke(float seconds)
{
    smoke.clear();
    float start = BREACH_TIME + 0.2f;
    if (seconds < start)
        return;
    auto first = static_cast<int>(std::max(0.0f, (seconds - SMOKE_LIFE - start) * SMOKE_RATE));
    auto last = static_cast<int>((std::min(seconds, BURN_END) - start) * SMOKE_RATE);
    for (int index = first; index <= last; index++) {
        auto seed = static_cast<uint32_t>(index) * 19U + 4001U;
        float birth = start + static_cast<float>(index) / SMOKE_RATE;
        float elapsed = seconds - birth;
        float age = elapsed / (SMOKE_LIFE * (0.75f + 0.25f * render::ScatterRandom(seed + 3)));
        if (age < 0.0f || age >= 1.0f)
            continue;
        Vector3 born;
        if (!OnSword(birth, 0.85f * render::ScatterRandom(seed), 2.0f * render::ScatterRandom(seed + 9) - 1.0f, 0.0f, born))
            continue;
        // Born just behind the blade (away from the viewer), so it trails the sword rather than veiling it.
        SwordPose pose = RecordedPose(birth);
        Vector3 position = born - pose.facing * (0.6f + 0.4f * elapsed) + Vector3{0.0f, 0.4f + 0.8f * elapsed, 0.0f} +
                           Turbulence(seed, elapsed * 0.6f) * (0.7f * elapsed);
        float density = std::min(1.0f, 1.3f * FastSine(PI * std::sqrt(age)) * (1.0f - 0.4f * age));
        // Lit orange-brown from below by the fire while young, then grey in the moonlight as it drifts away.
        float glow = std::max(1.0f - age * 3.0f, 0.0f);
        float spin = 3.0f * render::ScatterRandom(seed + 5) + 0.5f * elapsed * (render::ScatterRandom(seed + 6) - 0.5f);
        smoke.push_back(scene::Glow{position, 0.6f + 1.9f * age, 0.13f + 0.45f * glow, 0.13f + 0.17f * glow, 0.145f - 0.06f * glow, density, spin});
    }
}

// --- Embers: a dense stream of glowing specks shed along the whole blade and the hilt, some flung out in bursts,
// streaking, swirling, falling and fading through red; those that reach the water wink out with a tiny ring

constexpr float EMBER_RATE = 400.0f;
constexpr float EMBER_LIFE = 3.4f;

// Where an ember starts, worked out once for each (MakeEmberStarts): where on the sword it was born, the way it is
// flung and how hard, when, how long it lives, and its swirl's seed; alive false when its place was still under the
// water.
struct EmberStart {
    Vector3 born;
    Vector3 flung;
    float birth;
    float life;
    uint32_t swirlSeed;
    bool alive;
};

std::vector<EmberStart> emberStarts;

EmberStart MakeEmberStart(int index)
{
    auto seed = static_cast<uint32_t>(index) * 7U + 300007U;
    EmberStart ember{};
    ember.birth = BREACH_TIME + static_cast<float>(index) / EMBER_RATE;
    ember.life = EMBER_LIFE * (0.45f + 0.55f * render::ScatterRandom(seed));
    // Along the whole sword, more from the hilt; every so often a burst flung out fast.
    float along = std::sqrt(render::ScatterRandom(seed + 2));
    float across = along > 0.7f ? 2.0f * render::ScatterRandom(seed + 3) - 1.0f : (render::ScatterRandom(seed + 3) < 0.5f ? -1.0f : 1.0f);
    ember.alive = OnSword(ember.birth, along, across, 0.0f, ember.born);
    float fling = index % 48 < 8 ? 3.2f : 1.1f;
    ember.flung = Scatter(seed + 4) * fling;
    ember.swirlSeed = seed + 8;
    return ember;
}

// Every ember the part sheds, from the breach until the fire dies.
void MakeEmberStarts()
{
    int count = static_cast<int>((BURN_END + 0.5f - BREACH_TIME) * EMBER_RATE) + 1;
    emberStarts.clear();
    emberStarts.reserve(static_cast<size_t>(count));
    for (int index = 0; index < count; index++)
        emberStarts.push_back(MakeEmberStart(index));
}

// Ember index at seconds: where it is, how hot (1 born, 0 gone); false when it is not alive or has fallen into the
// water.
bool EmberAt(int index, float seconds, Vector3 &position, float &heat)
{
    if (index < 0 || static_cast<size_t>(index) >= emberStarts.size())
        return false;
    const EmberStart &ember = emberStarts[static_cast<size_t>(index)];
    float elapsed = seconds - ember.birth;
    float age = elapsed / ember.life;
    if (!ember.alive || age < 0.0f || age >= 1.0f)
        return false;
    position = ember.born + ember.flung * elapsed + Turbulence(ember.swirlSeed, elapsed * 1.4f) * (0.5f * elapsed) +
               Vector3{0.0f, 0.6f * elapsed - 0.55f * elapsed * elapsed, 0.0f};
    heat = 1.0f - age;
    return position.y > 0.0f;
}

void GatherSparks(float seconds)
{
    sparks.clear();
    if (seconds < BREACH_TIME)
        return;
    auto first = static_cast<int>(std::max(0.0f, (seconds - EMBER_LIFE - BREACH_TIME) * EMBER_RATE));
    auto last = static_cast<int>((std::min(seconds, BURN_END + 0.5f) - BREACH_TIME) * EMBER_RATE);
    for (int index = first; index <= last; index++) {
        Vector3 position;
        float heat = 0.0f;
        if (!EmberAt(index, seconds, position, heat))
            continue;
        // A streak along its motion over the last few hundredths of a second.
        Vector3 before;
        float heatBefore = 0.0f;
        Particle spark{};
        spark.position = position;
        if (EmberAt(index, seconds - 0.022f, before, heatBefore))
            spark.stretch = position - before;
        float flicker = 0.65f + 0.35f * FastSine(seconds * 17.0f + static_cast<float>(index) * 2.7f);
        spark.colour[0] = 1.0f;
        spark.colour[1] = 0.25f + 0.65f * heat * heat;
        spark.colour[2] = 0.04f + 0.4f * heat * heat * heat;
        spark.colour[3] = std::min(1.0f, 1.4f * heat) * flicker;
        sparks.push_back(spark);
    }
}

// The rings of the embers that fall into the water: a few of them, followed to the surface once at the start.
void AddEmberRings()
{
    int count = static_cast<int>((BURN_END + 0.5f - BREACH_TIME) * EMBER_RATE);
    for (int index = 0; index < count; index += 5) {
        float birth = BREACH_TIME + static_cast<float>(index) / EMBER_RATE;
        Vector3 position;
        float heat = 0.0f;
        bool wasAlive = false;
        for (float elapsed = 0.0f; elapsed < EMBER_LIFE; elapsed += 0.05f) {
            bool alive = EmberAt(index, birth + elapsed, position, heat);
            if (wasAlive && !alive) {
                Vector3 last;
                if (heat > 0.0f && EmberAt(index, birth + elapsed - 0.05f, last, heat) && last.y < 1.0f)
                    dropRings.push_back(DropRing{last.x, last.z, birth + elapsed, 0.008f});
                break;
            }
            wasAlive = alive;
        }
    }
}

// --- The water thrown up: the splash of the breach, drops flung off the blade, the plop behind the pommel

constexpr float DROP_GRAVITY = 16.0f;  // slowed, as a film's high-speed shot of a splash

struct Droplet {
    Vector3 start;
    Vector3 velocity;
    float birth;
    float landing;  // seconds from birth to falling back into the water
    float size;     // 0 to 1
};

std::vector<Droplet> droplets;

void AddDroplet(Vector3 start, Vector3 velocity, float birth, float size)
{
    float rise = velocity.y;
    float landing = (rise + std::sqrt(rise * rise + 2.0f * DROP_GRAVITY * std::max(start.y, 0.0f))) / DROP_GRAVITY;
    droplets.push_back(Droplet{start, velocity, birth, landing, size});
    // The larger drops make rings where they fall back.
    if (size > 0.55f) {
        Vector3 at = start + velocity * landing;
        dropRings.push_back(DropRing{at.x, at.z, birth + landing, 0.012f + 0.03f * size});
    }
}

// A crown of drops thrown up and out round centre (on the water) at time, from a ring radius across.
void AddSplash(Vector3 centre, float time, int count, float speed, float radius, uint32_t seed)
{
    for (int index = 0; index < count; index++) {
        uint32_t own = seed + static_cast<uint32_t>(index) * 29U;
        float angle = 2.0f * PI * render::ScatterRandom(own);
        float outward = speed * (0.3f + 0.7f * render::ScatterRandom(own + 1));
        float upward = speed * (1.0f + 1.4f * render::ScatterRandom(own + 2));
        Vector3 start = centre + Vector3{radius * std::cos(angle), 0.05f, radius * std::sin(angle)};
        float delay = 0.12f * render::ScatterRandom(own + 3);
        AddDroplet(start, Vector3{outward * std::cos(angle), upward, outward * std::sin(angle)}, time + delay, render::ScatterRandom(own + 4));
    }
}

void BuildDroplets()
{
    droplets.clear();
    dropRings.clear();
    AddSplash(BREACH, IGNITION_TIME, 300, 4.6f, 0.6f, 1000U);
    AddSplash(BREACH, BREACH_TIME, 240, 3.8f, 0.6f, 50000U);
    AddSplash(BREACH, GUARD_OUT_TIME, 200, 4.2f, 1.2f, 60000U);
    // The guard's two ends leave the water on either side of the breach: a splash and rings of their own at each.
    wideRings.clear();
    for (float side : {-1.0f, 1.0f}) {
        // The guard lies tilted across the sword's path: each end comes up through the surface at its own moment.
        Vector3 end{0.0f, -1.0f, 0.0f};
        float time = BREACH_TIME;
        for (; time < POMMEL_OUT_TIME + 1.0f && end.y < 0.0f; time += 0.01f) {
            if (!OnSword(time, GUARD_ALONG + 0.035f, side * 0.19f / BLADE_HALF_WIDTH, 0.0f, end))
                end.y = -1.0f;
        }
        if (end.y < 0.0f)
            continue;
        Vector3 surface{end.x, 0.0f, end.z};
        wideRings.push_back(DropRing{surface.x, surface.z, time, 0.16f, 3.0f});
        AddSplash(surface, time, 120, 3.2f, 0.5f, side > 0.0f ? 64000U : 68000U);
        xodk::debug::output::Print("RAYSCRL: the guard's end leaves the water at %d ms at x %d, z %d (cm), %d cm up\n", static_cast<int>(time * 1000.0f),
                                   static_cast<int>(end.x * 100.0f), static_cast<int>(end.z * 100.0f), static_cast<int>(end.y * 100.0f));
    }
    // Water shed off the blade as it slides out: thrown along its flight near the surface, and running off higher up.
    Vector3 travel = (PATH_END - BREACH) * (COLUMNS_A_SECOND / PATH_COLUMNS);
    int index = 0;
    for (float time = BREACH_TIME; time < POMMEL_OUT_TIME; time += 1.0f / 120.0f) {
        uint32_t own = 90000U + static_cast<uint32_t>(index++) * 31U;
        float height = 0.6f * render::ScatterRandom(own) * render::ScatterRandom(own + 1);
        Vector3 start = BREACH + travel * (height * 0.4f) + Scatter(own + 2) * 0.5f + Vector3{0.0f, height * 2.0f, 0.0f};
        Vector3 velocity = travel * (0.25f + 0.25f * render::ScatterRandom(own + 5)) + Scatter(own + 6) * 2.4f + Vector3{0.0f, 0.8f, 0.0f};
        AddDroplet(start, velocity, time, render::ScatterRandom(own + 9));
    }
    AddSplash(BREACH, POMMEL_OUT_TIME + 0.05f, 110, 2.6f, 0.6f, 70000U);
    // Water running off the guard and dripping from it as it rises, falling back as drops.
    for (int drip = 0; drip < 240; drip++) {
        uint32_t own = 120000U + static_cast<uint32_t>(drip) * 37U;
        float birth = GUARD_OUT_TIME + 2.2f * render::ScatterRandom(own) * render::ScatterRandom(own + 1);
        Vector3 start;
        float along = GUARD_ALONG + (GRIP_ALONG - GUARD_ALONG) * render::ScatterRandom(own + 2);
        float across = (2.0f * render::ScatterRandom(own + 3) - 1.0f) * 0.2f / BLADE_HALF_WIDTH;
        if (OnSword(birth, along, across, 0.0f, start))
            AddDroplet(start, Scatter(own + 4) * 0.8f, birth, 0.4f + 0.6f * render::ScatterRandom(own + 7));
    }
    MakeEmberStarts();
    AddEmberRings();
    std::sort(dropRings.begin(), dropRings.end(), [](const DropRing &a, const DropRing &b) {
        return a.time < b.time;
    });
}

void GatherDrops(float seconds, const FireLight &fireLight)
{
    drops.clear();
    Vector3 lit = MOON_COLOUR * 0.55f;
    for (const Droplet &droplet : droplets) {
        float age = seconds - droplet.birth;
        if (age < 0.0f || age > droplet.landing)
            continue;
        Particle drop{};
        drop.position = droplet.start + droplet.velocity * age + Vector3{0.0f, -0.5f * DROP_GRAVITY * age * age, 0.0f};
        Vector3 toFire = fireLight.position - drop.position;
        float fire = fireLight.strength * 2.5f / (1.0f + 0.15f * xodk::math::Dot(toFire, toFire));
        Vector3 colour = lit + Vector3{1.0f, 0.6f, 0.3f} * fire;
        drop.colour[0] = std::min(colour.x, 1.0f);
        drop.colour[1] = std::min(colour.y, 1.0f);
        drop.colour[2] = std::min(colour.z, 1.0f);
        drop.colour[3] = 0.35f + 0.5f * droplet.size;
        drops.push_back(drop);
    }
}

// --- Steam: where the fire meets the water, puffs rising and spreading

std::vector<scene::Glow> steam;

// Puffs born rate a second from start to end, lasting life, rising from the breach; denser for the first moments.
void AddSteamPuffs(float seconds, float start, float end, float rate, float life, float density, Vector3 colour, uint32_t seed)
{
    auto first = static_cast<int>(std::max(0.0f, (seconds - life - start) * rate));
    auto last = static_cast<int>((std::min(seconds, end) - start) * rate);
    for (int index = first; index <= last; index++) {
        auto own = static_cast<uint32_t>(index) * 23U + seed;
        float birth = start + static_cast<float>(index) / rate;
        float age = (seconds - birth) / life;
        if (age < 0.0f || age >= 1.0f)
            continue;
        Vector3 drift = Scatter(own) * 1.4f;
        Vector3 position = BREACH + Vector3{drift.x * age * 2.5f, 0.3f + 2.6f * age, drift.z * age * 2.5f};
        steam.push_back(scene::Glow{position, 0.6f + 1.6f * age, colour.x, colour.y, colour.z, density * std::sin(PI * age),
                                    3.0f * render::ScatterRandom(own + 4) + age});
    }
}

void GatherSteam(float seconds, const FireLight &fireLight)
{
    steam.clear();
    Vector3 colour = MOON_COLOUR * 0.3f + Vector3{1.0f, 0.55f, 0.3f} * (0.4f * fireLight.strength);
    // A hiss of steam where the fire meets the water, a burst as the burning blade breaks the surface, and a thin
    // plume while it slides out.
    AddSteamPuffs(seconds, IGNITION_TIME, IGNITION_TIME + 1.0f, 12.0f, 2.8f, 0.3f, colour, 777U);
    AddSteamPuffs(seconds, BREACH_TIME, BREACH_TIME + 0.7f, 28.0f, 2.6f, 0.34f, colour, 1777U);
    AddSteamPuffs(seconds, BREACH_TIME + 0.7f, POMMEL_OUT_TIME, 6.0f, 3.0f, 0.18f, colour, 2777U);
}

// --- The fire's light

// Where the fire's light comes from at seconds and how strong it is: the burst out of the water, then the burning
// sword's middle.
FireLight FireLightAt(float seconds)
{
    float flicker = 0.85f + 0.1f * std::sin(seconds * 17.0f) + 0.05f * std::sin(seconds * 41.0f);
    float ignition = std::clamp((seconds - IGNITION_TIME) / 0.4f, 0.0f, 1.0f);
    float ending = std::clamp((BURN_END - seconds) / 1.5f, 0.0f, 1.0f);
    Vector3 source = BREACH;
    if (seconds > BREACH_TIME) {
        SwordPose pose = SwordPoseAt(seconds);
        float out = std::clamp(PathShare(SWORD_TIP_COLUMN, seconds) * PATH_COLUMNS / (SWORD_POMMEL_COLUMN - SWORD_TIP_COLUMN), 0.0f, 1.0f);
        source = pose.point + pose.axis * (pose.length * 0.4f * out);
    }
    return FireLight{source + Vector3{0.0f, 0.6f, 0.0f}, 0.8f * ignition * ending * flicker};
}

// --- The orbs' cube maps: what each orb sees, drawn again a face or two every frame

constexpr int CUBE_FACES_A_FRAME = 1;

// A face's camera: where it looks and its up, in the order and orientation of the cube map's faces (the
// ARB_texture_cube_map specification's table of major axes).
Matrix4 FaceView(Vector3 centre, int face)
{
    static const Vector3 LOOKS[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const Vector3 UPS[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
    return xodk::math::MakeLookAt(centre, centre + LOOKS[face], UPS[face]);
}

// The water as an orb sees it: a plain mirror of the sky, dark, round the orb at centre.
void DrawWaterSeenFrom(Vector3 centre)
{
    constexpr int SECTORS = 16;
    constexpr float RADII[6] = {0.0f, 2.0f, 5.0f, 12.0f, 30.0f, 55.0f};
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyCube);
    glEnable(GL_TEXTURE_CUBE_MAP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(0.42f, 0.46f, 0.5f, 1.0f);
    static const std::array<std::array<float, 2>, SECTORS + 1> OUTWARDS = [] {
        std::array<std::array<float, 2>, SECTORS + 1> outwards{};
        for (int sector = 0; sector <= SECTORS; sector++) {
            float angle = 2.0f * PI * static_cast<float>(sector) / SECTORS;
            outwards[static_cast<size_t>(sector)] = {std::cos(angle), std::sin(angle)};
        }
        return outwards;
    }();
    for (int ring = 0; ring + 1 < 6; ring++) {
        glBegin(GL_QUAD_STRIP);
        for (const std::array<float, 2> &outward : OUTWARDS) {
            for (int side = 1; side >= 0; side--) {
                float radius = RADII[ring + side];
                float x = radius * outward[0];
                float z = radius * outward[1];
                glTexCoord3f(x, centre.y, z);
                glVertex3f(centre.x + x, 0.0f, centre.z + z);
            }
        }
        glEnd();
    }
    glDisable(GL_TEXTURE_CUBE_MAP);
}

// Draws face of orb index's cube map: what changes slowly round it (the sky and the moon, the water, the other orbs);
// the clouds, the sword and the fire, which move, are added to the orbs every frame (DrawOrbClouds, DrawOrbImages).
// Drawn into the cube maps a face a frame, the clouds jumped (the user's words, on the 1.6).
void DrawCubeFace(size_t index, int face)
{
    const OrbCube &cube = orbCubes[index];
    Vector3 centre = orbCentres[index];
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, cube.framebuffers[face]);
    glViewport(0, 0, CUBE_SIZE, CUBE_SIZE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    Matrix4 view = FaceView(centre, face);
    glLoadMatrixf(view.Data());
    DrawSky(centre);
    DrawMoon(view, centre);
    DrawWaterSeenFrom(centre);
    DrawOrbs(view, coarseSphere, static_cast<int>(index));
}

// Brings the orbs' cube maps up to date: all of every one the first time, then CUBE_FACES_A_FRAME faces a frame in
// turn, so each is drawn again every few frames, evenly (the sky's clouds and the orbs' bobbing change slowly).
void UpdateOrbCubes()
{
    if (!cubesReady)
        return;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 120.0);
    glMatrixMode(GL_MODELVIEW);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    constexpr int FACES = ORB_CUBES * 6;
    int count = cubesFilled ? CUBE_FACES_A_FRAME : FACES;
    for (int drawn = 0; drawn < count; drawn++) {
        int face = cubeFrame % FACES;
        DrawCubeFace(static_cast<size_t>(face / 6), face % 6);
        cubeFrame++;
    }
    cubesFilled = true;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
}

// --- The clouds in the orbs: worked out on each orb's vertices every frame from where its mirror sends the eye's ray
// (or, through the glass orb, where the ray goes on upside down), on the higher, drifting layer of the sky (the lower's
// finer drift is lost in a mirror this small, and a second pass over the orbs cost the 1.6 some 2 ms, 2026-12-06), and
// laid over what its cube map shows.

std::vector<CloudVertex> orbClouds;  // one orb's, the sphere's vertices in its own space

// The higher layer's drift at seconds: how far it has moved, and its turn's cosine and sine.
struct CloudDrift {
    float shiftX;
    float shiftZ;
    float turnCosine;
    float turnSine;
};

CloudDrift CloudDriftAt(float seconds)
{
    const CloudLayer &cloud = CLOUD_LAYERS[0];
    float turn = 0.012f * seconds;
    return CloudDrift{cloud.driftX * seconds, cloud.driftZ * seconds, std::cos(turn), std::sin(turn)};
}

// The higher layer as the ray from place along direction (unit, y up) meets it, drifted as drift says, into vertex:
// its colour and alpha (none where the ray goes down to the water), and where it reads the cloud texture.
void CloudsAlong(Vector3 place, Vector3 direction, const CloudDrift &drift, Vector3 eye, const Lightning &lightning, CloudVertex &vertex)
{
    vertex.colour[3] = 0.0f;
    if (direction.y <= 0.02f)
        return;
    const CloudLayer &cloud = CLOUD_LAYERS[0];
    // Where the ray meets the layer: its flat height, then once more at its dome's height there.
    Vector3 meet = place + direction * ((cloud.height - place.y) / direction.y);
    float aside = meet.x - eye.x;
    float ahead = meet.z - eye.z;
    float reach = std::min(std::sqrt(aside * aside + ahead * ahead) / CLOUD_REACH, 1.0f);
    float height = cloud.height - (cloud.height - eye.y) * 0.92f * reach * reach;
    meet = place + direction * ((height - place.y) / direction.y);
    float u = (meet.x - drift.shiftX) / cloud.repeat;
    float v = (meet.z - drift.shiftZ) / cloud.repeat;
    vertex.texture[0] = u * drift.turnCosine - v * drift.turnSine;
    vertex.texture[1] = u * drift.turnSine + v * drift.turnCosine;
    const Vector3 storm{0.035f, 0.045f, 0.07f};
    float toMoon = std::max(xodk::math::Dot(direction, MOON_DIRECTION), 0.0f);
    float moon = toMoon * toMoon;
    moon = moon * moon * moon * moon * moon;
    Vector3 colour = storm + MOON_COLOUR * (0.12f + 0.75f * moon);
    if (lightning.strength > 0.0f) {
        Vector3 fromFlash = meet - lightning.position;
        colour += Vector3{0.75f, 0.8f, 1.0f} * (1.4f * lightning.strength * std::exp(-xodk::math::Dot(fromFlash, fromFlash) / 900.0f));
    }
    vertex.colour[0] = std::min(colour.x, 1.0f);
    vertex.colour[1] = std::min(colour.y, 1.0f);
    vertex.colour[2] = std::min(colour.z, 1.0f);
    vertex.colour[3] = cloud.density * (1.0f - SmoothStep(0.85f, 1.0f, reach)) * SmoothStep(0.02f, 0.12f, direction.y);
}

// The clouds over every orb seen through view from eye at seconds, blended over what is drawn there (the same
// triangles in the same space, so the depths are equal), as bright as their mirrors.
void DrawOrbClouds(float seconds, const Matrix4 &view, Vector3 eye)
{
    if (cloudTextures[0] == 0 || fineSphere.points.empty())
        return;
    Lightning lightning = LightningAt(seconds);
    CloudDrift drift = CloudDriftAt(seconds);
    orbClouds.resize(fineSphere.points.size());
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, cloudTextures[0]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    const CloudVertex *first = orbClouds.data();
    glVertexPointer(3, GL_FLOAT, sizeof(CloudVertex), first->position);
    glColorPointer(4, GL_FLOAT, sizeof(CloudVertex), first->colour);
    glTexCoordPointer(2, GL_FLOAT, sizeof(CloudVertex), first->texture);
    for (size_t index = 0; index < orbCentres.size(); index++) {
        const Orb &orb = ORBS[index];
        bool glass = orb.material == OrbMaterial::GLASS;
        // The chrome doubles what it mirrors, as BrightenReflection does; the glass shows the clouds dimmer, through it.
        float strength = glass ? 0.9f : 1.8f;
        for (size_t point = 0; point < fineSphere.points.size(); point++) {
            Vector3 normal = fineSphere.points[point];
            Vector3 place = orbCentres[index] + normal * orb.radius;
            Vector3 seeing = xodk::math::Normalize(place - eye);
            float facing = xodk::math::Dot(seeing, normal);
            CloudVertex &vertex = orbClouds[point];
            vertex.position[0] = normal.x;
            vertex.position[1] = normal.y;
            vertex.position[2] = normal.z;
            vertex.colour[3] = 0.0f;
            // Only the side turned to the eye is seen.
            if (facing >= 0.05f)
                continue;
            Vector3 direction = glass ? seeing * -1.0f : seeing - normal * (2.0f * facing);
            if (glass)
                direction.y = -direction.y;
            CloudsAlong(place, direction, drift, eye, lightning, vertex);
            vertex.colour[0] = std::min(vertex.colour[0] * strength, 1.0f);
            vertex.colour[1] = std::min(vertex.colour[1] * strength, 1.0f);
            vertex.colour[2] = std::min(vertex.colour[2] * strength, 1.0f);
        }
        // The orb's own space, as DrawOrbShape draws it, so the depths match exactly.
        glLoadMatrixf((view * xodk::math::MakeTranslation(orbCentres[index]) * xodk::math::MakeScaling(Vector3{orb.radius, orb.radius, orb.radius})).Data());
        glDrawRangeElements(GL_TRIANGLES, 0, fineSphere.vertexCount - 1, static_cast<GLsizei>(fineSphere.indices.size()), GL_UNSIGNED_SHORT,
                            fineSphere.indices.data());
    }
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glLoadMatrixf(view.Data());
}

// --- The sword and the fire in the orbs: each orb a convex mirror, the sword and the fire imaged in it every frame.
// A mirror ball of radius r shows what lies about a place where its surface faces halfway between that place and the
// eye: the image is the place reflected in the tangent plane there, at a depth of m d behind it (d the place's height
// over the plane), m = (r / 2) / (d + r / 2) times as large, so its tilt, its roll and its direction of flight are a
// mirror's. Through the glass orb the world shows upside down and turned about, on the side away from it. The cube maps
// hold what changes slowly; drawn into them a face at a time, the sword and the fire stuttered (the user's words, on
// the 1.6).

// A matrix taking a place near middle to its image in orb index, seen from eye.
Matrix4 OrbImage(size_t index, Vector3 middle, Vector3 eye)
{
    Vector3 centre = orbCentres[index];
    float radius = ORBS[index].radius;
    Vector3 toPlace = xodk::math::Normalize(middle - centre);
    Vector3 toEye = xodk::math::Normalize(eye - centre);
    bool glass = ORBS[index].material == OrbMaterial::GLASS;
    std::array<std::array<float, 3>, 3> linear{};
    Vector3 image;
    if (glass) {
        // Inverted through the ball: shown on the side of it facing the eye, away from where the place lies.
        Vector3 aside = toPlace - toEye * xodk::math::Dot(toPlace, toEye);
        Vector3 facing = xodk::math::Normalize(toEye - aside * 0.5f);
        float beyond = xodk::math::Length(middle - centre) - radius;
        float scale = 0.5f * radius / (beyond + 0.5f * radius);
        image = centre + facing * (0.98f * radius);
        for (size_t row = 0; row < 3; row++)
            linear[row][row] = -scale;
    } else {
        Vector3 normal = xodk::math::Normalize(toPlace + toEye);
        Vector3 surface = centre + normal * radius;
        float beyond = std::max(xodk::math::Dot(middle - surface, normal), 0.0f);
        float scale = 0.5f * radius / (beyond + 0.5f * radius);
        image = surface - normal * (scale * beyond);
        // scale times the reflection in the tangent plane.
        const float axis[3] = {normal.x, normal.y, normal.z};
        for (size_t row = 0; row < 3; row++) {
            for (size_t column = 0; column < 3; column++)
                linear[row][column] = scale * ((row == column ? 1.0f : 0.0f) - 2.0f * axis[row] * axis[column]);
        }
    }
    Matrix4 matrix{};
    for (size_t column = 0; column < 3; column++)
        matrix.columns[column] = Vector4{linear[0][column], linear[1][column], linear[2][column], 0.0f};
    Vector3 moved{linear[0][0] * middle.x + linear[0][1] * middle.y + linear[0][2] * middle.z,
                  linear[1][0] * middle.x + linear[1][1] * middle.y + linear[1][2] * middle.z,
                  linear[2][0] * middle.x + linear[2][1] * middle.y + linear[2][2] * middle.z};
    Vector3 shift = image - moved;
    matrix.columns[3] = Vector4{shift.x, shift.y, shift.z, 1.0f};
    return matrix;
}

// The sword and the fire mirrored in every orb seen through view, over the orbs (no depth test: the images lie inside
// them).
void DrawOrbImages(float seconds, const Matrix4 &view, Vector3 eye, const FireLight &fireLight)
{
    bool sword = SwordShows(seconds);
    if (!sword && fireLight.strength <= 0.01f)
        return;
    SwordPose pose = SwordPoseAt(seconds);
    Vector3 middle = sword ? pose.point + pose.axis * (0.5f * pose.length) : fireLight.position;
    GatherParticles(view, 3, 1.0f);
    glDisable(GL_DEPTH_TEST);
    for (size_t index = 0; index < orbCentres.size(); index++) {
        if (xodk::math::Length(middle - orbCentres[index]) < ORBS[index].radius * 1.1f)
            continue;
        Matrix4 imaged = view * OrbImage(index, middle, eye);
        if (sword)
            DrawSword(seconds, imaged, eye, fireLight);
        glLoadMatrixf(imaged.Data());
        DrawGathered(4.0f);
    }
    glLoadMatrixf(view.Data());
    glEnable(GL_DEPTH_TEST);
}

// --- The frame

// The mirror image, at a sixth of the screen's pixels: the water's ripples bend and soften it anyway.
constexpr int REFLECTION_WIDTH = 512;
constexpr int REFLECTION_HEIGHT = 256;

// A colour texture with a framebuffer object and depth buffer drawing into it.
struct RenderTarget {
    GLuint texture = 0;
    GLuint framebuffer = 0;
    GLuint depth = 0;
};

RenderTarget reflectionTarget;
bool reflectionReady = false;
// What shines (the moon, the fire, the embers) drawn again small, blurred and added over the frame: a glow that costs a
// fraction of a bloom of the whole frame, which drawing the frame into a texture and filtering it cost the 1.6 some
// 20 ms a frame (2026-12-06).
constexpr int GLOW_WIDTH = 256;
constexpr int GLOW_HEIGHT = 128;
constexpr float GLOW_SPREAD = 1.6f;
constexpr float GLOW_STRENGTH = 1.0f;
render::Afterglow glow;
bool glowReady = false;

// The screen area the glow can reach, seen through viewProjection from eye: round the moon's halo and every flame,
// ember and drop, each as large as it is drawn, widened by the blur's reach; the whole screen when one is at the eye.
render::ScreenArea GlowArea(const Matrix4 &viewProjection, Vector3 eye)
{
    constexpr float BLUR_REACH = 64.0f;  // pixels, the blur's and the points' reach
    const float cotangent = 1.0f / std::tan(FIELD_OF_VIEW / 2.0f);
    float left = 1e9f;
    float right = -1e9f;
    float bottom = 1e9f;
    float top = -1e9f;
    bool everywhere = false;
    auto add = [&](Vector3 point, float radius) {
        Vector4 clip = viewProjection * Vector4{point.x, point.y, point.z, 1.0f};
        if (clip.w <= NEAR_DISTANCE + radius) {
            everywhere = true;
            return;
        }
        float x = (0.5f + 0.5f * clip.x / clip.w) * SCREEN_WIDTH;
        float y = (0.5f + 0.5f * clip.y / clip.w) * SCREEN_HEIGHT;
        float reach = radius * cotangent / clip.w * 0.5f * SCREEN_HEIGHT;
        left = std::min(left, x - reach);
        right = std::max(right, x + reach);
        bottom = std::min(bottom, y - reach);
        top = std::max(top, y + reach);
    };
    add(eye + MOON_DIRECTION * (SKY_DISTANCE * 0.9f), SKY_DISTANCE * 0.2f);
    for (const Particle &flame : flames) {
        float length = xodk::math::Length(flame.stretch);
        add(flame.position + flame.stretch * 0.5f, flame.size + 0.5f * length);
    }
    for (const Particle &spark : sparks)
        add(spark.position, 0.1f + xodk::math::Length(spark.stretch));
    for (const Particle &drop : drops)
        add(drop.position, 0.05f);
    if (everywhere)
        return render::ScreenArea{0, 0, SCREEN_WIDTH, SCREEN_HEIGHT};
    auto first = [](float value, int limit) {
        return std::clamp(static_cast<int>(value - BLUR_REACH), 0, limit);
    };
    auto last = [](float value, int limit) {
        return std::clamp(static_cast<int>(value + BLUR_REACH) + 1, 0, limit);
    };
    int areaLeft = first(left, SCREEN_WIDTH);
    int areaBottom = first(bottom, SCREEN_HEIGHT);
    return render::ScreenArea{areaLeft, areaBottom, last(right, SCREEN_WIDTH) - areaLeft, last(top, SCREEN_HEIGHT) - areaBottom};
}

// Makes target, width x height (powers of two); false when the GL cannot draw into it.
bool CreateTarget(RenderTarget &target, int width, int height)
{
    glGenTextures(1, &target.texture);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Given as BGRA, the order the GPU draws in: an RGBA texture is turned round when first drawn into (render/render_target.cpp).
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenRenderbuffersEXT(1, &target.depth);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, target.depth);
    glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_DEPTH_COMPONENT24, width, height);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, 0);
    glGenFramebuffersEXT(1, &target.framebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, target.texture, 0);
    glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, target.depth);
    bool complete = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    return complete;
}

void DeleteTarget(RenderTarget &target)
{
    glDeleteFramebuffersEXT(1, &target.framebuffer);
    glDeleteRenderbuffersEXT(1, &target.depth);
    glDeleteTextures(1, &target.texture);
    target = RenderTarget{};
}

// --- The smoke's layer: drawn small (its puffs are soft and large; a 1.6 fills big blended puffs slowly), then laid over
// the frame

constexpr int SMOKE_WIDTH = 256;
constexpr int SMOKE_HEIGHT = 128;

RenderTarget smokeTarget;
bool smokeReady = false;

std::vector<ParticleVertex> smokeVertices;  // the puffs as GatherPuffs made them

// The puffs as quads facing the camera of view, their colours and densities as they are, into smokeVertices.
void GatherPuffs(std::span<const scene::Glow> puffs, const Matrix4 &view)
{
    Vector3 right;
    Vector3 up;
    CameraAxes(view, right, up);
    smokeVertices.clear();
    for (const scene::Glow &puff : puffs) {
        float turnX = FastCosine(puff.spin) * puff.size;
        float turnY = FastSine(puff.spin) * puff.size;
        Vector3 across = right * turnX + up * turnY;
        Vector3 along = up * turnX - right * turnY;
        const Vector3 corners[4] = {puff.position - across - along, puff.position + across - along, puff.position + across + along,
                                    puff.position - across + along};
        const float textures[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
        for (int corner = 0; corner < 4; corner++) {
            smokeVertices.push_back(ParticleVertex{{corners[corner].x, corners[corner].y, corners[corner].z},
                                                   {puff.red, puff.green, puff.blue, puff.alpha},
                                                   {textures[corner][0], textures[corner][1]}});
        }
    }
}

// Draws the puffs gathered, blended as the caller set up.
void DrawPuffs()
{
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, smokeTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(ParticleVertex), smokeVertices.data()->position);
    glColorPointer(4, GL_FLOAT, sizeof(ParticleVertex), smokeVertices.data()->colour);
    glTexCoordPointer(2, GL_FLOAT, sizeof(ParticleVertex), smokeVertices.data()->texture);
    glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(smokeVertices.size()));
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_TEXTURE_2D);
}

// Draws the smoke into its layer, premultiplied (each puff's colour blended over by its alpha, the coverage summed
// into alpha), hidden where the sword and the orbs stand in front of it (their depths drawn first).
void DrawSmokeLayer(float seconds, const Matrix4 &view, Vector3 eye, const FireLight &fireLight)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, smokeTarget.framebuffer);
    glViewport(0, 0, SMOKE_WIDTH, SMOKE_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!smoke.empty()) {
        LoadProjection();
        glLoadMatrixf(view.Data());
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        DrawSword(seconds, view, eye, fireLight);
        DrawOrbs(view, coarseSphere, NO_CUBE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        GatherPuffs(smoke, view);
        DrawPuffs();
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
    }
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
}

// Lays the smoke's layer over the whole frame (premultiplied: its colour added, what is under it dimmed by its alpha).
void DrawSmokeOver()
{
    if (smoke.empty())
        return;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, smokeTarget.texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_QUADS);
    const float corners[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (const auto &corner : corners) {
        glTexCoord2f(corner[0], corner[1]);
        glVertex2f(corner[0], corner[1]);
    }
    glEnd();
    glDisable(GL_BLEND);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
}

// The scene mirrored in the water's plane, into the reflection target: the sky, the moon, the orbs, the sword, the fire,
// the drops and the steam, as the camera sees them below the surface.
void DrawReflection(float seconds, const Matrix4 &view, Vector3 eye, const FireLight &fireLight)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, reflectionTarget.framebuffer);
    glViewport(0, 0, REFLECTION_WIDTH, REFLECTION_HEIGHT);
    glClearColor(MIST_COLOUR.x, MIST_COLOUR.y, MIST_COLOUR.z, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    LoadProjection();
    Matrix4 mirrored = view * xodk::math::MakeScaling(Vector3{1.0f, -1.0f, 1.0f});
    Vector3 mirroredEye{eye.x, -eye.y, eye.z};
    glLoadMatrixf(mirrored.Data());
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    DrawSky(eye);
    DrawMoon(mirrored, eye);
    DrawClouds();
    // The mirror turns the faces' winding round.
    glFrontFace(GL_CW);
    DrawOrbs(mirrored, coarseSphere, NO_CUBE);
    glFrontFace(GL_CCW);
    glLoadMatrixf(mirrored.Data());
    DrawSword(seconds, mirrored, mirroredEye, fireLight);
    scene::DrawGlows(steam, mirrored, smokeTexture, false, 0.0f);
    if (!smoke.empty()) {
        glLoadMatrixf(mirrored.Data());
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        GatherPuffs(smoke, mirrored);
        DrawPuffs();
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    GatherParticles(mirrored, 2, 1.2f);
    DrawGathered(10.0f * REFLECTION_WIDTH / 1024.0f);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
}

// A full-screen black veil, alpha its share: the fades.
void DrawDarkness(float alpha)
{
    if (alpha <= 0.0f)
        return;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.0f, 0.0f, 0.0f, std::min(alpha, 1.0f));
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(1.0f, 0.0f);
    glVertex2f(1.0f, 1.0f);
    glVertex2f(0.0f, 1.0f);
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The share of black over the frame: all before the first cue, fading in, then out at the last.
float Darkness(float seconds)
{
    float in = 1.0f - std::clamp((seconds - FADE_IN_START) / FADE_IN_SECONDS, 0.0f, 1.0f);
    float out = std::clamp((seconds - FADE_OUT_START) / FADE_OUT_SECONDS, 0.0f, 1.0f);
    return std::max(in, out);
}

// The preparation (demo/preparation.hpp): the textures worked out on the worker through MINVBALL, until they are made
// textures; its last step.
constexpr int SKY_CUBE_SIZE = 128;
constexpr int CHOP_TEXELS = 256;
constexpr int FOAM_SIZE = 128;
constexpr int CAUSTIC_SIZE = 128;
std::vector<uint8_t> skyCubeTexels;
std::vector<int8_t> chopTexels;
std::vector<uint8_t> foamTexels;
std::vector<uint8_t> causticTexels;
render::RawArtTexels swordArt;
render::RawArtTexels swordNormalArt;
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;

// The render targets, the orbs' cubes and the glows, a moment each to allocate: made one a frame while the screen is
// still dark (DrawRayScroller).
constexpr int TARGET_STEPS = 4;
int targetsMade = 0;

// This part's glow, and 3DSINFLD's bloom targets made ahead for it (made at its start, they would hold it up).
void CreateGlows()
{
    glowReady = render::CreateAfterglow(glow, GLOW_WIDTH, GLOW_HEIGHT, false);
    static_cast<void>(scene::CreateLightBloom());
}

void MakeNextTarget()
{
    if (targetsMade >= TARGET_STEPS)
        return;
    if (targetsMade == 0)
        reflectionReady = CreateTarget(reflectionTarget, REFLECTION_WIDTH, REFLECTION_HEIGHT);
    else if (targetsMade == 1)
        smokeReady = CreateTarget(smokeTarget, SMOKE_WIDTH, SMOKE_HEIGHT);
    else if (targetsMade == 2)
        cubesReady = CreateOrbCubes();
    else
        CreateGlows();
    targetsMade++;
}

}  // namespace

namespace parts {

void PrepareRayScroller()
{
    if (prepared)
        return;
    prepared = true;
    render::PreparePicture(10);
    demo::preparation::RunInBackground([] {
        skyCubeTexels = render::MakeReflectionCubeTexels(SKY_CUBE_SIZE, SkyColour);
        chopTexels = MakeChopTexels(CHOP_TEXELS);
        foamTexels = MakeFoamTexels(FOAM_SIZE);
        causticTexels = MakeCausticTexels(CAUSTIC_SIZE);
        cloudTexels[0] = MakeCloudTexels(CLOUD_TEXELS, 101, 0.2f);
        cloudTexels[1] = MakeCloudTexels(CLOUD_TEXELS, 131, 0.3f);
        swordArt = render::PrepareRawArt("SWORD.RGBA", SWORD_TEXTURE_WIDTH, SWORD_TEXTURE_HEIGHT, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT);
        swordNormalArt = render::PrepareRawArt("SWORD_NORMALS.RGBA", SWORD_NORMALS_WIDTH, SWORD_NORMALS_HEIGHT, 4, GL_RGBA8);
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        skyCube = render::UploadReflectionCube(SKY_CUBE_SIZE, skyCubeTexels);
        chopTexture = UploadChopTexture(CHOP_TEXELS, chopTexels);
        foamTexture = UploadRepeatingLuminanceAlpha(FOAM_SIZE, foamTexels);
        caustTexture = UploadRepeatingLuminanceAlpha(CAUSTIC_SIZE, causticTexels);
        for (size_t layer = 0; layer < cloudTextures.size(); layer++) {
            cloudTextures[layer] = UploadRepeatingLuminanceAlpha(CLOUD_TEXELS, cloudTexels[layer]);
            cloudTexels[layer] = std::vector<uint8_t>();
        }
        swordTexture = render::MakeRawArtTexture(swordArt);
        swordNormals = render::MakeRawArtTexture(swordNormalArt);
        skyCubeTexels = std::vector<uint8_t>();
        chopTexels = std::vector<int8_t>();
        foamTexels = std::vector<uint8_t>();
        causticTexels = std::vector<uint8_t>();
        swordArt = render::RawArtTexels{};
        swordNormalArt = render::RawArtTexels{};
    });
}

void StartRayScroller()
{
    // ENDLOGO's rings, prepared with this part, so ENDLOGO's white flash is not held up by them; first, while the GPU's
    // memory is still in one piece for its large texture.
    PrepareRayScroller();
    demo::preparation::Finish(preparedTicket);
    static_cast<void>(render::LoadPicture(10));
    fineSphere = BuildSphere(32, 20);
    coarseSphere = BuildSphere(18, 12);
    BuildWaterMesh();
    BuildCloudGrid();
    BuildPulses();
    BuildDroplets();
    moonTexture = MakeMoonTexture(64);
    haloTexture = scene::MakeGlowTexture(64);
    smokeTexture = scene::MakeSmokeTexture(64);
    dotTexture = render::MakeSoftDotTexture(32);
    tongueTexture = MakeTongueTexture();
    waterLineTexture = MakeWaterLineTexture();
    if (!LoadSwordModel())
        xodk::debug::output::Print("RAYSCRL: no sword without SWORD.MESH\n");
    cubeFrame = 0;
    targetsMade = 0;
    // 3DSINFLD's sky, worked out through this part.
    PrepareSineField();
}

void DrawRayScroller(const demo::PartTime &time)
{
    auto seconds = static_cast<float>(time.seconds);
    float darkness = Darkness(seconds);
    if (darkness >= 1.0f) {
        // The targets one a frame in the dark, after the first dark frame is on the screen.
        if (seconds > 0.0f)
            MakeNextTarget();
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
        glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }
    while (targetsMade < TARGET_STEPS)
        MakeNextTarget();
    Matrix4 view = ViewAt(seconds);
    Vector3 eye = EyeAt(seconds);
    FireLight fireLight = FireLightAt(seconds);
    PlaceOrbs(seconds);
    GatherFlames(seconds);
    GatherSparks(seconds);
    GatherDrops(seconds, fireLight);
    GatherSteam(seconds, fireLight);
    GatherSmoke(seconds);
    BuildClouds(seconds, eye);
    UpdateOrbCubes();
    if (reflectionReady)
        DrawReflection(seconds, view, eye, fireLight);
    if (smokeReady)
        DrawSmokeLayer(seconds, view, eye, fireLight);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    LoadProjection();
    glLoadMatrixf(view.Data());
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    Matrix4 viewProjection = Projection() * view;
    // The sky only above the water's far edge (scissored): a sky over the whole screen cost a 1.6 some 4 ms; drawn after
    // the water at the far plane instead (glDepthRange 1 to 1), the 1.6 left most of it unfilled, flashing (2026-12-06).
    glEnable(GL_SCISSOR_TEST);
    int skyBottom = SkyBottomRow(viewProjection);
    glScissor(0, skyBottom, SCREEN_WIDTH, SCREEN_HEIGHT - skyBottom);
    DrawSky(eye);
    DrawClouds();
    glDisable(GL_SCISSOR_TEST);
    BuildWater(seconds, viewProjection, eye, fireLight);
    if (reflectionReady)
        DrawWater(reflectionTarget.texture);
    DrawOrbs(view, fineSphere, NO_CUBE);
    DrawFireOnOrbs(view, fireLight);
    DrawCaustics(view, seconds, fireLight);
    DrawOrbClouds(seconds, view, eye);
    DrawOrbImages(seconds, view, eye, fireLight);
    DrawSword(seconds, view, eye, fireLight);
    DrawWaterSheet(seconds, fireLight);
    scene::DrawGlows(steam, view, smokeTexture, false, 0.0f);
    if (smokeReady) {
        DrawSmokeOver();
        LoadProjection();
        glLoadMatrixf(view.Data());
        glEnable(GL_DEPTH_TEST);
    }
    GatherParticles(view, 1, 1.0f);
    DrawGathered(14.0f);
    if (glowReady) {
        render::BeginAfterglow(glow);
        glDisable(GL_DEPTH_TEST);
        LoadProjection();
        glLoadMatrixf(view.Data());
        DrawMoon(view, eye);
        DrawGathered(14.0f * GLOW_WIDTH / SCREEN_WIDTH);
        render::ScreenArea area = GlowArea(viewProjection, eye);
        render::FinishAfterglow(glow, GLOW_SPREAD, GLOW_STRENGTH, &area);
    }
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glDisable(GL_DEPTH_TEST);
    DrawDarkness(darkness);
}

void StopRayScroller()
{
    prepared = false;
    DeleteSphere(fineSphere);
    DeleteSphere(coarseSphere);
    glDeleteTextures(2, cloudTextures.data());
    cloudTextures = {0, 0};
    for (std::vector<CloudVertex> &vertices : cloudVertices)
        vertices = std::vector<CloudVertex>();
    cloudIndices = std::vector<uint16_t>();
    orbClouds = std::vector<CloudVertex>();
    for (GLuint *texture : {&skyCube, &moonTexture, &haloTexture, &smokeTexture, &chopTexture, &foamTexture, &caustTexture, &dotTexture, &tongueTexture,
                            &swordTexture, &swordNormals, &waterLineTexture}) {
        glDeleteTextures(1, texture);
        *texture = 0;
    }
    if (reflectionReady)
        DeleteTarget(reflectionTarget);
    reflectionReady = false;
    if (smokeReady)
        DeleteTarget(smokeTarget);
    smokeReady = false;
    DeleteOrbCubes();
    glDeleteBuffers(1, &swordBuffer);
    swordBuffer = 0;
    swordFront = std::vector<uint16_t>();
    swordBack = std::vector<uint16_t>();
    // The bloom stays for 3DSINFLD, which follows and destroys it: made again, its targets would hold its start up.
    if (glowReady)
        render::DeleteAfterglow(glow);
    glowReady = false;
    // Everything the part built, given back (clear() would keep the memory).
    glDeleteBuffers(2, waterBuffers.data());
    waterBuffers = {0, 0};
    waterVertices = std::vector<WaterVertex>();
    waterPlaces = std::vector<WaterPlace>();
    waterIndices = std::vector<uint16_t>();
    waterRings = std::vector<float>();
    ringShapes = std::vector<RingShape>();
    ringHeights = std::vector<float>();
    ringSlopes = std::vector<float>();
    sectorCosines = std::vector<float>();
    sectorSines = std::vector<float>();
    pulses = std::vector<Pulse>();
    flames = std::vector<Particle>();
    sparks = std::vector<Particle>();
    drops = std::vector<Particle>();
    quadVertices = std::vector<ParticleVertex>();
    tongueVertices = std::vector<ParticleVertex>();
    streakVertices = std::vector<ParticleVertex>();
    pointVertices = std::vector<PointVertex>();
    droplets = std::vector<Droplet>();
    recordedPoses = std::vector<SwordPose>();
    emberStarts = std::vector<EmberStart>();
    dropRings = std::vector<DropRing>();
    wideRings = std::vector<DropRing>();
    steam = std::vector<scene::Glow>();
    smoke = std::vector<scene::Glow>();
    smokeVertices = std::vector<ParticleVertex>();
}

}  // namespace parts
