// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// PAM remastered: the explosion. The 1993 part (WILDF and TRUG's PAM, the port's pam.cpp) kept U2A's night landscape
// until the music's sync point 2.811 seconds in, then flashed the screen white and played a pre-rendered explosion
// over the landscape: 40 frames, one each 4 VGA frames, of a fireball at the horizon throwing out a flat ring of cloud
// that grows into a band rushing toward the viewer; from the 30th frame the palette faded to white, white at the 41st,
// where the title picture follows. Here the explosion is real-time 3D at the same beats, where the mothership vanished
// at the end of U2A, over the same painted night (ALKU's backdrop, parts.hpp): the white flash, a fireball of glowing billboards cooling from white to deep
// orange inside rolling smoke, sparks and debris streaking out, the flat shockwave ring of turbulent cloud with a
// bright front expanding toward the camera and thickening until it fills the view, an anamorphic streak and a halo
// for the glare, the painted land lit by the blast, and the fade to white on the 1993 frames.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

#include "parts/parts.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"
#include "scene/bloom.hpp"
#include "scene/glow_billboards.hpp"
#include "scene/screen_effects.hpp"
#include "scene/visu_meshes.hpp"
#include "scene/visu_scene.hpp"

namespace {

using xodk::math::Vector3;

// The 1993 explosion began 2.811 seconds into the part (the music's sync point 10), measured on the 1993 demo; its
// frames came every 4 VGA frames.
constexpr double EXPLOSION_START = 2.811;
constexpr double FRAME_SECONDS = 4.0 / demo::VGA_HZ;
// The part begins this far into the soundtrack (demo/timeline.cpp).
constexpr double PAM_START = 101.3171;

// The 1993 palette's blend toward white per explosion frame, in 64ths: the flash, then the fade at the end.
constexpr std::array<int, 46> WHITE_FADE = {63, 32, 16, 8, 4, 2, 1, 0, 0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
                                            0,  0,  0,  0, 0, 0, 0, 1, 2, 4, 6, 9, 14, 20, 28, 37, 46, 56, 63, 63, 63, 63, 63};

// Where it happens, in the landscape's world.
// U2A's camera, which the explosion is seen through: world to eye, and the tangent of its horizontal half angle.
xodk::math::Matrix4 cameraView;
float cameraTangent = 1.0f;
Vector3 blast;       // the fireball's centre
Vector3 blastAhead;  // level, from the camera toward it
float blastDistance = 0.0f;
bool ready = false;

GLuint glowTexture = 0;
GLuint smokeTexture = 0;
GLuint sparkTexture = 0;
GLuint ringTexture = 0;

// --- Noise for the textures

uint32_t Hash(uint32_t x, uint32_t y)
{
    uint32_t value = x * 374761393u + y * 668265263u;
    value = (value ^ (value >> 13)) * 1274126177u;
    return value ^ (value >> 16);
}

float Random(uint32_t x, uint32_t y)
{
    return static_cast<float>(Hash(x, y) & 0xffffff) / 16777215.0f;
}

// Value noise that repeats every period cells across (x) and down (y).
float TilingNoise(float x, float y, int periodX, int periodY)
{
    float floorX = std::floor(x);
    float floorY = std::floor(y);
    auto cellX = static_cast<int>(floorX);
    auto cellY = static_cast<int>(floorY);
    float shareX = x - floorX;
    float shareY = y - floorY;
    shareX = shareX * shareX * (3.0f - 2.0f * shareX);
    shareY = shareY * shareY * (3.0f - 2.0f * shareY);
    auto corner = [&](int offsetX, int offsetY) {
        int wrappedX = ((cellX + offsetX) % periodX + periodX) % periodX;
        int wrappedY = ((cellY + offsetY) % periodY + periodY) % periodY;
        return Random(static_cast<uint32_t>(wrappedX), static_cast<uint32_t>(wrappedY) + 977u * static_cast<uint32_t>(periodX));
    };
    float top = corner(0, 0) + (corner(1, 0) - corner(0, 0)) * shareX;
    float bottom = corner(0, 1) + (corner(1, 1) - corner(0, 1)) * shareX;
    return top + (bottom - top) * shareY;
}

// The shockwave's cloud: turbulence that wraps around the ring (across) and streaks outward, its alpha the density.
void BuildRingTexture()
{
    constexpr int WIDTH = 256;
    constexpr int HEIGHT = 64;
    std::vector<uint8_t> texels(WIDTH * HEIGHT * 2);
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            float sum = 0.0f;
            float weight = 0.5f;
            int periodX = 16;
            int periodY = 4;
            for (int octave = 0; octave < 5; octave++) {
                float u = static_cast<float>(x) * static_cast<float>(periodX) / WIDTH;
                float v = static_cast<float>(y) * static_cast<float>(periodY) / HEIGHT;
                sum += TilingNoise(u, v, periodX, periodY) * weight;
                weight *= 0.5f;
                periodX *= 2;
                periodY *= 2;
            }
            float density = std::clamp((sum - 0.25f) * 1.8f, 0.0f, 1.0f);
            uint8_t *texel = &texels[static_cast<size_t>((y * WIDTH + x) * 2)];
            texel[0] = static_cast<uint8_t>(170.0f + 85.0f * density);
            texel[1] = static_cast<uint8_t>(density * 255.0f);
        }
    }
    glGenTextures(1, &ringTexture);
    glBindTexture(GL_TEXTURE_2D, ringTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, WIDTH, HEIGHT, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
}

// --- The timing

// The white over the screen at explosion time (seconds since the flash): the 1993 fade table, blended between frames.
float WhiteAt(double explosion)
{
    if (explosion < 0.0)
        return 0.0f;
    double frame = explosion / FRAME_SECONDS;
    auto whole = static_cast<size_t>(frame);
    if (whole + 1 >= WHITE_FADE.size())
        return 1.0f;
    auto share = static_cast<float>(frame - static_cast<double>(whole));
    // The flash drops at once frame by frame, as the palette did; the fade at the end rises smoothly.
    if (whole < 8)
        return static_cast<float>(WHITE_FADE[whole]) / 64.0f;
    float from = static_cast<float>(WHITE_FADE[whole]) / 64.0f;
    float to = static_cast<float>(WHITE_FADE[whole + 1]) / 64.0f;
    return from + (to - from) * share;
}

// The shockwave's radius: slow at first, then rushing toward the camera and past it as the fade to white ends, as
// the 1993 band grew (across a third of the screen 0.6 seconds in, all of it at 1.2).
float RingRadius(float explosion)
{
    return 42000.0f * std::pow(std::max(explosion, 0.0f) / 0.59f, 1.84f);
}

// --- The fireball, smoke and sparks

constexpr int SPARKS = 140;
constexpr int PUFFS = 26;
constexpr int FLAMES = 18;

std::vector<scene::Glow> glows;
std::vector<scene::Glow> smoke;

struct SparkVertex {
    float position[3];
    float colour[4];
};

std::vector<SparkVertex> sparkHeads;
std::vector<SparkVertex> sparkTrails;

// A direction from two random numbers, uniform over the sphere, flattened toward the ring's plane as the blast was.
Vector3 RandomDirection(uint32_t index, uint32_t salt, float flatten)
{
    float height = Random(index, salt) * 2.0f - 1.0f;
    float angle = Random(index, salt + 1) * 2.0f * std::numbers::pi_v<float>;
    float across = std::sqrt(std::max(1.0f - height * height, 0.0f));
    return Vector3{across * std::cos(angle), across * std::sin(angle), height * flatten};
}

// The fireball: white-hot flames swelling and cooling to orange and red, a wide halo, and the smoke rolling round it.
void AddFireball(float explosion)
{
    float swell = 1.0f - std::exp(-explosion * 2.2f);
    float heat = std::exp(-explosion * 1.1f);
    float size = 7000.0f + 26000.0f * swell;
    for (int flame = 0; flame < FLAMES; flame++) {
        auto index = static_cast<uint32_t>(flame);
        Vector3 direction = RandomDirection(index, 11u, 0.8f);
        float reach = size * (0.25f + 0.55f * Random(index, 13u)) * swell;
        Vector3 position = blast + direction * reach;
        float flicker = 0.85f + 0.15f * std::sin(explosion * (9.0f + 5.0f * Random(index, 14u)) + static_cast<float>(flame));
        float flameSize = size * (0.45f + 0.35f * Random(index, 15u));
        // White to yellow to orange to dull red as it cools.
        float red = 1.0f;
        float green = 0.35f + 0.6f * heat;
        float blue = 0.1f + 0.75f * heat * heat;
        float spin = Random(index, 16u) * 6.28f + explosion * (Random(index, 17u) - 0.5f);
        glows.push_back(scene::Glow{position, flameSize, red * flicker, green * flicker, blue * flicker, 0.55f * (0.35f + 0.65f * heat), spin});
    }
    // The white core, then the halo glaring around it.
    glows.push_back(scene::Glow{blast, size * 0.55f, 1.0f, 0.95f, 0.85f, std::min(1.0f, 0.3f + heat), 0.0f});
    glows.push_back(scene::Glow{blast, size * 3.2f, 1.0f, 0.55f, 0.25f, 0.35f * (0.4f + 0.6f * heat), 0.0f});
}

void AddSmoke(float explosion)
{
    float swell = 1.0f - std::exp(-explosion * 1.3f);
    for (int puff = 0; puff < PUFFS; puff++) {
        auto index = static_cast<uint32_t>(puff);
        Vector3 direction = RandomDirection(index, 21u, 0.55f);
        float reach = 30000.0f * swell * (0.5f + 0.7f * Random(index, 22u));
        // Smoke rises as it rolls out.
        Vector3 position = blast + direction * reach + Vector3{0.0f, 0.0f, 6000.0f * explosion * Random(index, 23u)};
        float size = (9000.0f + 16000.0f * swell) * (0.6f + 0.6f * Random(index, 24u));
        // Lit orange from the fire inside, darker and greyer as it cools.
        float glow = std::exp(-explosion * 1.4f);
        float grey = 0.18f + 0.1f * Random(index, 25u);
        float spin = Random(index, 26u) * 6.28f + explosion * 0.3f * (Random(index, 27u) - 0.5f);
        float alpha = std::min(1.0f, explosion * 3.0f) * 0.75f;
        smoke.push_back(scene::Glow{position, size, grey + 0.75f * glow, grey * 0.9f + 0.35f * glow, grey + 0.08f * glow, alpha, spin});
    }
}

// The sparks and debris: thrown out fast, slowed by the air, falling, cooling from white to red.
void BuildSparks(float explosion, const xodk::math::Matrix4 &view)
{
    sparkHeads.clear();
    sparkTrails.clear();
    for (int spark = 0; spark < SPARKS; spark++) {
        auto index = static_cast<uint32_t>(spark);
        float launch = 0.05f * Random(index, 31u);
        float age = explosion - launch;
        if (age <= 0.0f)
            continue;
        Vector3 direction = RandomDirection(index, 32u, 0.35f);
        float speed = 30000.0f + 150000.0f * Random(index, 33u) * Random(index, 34u);
        // Drag: the distance covered approaches speed / drag.
        constexpr float DRAG = 1.3f;
        auto travelled = [&](float time) {
            return speed * (1.0f - std::exp(-DRAG * time)) / DRAG;
        };
        auto fall = [&](float time) {
            return Vector3{0.0f, 0.0f, -3000.0f * time * time};
        };
        Vector3 head = blast + direction * travelled(age) + fall(age);
        float trailAge = std::max(age - 0.06f, 0.0f);
        Vector3 tail = blast + direction * travelled(trailAge) + fall(trailAge);
        float heat = std::exp(-age * 1.6f);
        float fade = std::clamp(1.8f - age, 0.0f, 1.0f);
        float colour[4] = {1.0f, 0.45f + 0.55f * heat, 0.15f + 0.8f * heat * heat, fade};
        Vector3 eyeHead = xodk::math::TransformPoint(view, head);
        Vector3 eyeTail = xodk::math::TransformPoint(view, tail);
        sparkHeads.push_back(SparkVertex{{eyeHead.x, eyeHead.y, eyeHead.z}, {colour[0], colour[1], colour[2], colour[3]}});
        sparkTrails.push_back(SparkVertex{{eyeHead.x, eyeHead.y, eyeHead.z}, {colour[0], colour[1], colour[2], colour[3] * 0.8f}});
        sparkTrails.push_back(SparkVertex{{eyeTail.x, eyeTail.y, eyeTail.z}, {colour[0], colour[1] * 0.5f, colour[2] * 0.3f, 0.0f}});
    }
}

void DrawSparkVertices(const std::vector<SparkVertex> &vertices, GLenum mode)
{
    if (vertices.empty())
        return;
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(SparkVertex), vertices.data()->position);
    glColorPointer(4, GL_FLOAT, sizeof(SparkVertex), vertices.data()->colour);
    glDrawArrays(mode, 0, static_cast<GLsizei>(vertices.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

// The sparks; pixels the size of a pixel on the screen (smaller in the bloom's small target).
void DrawSparks(float pixels)
{
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glShadeModel(GL_SMOOTH);
    glLineWidth(std::max(2.0f * pixels, 1.0f));
    DrawSparkVertices(sparkTrails, GL_LINES);
    render::BeginDots(sparkTexture, blastDistance * pixels);
    glPointSize(6.0f);
    DrawSparkVertices(sparkHeads, GL_POINTS);
    render::EndDots();
    glPopMatrix();
}

// --- The shockwave

constexpr int RING_SEGMENTS = 64;
constexpr int RING_BANDS = 4;
constexpr int RING_LAYERS = 5;  // of cloud, under the front

// The ring's grid: RING_SEGMENTS + 1 corners around (the last on the first, its texture one repeat on) by RING_BANDS + 1
// out, each layer's corners one after the other.
constexpr int RING_CORNERS = (RING_SEGMENTS + 1) * (RING_BANDS + 1);

struct RingVertex {
    float position[3];
    float coordinates[2];
    float colour[4];
};

std::vector<RingVertex> ringVertices;   // the layers of cloud
std::vector<RingVertex> frontVertices;  // the front

// Worked out once: the corners' directions around the ring, the cloud's density across it (thin at the inner edge,
// densest just inside the front, gone past it), and the quads' corners in one layer's grid.
float ringCosines[RING_SEGMENTS + 1];
float ringSines[RING_SEGMENTS + 1];
float ringDensities[RING_BANDS + 1];
std::vector<uint16_t> ringIndices;

void PrepareRingGrid()
{
    for (int segment = 0; segment <= RING_SEGMENTS; segment++) {
        float angle = static_cast<float>(segment) / RING_SEGMENTS * 2.0f * std::numbers::pi_v<float>;
        ringCosines[segment] = std::cos(angle);
        ringSines[segment] = std::sin(angle);
    }
    for (int band = 0; band <= RING_BANDS; band++) {
        float across = static_cast<float>(band) / RING_BANDS;
        ringDensities[band] = std::pow(across, 1.5f) * (1.0f - std::pow(across, 8.0f));
    }
}

// The quads of layers layers of the grid.
void MakeRingIndices(int layers)
{
    ringIndices.clear();
    for (int layer = 0; layer < layers; layer++) {
        int first = layer * RING_CORNERS;
        for (int band = 0; band < RING_BANDS; band++) {
            for (int segment = 0; segment < RING_SEGMENTS; segment++) {
                int corner = first + band * (RING_SEGMENTS + 1) + segment;
                for (int index : {corner, corner + 1, corner + RING_SEGMENTS + 2, corner + RING_SEGMENTS + 1})
                    ringIndices.push_back(static_cast<uint16_t>(index));
            }
        }
    }
}

// One layer of the ring onto vertices: a flat annulus at height offset over the blast, from inner to outer radius, its
// cloud turned by turn (a share of a full turn) and its colours from the inner edge's to the front's.
void BuildRingLayer(float inner, float outer, float height, float turn, const float *innerColour, const float *frontColour, float alpha,
                    std::vector<RingVertex> &vertices)
{
    for (int band = 0; band <= RING_BANDS; band++) {
        float across = static_cast<float>(band) / RING_BANDS;
        float radius = inner + (outer - inner) * across;
        RingVertex vertex;
        for (int channel = 0; channel < 3; channel++)
            vertex.colour[channel] = innerColour[channel] + (frontColour[channel] - innerColour[channel]) * across;
        vertex.colour[3] = alpha * ringDensities[band] * 1.6f;
        vertex.coordinates[1] = across * 1.5f + turn * 0.3f;
        for (int segment = 0; segment <= RING_SEGMENTS; segment++) {
            float cosine = ringCosines[segment];
            float sine = ringSines[segment];
            vertex.position[0] = blast.x + radius * cosine;
            vertex.position[1] = blast.y + radius * sine;
            // The ring leans a little toward the camera, its near side lower, so it is seen as a flat ellipse.
            float ahead = (cosine * blastAhead.x + sine * blastAhead.y) * radius;
            vertex.position[2] = blast.z + height + ahead * 0.07f;
            vertex.coordinates[0] = static_cast<float>(segment) / RING_SEGMENTS * 6.0f + turn;
            vertices.push_back(vertex);
        }
    }
}

void DrawRingVertices(const std::vector<RingVertex> &vertices, bool additive)
{
    if (vertices.empty())
        return;
    auto layers = static_cast<GLsizei>(vertices.size() / RING_CORNERS);
    glBindTexture(GL_TEXTURE_2D, ringTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    scene::BlendGlows(additive);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(RingVertex), vertices.data()->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(RingVertex), vertices.data()->coordinates);
    glColorPointer(4, GL_FLOAT, sizeof(RingVertex), vertices.data()->colour);
    glDrawRangeElements(GL_QUADS, 0, static_cast<GLuint>(vertices.size() - 1), layers * RING_SEGMENTS * RING_BANDS * 4, GL_UNSIGNED_SHORT,
                        ringIndices.data());
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_TEXTURE_2D);
}

// The ring: layers of cloud stacked over each other, thickening as it grows (the lowest drawn first), lit warm by the
// fire near the middle; then its glowing front, added over them.
void BuildShockwave(float explosion)
{
    ringVertices.clear();
    frontVertices.clear();
    if (explosion <= 0.05f)
        return;
    float radius = RingRadius(explosion);
    float thickness = radius * (0.03f + 0.03f * explosion * explosion);
    float fireLight = std::exp(-explosion * 0.9f);
    const float inner[3] = {0.35f + 0.5f * fireLight, 0.33f + 0.2f * fireLight, 0.42f};
    const float outer[3] = {0.62f, 0.7f, 0.92f};
    float appear = std::min(1.0f, explosion * 4.0f);
    for (int layer = 0; layer < RING_LAYERS; layer++) {
        float offset = (static_cast<float>(layer) / (RING_LAYERS - 1) * 2.0f - 1.0f) * thickness;
        float middle = 1.0f - std::fabs(static_cast<float>(layer) / (RING_LAYERS - 1) * 2.0f - 1.0f) * 0.5f;
        float turn = explosion * (0.02f + 0.012f * static_cast<float>(layer)) + static_cast<float>(layer) * 0.37f;
        BuildRingLayer(radius * 0.3f, radius, offset, turn, inner, outer, 0.72f * appear * middle, ringVertices);
    }
    // The front: a thin band burning blue-white, fading as the shock spends itself.
    float frontGlow = 0.9f * std::exp(-explosion * 0.6f) * appear;
    const float frontInner[3] = {0.5f, 0.6f, 1.0f};
    const float frontOuter[3] = {0.85f, 0.9f, 1.0f};
    BuildRingLayer(radius * 0.82f, radius * 1.02f, 0.0f, explosion * 0.05f, frontInner, frontOuter, frontGlow, frontVertices);
}

void DrawShockwave()
{
    DrawRingVertices(ringVertices, false);
    DrawRingVertices(frontVertices, true);
}

// --- The glare

// A long horizontal streak through the fireball and a wide halo, as a lens sees a blinding light.
void DrawGlare(float explosion, const xodk::math::Matrix4 &view)
{
    float heat = std::exp(-explosion * 1.3f);
    Vector3 centre = xodk::math::TransformPoint(view, blast);
    float length = -centre.z * 0.9f;
    float height = length * 0.012f;
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glBindTexture(GL_TEXTURE_2D, glowTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    for (int streak = 0; streak < 2; streak++) {
        float scale = streak == 0 ? 1.0f : 0.45f;
        glColor4f(0.55f, 0.7f, 1.0f, (0.25f + 0.6f * heat) * (streak == 0 ? 0.7f : 1.0f));
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 0.0f);
        glVertex3f(centre.x - length * scale, centre.y - height, centre.z);
        glTexCoord2f(1.0f, 0.0f);
        glVertex3f(centre.x + length * scale, centre.y - height, centre.z);
        glTexCoord2f(1.0f, 1.0f);
        glVertex3f(centre.x + length * scale, centre.y + height, centre.z);
        glTexCoord2f(0.0f, 1.0f);
        glVertex3f(centre.x - length * scale, centre.y + height, centre.z);
        glEnd();
    }
    glDisable(GL_TEXTURE_2D);
    glPopMatrix();
}

// --- The blast's light on the land

// Where the blast is on the 1280 x 720 screen.
xodk::math::Vector2 BlastOnScreen(const xodk::math::Matrix4 &view)
{
    Vector3 seen = xodk::math::TransformPoint(view, blast);
    float across = cameraTangent;
    float down = across * 720.0f / 1280.0f;
    float depth = std::max(-seen.z, 1.0f);
    return xodk::math::Vector2{640.0f * (1.0f + seen.x / depth / across), 360.0f * (1.0f - seen.y / depth / down)};
}

// The flash on the land, strength 0 to about 2.7: a warm light washed over the land below the blast, strongest under
// it, and a pool of light on the land straight below, added over the backdrop.
void DrawLightOnLand(const xodk::math::Matrix4 &view, float strength)
{
    if (strength <= 0.0f)
        return;
    xodk::math::Vector2 point = BlastOnScreen(view);
    float land = std::max(point.y + 90.0f, 470.0f);
    // In the viewport drawn into (the screen's, or the bloom's small target).
    GLint viewport[4] = {};
    glGetIntegerv(GL_VIEWPORT, viewport);
    render::BeginScreenSpace();
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    float wash = std::min(strength * 0.22f, 0.5f);
    glBegin(GL_QUADS);
    glColor4f(1.0f, 0.55f, 0.28f, 0.0f);
    glVertex2f(0.0f, point.y - 140.0f);
    glVertex2f(1280.0f, point.y - 140.0f);
    glColor4f(1.0f, 0.6f, 0.32f, wash);
    glVertex2f(1280.0f, land);
    glVertex2f(0.0f, land);
    glColor4f(1.0f, 0.6f, 0.32f, wash);
    glVertex2f(0.0f, land);
    glVertex2f(1280.0f, land);
    glColor4f(1.0f, 0.55f, 0.3f, wash * 0.45f);
    glVertex2f(1280.0f, 720.0f);
    glVertex2f(0.0f, 720.0f);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, glowTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    float width = 520.0f + 260.0f * strength;
    float height = 70.0f + 40.0f * strength;
    glColor4f(1.0f, 0.62f, 0.34f, std::min(strength * 0.5f, 1.0f));
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(point.x - width, land - height);
    glTexCoord2f(1.0f, 0.0f);
    glVertex2f(point.x + width, land - height);
    glTexCoord2f(1.0f, 1.0f);
    glVertex2f(point.x + width, land + height);
    glTexCoord2f(0.0f, 1.0f);
    glVertex2f(point.x - width, land + height);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

// --- Before the blast

// The mothership's engines, a faint blue point where it vanished, until it goes up.
void DrawDistantEngines(double seconds, const xodk::math::Matrix4 &view)
{
    float pulse = 0.8f + 0.2f * std::sin(static_cast<float>(seconds) * 7.0f);
    glows.clear();
    glows.push_back(scene::Glow{blast, blastDistance * 0.004f, 0.6f, 0.75f, 1.0f, 0.9f * pulse, 0.0f});
    glows.push_back(scene::Glow{blast, blastDistance * 0.012f, 0.4f, 0.5f, 1.0f, 0.25f * pulse, 0.0f});
    glDisable(GL_DEPTH_TEST);
    scene::DrawGlows(glows, view, glowTexture, true, 0.0f);
}

// --- Where it happens

// Where the mothership was last seen in U2A's scene: the middle of its shape at its last pose while shown.
Vector3 FindExit(const scene::VisuScene &flight)
{
    int mothership = -1;
    for (size_t object = 1; object < flight.shapeOfObject.size(); object++) {
        if (flight.shapes[static_cast<size_t>(flight.shapeOfObject[object])].name == "Sippi")
            mothership = static_cast<int>(object);
    }
    if (mothership < 0)
        return Vector3{0.0f, 0.0f, 0.0f};
    const scene::VisuShape &shape = flight.shapes[static_cast<size_t>(flight.shapeOfObject[static_cast<size_t>(mothership)])];
    Vector3 middle{0.0f, 0.0f, 0.0f};
    for (const scene::VisuCorner &corner : shape.corners)
        middle = middle + Vector3{corner.position[0], corner.position[1], corner.position[2]};
    middle = middle / static_cast<float>(std::max<size_t>(shape.corners.size(), 1));
    scene::VisuAnimation animation;
    animation.Start(flight);
    scene::VisuPose last{};
    while (animation.Step()) {
        if (animation.poses[static_cast<size_t>(mothership)].visible)
            last = animation.poses[static_cast<size_t>(mothership)];
    }
    return xodk::math::TransformPoint(scene::PoseTransform(last), middle);
}

// --- The layer

// The ring, smoke and fire are drawn at half the screen's size into a layer of their own, then put over the picture in
// one pass: soft as they are, they look the same, and at the end, when the ring sweeps over the camera, their many
// blended layers over the whole screen cost the 1.6 18 ms a frame at full size.
constexpr int LAYER_WIDTH = 640;
constexpr int LAYER_HEIGHT = 360;

GLuint layerTexture = 0;
GLuint layerFramebuffer = 0;

// How much of the layer's width and height is drawn into: all of it, or half once the fade to white has begun, which
// hides the detail a quarter of the pixels lose when the ring fills the screen.
float layerShare = 1.0f;

void CreateLayer()
{
    glGenTextures(1, &layerTexture);
    glBindTexture(GL_TEXTURE_2D, layerTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, LAYER_WIDTH, LAYER_HEIGHT, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffersEXT(1, &layerFramebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, layerFramebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, layerTexture, 0);
    if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT) {
        xodk::debug::output::Print("PAM: no layer, the blast drawn at full size\n");
        glDeleteFramebuffersEXT(1, &layerFramebuffer);
        glDeleteTextures(1, &layerTexture);
        layerFramebuffer = 0;
        layerTexture = 0;
    }
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
}

void DestroyLayer()
{
    glDeleteFramebuffersEXT(1, &layerFramebuffer);
    glDeleteTextures(1, &layerTexture);
    layerFramebuffer = 0;
    layerTexture = 0;
}

// Points drawing at the layer, clear (nothing drawn, all of the picture showing through).
void BeginLayer()
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, layerFramebuffer);
    glViewport(0, 0, static_cast<GLsizei>(LAYER_WIDTH * layerShare), static_cast<GLsizei>(LAYER_HEIGHT * layerShare));
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    scene::BlendIntoLayer(true);
}

// Points drawing back at the screen and puts the layer over it: its colour added, the screen kept by its alpha.
void PutLayerOver()
{
    scene::BlendIntoLayer(false);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    render::BeginScreenSpace();
    glBindTexture(GL_TEXTURE_2D, layerTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    float share = layerShare;
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, share);
    glVertex2f(0.0f, 0.0f);
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(0.0f, 720.0f);
    glTexCoord2f(share, 0.0f);
    glVertex2f(1280.0f, 720.0f);
    glTexCoord2f(share, share);
    glVertex2f(1280.0f, 0.0f);
    glEnd();
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

// --- The frame

// A pixel of the bloom's small target across, in the screen's pixels.
constexpr float BLOOM_PIXELS = 256.0f / 1280.0f;

// The light on the land and the blast (or before it, the engines), built for the frame; pixels the size of a pixel of
// the target drawn into, in the screen's; layered: its ring, smoke and fire through the layer (on the screen only).
void DrawBlast(double seconds, float explosion, float flash, float pixels, bool layered)
{
    const xodk::math::Matrix4 &view = cameraView;
    DrawLightOnLand(view, flash);
    scene::LoadScreenProjection(cameraTangent, 1000.0f, 2000000.0f);
    glLoadMatrixf(view.Data());
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    if (explosion <= 0.0f) {
        DrawDistantEngines(seconds, view);
        return;
    }
    layered = layered && layerFramebuffer != 0;
    if (layered)
        BeginLayer();
    DrawShockwave();
    scene::DrawGlows(smoke, view, smokeTexture, false, 0.0f);
    scene::DrawGlows(glows, view, glowTexture, true, 0.0f);
    if (layered) {
        PutLayerOver();
        scene::LoadScreenProjection(cameraTangent, 1000.0f, 2000000.0f);
        glLoadMatrixf(view.Data());
    }
    DrawSparks(pixels);
    DrawGlare(explosion, view);
}

}  // namespace

namespace parts {

void StartExplosion()
{
    // U2A's camera, and where its mothership was last seen.
    scene::VisuScene flight;
    ready = scene::LoadVisuScene("U2A", flight);
    if (!ready) {
        xodk::debug::output::Print("PAM: the 1993 scene is missing\n");
        return;
    }
    scene::VisuPlayback playback;
    playback.Start(flight);
    cameraView = playback.Transform(0);
    cameraTangent = playback.HorizontalTangent();
    Vector3 vanished = FindExit(flight);
    parts::PrepareNightBackdrop();
    xodk::math::Matrix4 camera = xodk::math::Invert(cameraView);
    Vector3 eye{camera.columns[3].x, camera.columns[3].y, camera.columns[3].z};
    blastAhead = xodk::math::Normalize(Vector3{-camera.columns[2].x, -camera.columns[2].y, 0.0f});
    // On the screen where the mothership vanished at the end of U2A, nearer (where the land's haze leaves it bright).
    blastDistance = 300000.0f;
    blast = eye + xodk::math::Normalize(vanished - eye) * blastDistance;
    if (!scene::CreateLightBloom())
        xodk::debug::output::Print("PAM: no bloom\n");
    glowTexture = scene::MakeGlowTexture(64);
    smokeTexture = scene::MakeSmokeTexture(64);
    sparkTexture = render::MakeSoftDotTexture(16);
    BuildRingTexture();
    CreateLayer();
    PrepareRingGrid();
    MakeRingIndices(RING_LAYERS);
}

void DrawExplosion(const demo::PartTime &time)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    if (!ready) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }
    auto explosion = static_cast<float>(time.seconds - EXPLOSION_START);
    float white = WhiteAt(explosion);
    if (white >= 1.0f) {
        // All white: nothing under it shows.
        glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }
    float flash = 0.0f;
    if (explosion > 0.0f) {
        flash = 2.2f * std::exp(-explosion * 2.5f) + 0.5f * std::exp(-explosion * 0.5f);
        BuildShockwave(explosion);
        smoke.clear();
        AddSmoke(explosion);
        glows.clear();
        AddFireball(explosion);
        BuildSparks(explosion, cameraView);
    }
    // First small, for the bloom: its glow is laid on with the backdrop (ALKU's: its clock counts from ALKU's start, the
    // soundtrack's), under the blast, which dims it only where smoke or cloud stands in front.
    scene::BeginBloomLight();
    parts::DrawNightBackdrop(time.seconds + PAM_START, false);
    DrawBlast(time.seconds, explosion, flash, BLOOM_PIXELS, false);
    scene::MakeBloomLight(0.45f, 1.0f);
    // No clear: the backdrop covers the screen, and nothing here tests depth.
    parts::DrawNightBackdrop(time.seconds + PAM_START, true);
    scene::AddBloomLight();
    layerShare = white > 0.3f ? 0.5f : 1.0f;
    DrawBlast(time.seconds, explosion, flash, 1.0f, true);
    glEnable(GL_DEPTH_TEST);
    scene::DrawScreenTint(1.0f, 1.0f, 1.0f, white);
}

void StopExplosion()
{
    parts::ReleaseNightBackdrop();
    scene::DestroyBloom();
    glDeleteTextures(1, &glowTexture);
    glDeleteTextures(1, &smokeTexture);
    glDeleteTextures(1, &sparkTexture);
    glDeleteTextures(1, &ringTexture);
    DestroyLayer();
    glowTexture = 0;
    smokeTexture = 0;
    sparkTexture = 0;
    ringTexture = 0;
    ringIndices = std::vector<uint16_t>();
    ringVertices = std::vector<RingVertex>();
    frontVertices = std::vector<RingVertex>();
    ready = false;
}

}  // namespace parts
