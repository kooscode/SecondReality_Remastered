// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// JPLOGO remastered: the jelly picture. The 1993 part (PSI's JPLOGO, the port's jplogo.cpp) drops a picture of a rider
// on a white horse in from above, faster and faster, and when it lands it wobbles like jelly: its top edge falls and
// springs back, its bottom bounces on the floor, and its rows widen in the middle as it is squashed and narrow as it is
// stretched, until it settles and stays.
//
// Here the picture is the user's new painting, split at build time into depth layers (tools/jelly_layers.py): the
// stormy sky, and the rider and her horse with their matte, rim and steel. Both are drawn on a fine grid that an ARB
// vertex program moves as the 1993 part moved its picture (stretched between its top and bottom edges, its rows
// widened by the bulge, lit as a slab of jelly whose middle swells towards the viewer as it is squashed, so a sheen
// slides over it as it wobbles). Inside the picture the storm goes on: clouds roll over the sky, which the layers
// drift across at their own depths; lightning forks behind the rider and lights the clouds, her rim and her steel;
// rain falls at three depths; the wind moves her hair, the mane and the tail; a glint runs up her sword. The picture
// lands on a thunderclap that throws up spray, and the part ends on a flash that whitens the screen, where U2E starts.
// Behind the picture the same storm, blurred and dark, fills the screen. The drop, the bounces and the timing are the 1993
// part's (JP.C's spring), measured on it (the port's headless build).

#include <GL/gl.h>
#include <GL/glext.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>
#include <xodk.hpp>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/frame_handover.hpp"
#include "render/noise.hpp"
#include "render/raw_art.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr float PI = std::numbers::pi_v<float>;
constexpr float TAU = 2.0f * PI;

// The part's length in seconds (demo/timeline.cpp).
constexpr float PART_SECONDS = 11.2147f;

// How far down the thunderclap shakes everything this frame, in pixels.
float shakeDown = 0.0f;

// render::BeginScreenSpace's projection, moved by the shake.
void BeginScreen()
{
    render::BeginScreenSpace();
    glTranslatef(0.0f, shakeDown, 0.0f);
}

// Smooth 0 to 1 as value goes from start to end.
float Ease(float value, float start, float end)
{
    float share = std::clamp((value - start) / (end - start), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

// A number 0 to 1 fixed by item and which: where a drop starts, how near it is, a bolt's turns.
float FixedRandom(int item, int which)
{
    uint32_t value = static_cast<uint32_t>(item) * 2654435761u + static_cast<uint32_t>(which) * 40503u + 977u;
    value ^= value >> 15;
    value *= 2246822519u;
    value ^= value >> 13;
    value *= 3266489917u;
    value ^= value >> 16;
    return static_cast<float>(value & 0xFFFF) / 65535.0f;
}

// --- The 1993 script

// Seconds into the part: the picture starts to drop at DROP_START and lands about 82 ticks later; the jelly starts at
// JELLY_START and settles within JELLY_TICKS ticks. The picture's edges are in 16ths of the 1993 screen's 400 rows. The
// drop comes DROP_DELAY later than in 1993, so the storm shows alone a moment first, 3DSINFLD having dissolved into it
// (the user's wish).
constexpr double DROP_DELAY = 0.6;
constexpr double DROP_START = 0.028 + DROP_DELAY;
constexpr double JELLY_START = 1.261 + DROP_DELAY;
constexpr int JELLY_TICKS = 511;
constexpr int SCREEN_ROWS = 400;
constexpr int EDGE_UNITS = 16 * SCREEN_ROWS;

// How far above its place the picture is while it drops, in the 1993 rows: it starts a screen above and falls 64/64 of
// a row in its first tick, 6/64 more each tick after (JP.C's scroll).
double DropRowsAt(double seconds)
{
    double ticks = std::max((seconds - DROP_START) * demo::VGA_HZ, 0.0);
    double fallen = 64.0 * ticks + 3.0 * ticks * (ticks - 1.0);
    return std::max(SCREEN_ROWS * 64.0 - fallen, 0.0) / 64.0;
}

// The jelly's top and bottom edges at each tick (JP.C's spring, run once): the bottom falls under gravity and bounces
// off the floor, losing speed; the top is pulled towards a picture's height above it, its swing damped each time it
// passes; after 90 steps the bottom is pinned to the floor. Each step is four ticks, between which the edges move
// evenly.
std::array<int, JELLY_TICKS + 2> jellyTops;
std::array<int, JELLY_TICKS + 2> jellyBottoms;

void RunJellySpring()
{
    constexpr int steps = 200;
    std::array<int, steps + 1> tops{};
    std::array<int, steps + 1> bottoms{};
    int top = 0;
    int topSpeed = 500;
    int bottom = (SCREEN_ROWS - 1) * 16;
    int bottomSpeed = 500;
    int bounce = 1;
    int stretch = 0;
    bool halted = false;
    for (int step = 0; step < steps; step++) {
        if (!halted) {
            top += topSpeed;
            bottom += bottomSpeed;
            bottomSpeed += 16;
            if (bottom > EDGE_UNITS) {
                bottom -= bottomSpeed;
                bottomSpeed = -bottomSpeed * bounce / 8;
                if (bounce < 4)
                    bounce += 3;
            }
            topSpeed += 16;
            int lastStretch = stretch;
            stretch = static_cast<int16_t>(bottom - top - EDGE_UNITS);
            if ((stretch < 0) != (lastStretch < 0))
                topSpeed = topSpeed * 7 / 8;
            topSpeed += stretch / 8;
            bottomSpeed -= stretch / 8;
        }
        if (step > 90) {
            if (bottom >= (SCREEN_ROWS - 1) * 16) {
                bottom = EDGE_UNITS;
                halted = true;
            } else {
                bottomSpeed = 8;
            }
            top = bottom - EDGE_UNITS;
        }
        tops[static_cast<size_t>(step)] = top;
        bottoms[static_cast<size_t>(step)] = bottom;
    }
    tops[steps] = tops[steps - 1];
    bottoms[steps] = bottoms[steps - 1];
    for (int tick = 0; tick < JELLY_TICKS + 2; tick++) {
        int step = tick / 4;
        int share = tick & 3;
        jellyTops[static_cast<size_t>(tick)] = (tops[static_cast<size_t>(step)] * (4 - share) + tops[static_cast<size_t>(step) + 1] * share) / 4;
        jellyBottoms[static_cast<size_t>(tick)] = (bottoms[static_cast<size_t>(step)] * (4 - share) + bottoms[static_cast<size_t>(step) + 1] * share) / 4;
    }
}

// The picture's edges at a moment, as shares of its height (0 at its resting top, 1 at its resting bottom).
struct Edges {
    float top;
    float bottom;
};

Edges EdgesAt(double seconds)
{
    if (seconds < JELLY_START) {
        auto drop = static_cast<float>(DropRowsAt(seconds) / SCREEN_ROWS);
        return Edges{-drop, 1.0f - drop};
    }
    double ticks = std::min((seconds - JELLY_START) * demo::VGA_HZ, static_cast<double>(JELLY_TICKS));
    auto tick = static_cast<size_t>(ticks);
    auto share = static_cast<float>(ticks - static_cast<double>(tick));
    float top = static_cast<float>(jellyTops[tick]) + share * static_cast<float>(jellyTops[tick + 1] - jellyTops[tick]);
    float bottom = static_cast<float>(jellyBottoms[tick]) + share * static_cast<float>(jellyBottoms[tick + 1] - jellyBottoms[tick]);
    return Edges{top / EDGE_UNITS, bottom / EDGE_UNITS};
}

// How fast the picture drops at a moment before it lands, in shares of its height a second.
float DropSpeedAt(double seconds)
{
    double ticks = std::max((seconds - DROP_START) * demo::VGA_HZ, 0.0);
    return static_cast<float>((64.0 + 6.0 * ticks) / 64.0 * demo::VGA_HZ / SCREEN_ROWS);
}

// --- The picture

// The picture on the screen at rest: 16:9, PICTURE_HEIGHT pixels tall, centred.
constexpr float PICTURE_HEIGHT = 612.0f;
constexpr float PICTURE_WIDTH = PICTURE_HEIGHT * 16.0f / 9.0f;
constexpr float PICTURE_TOP = (SCREEN_HEIGHT - PICTURE_HEIGHT) / 2.0f;
// The 16:9 picture is wider than the 1993 one: its rows widen by this share of the 1993 bulge, so they stay on the
// screen.
constexpr float BULGE_SHARE = 0.75f;
// How far the slab swells towards the viewer for each row of the 1993 bulge, in pixels.
constexpr float SWELL_PER_BULGE = 9.0f;

// Where the picture is on the screen: its top and bottom edges in pixels, how much wider its middle row is (a share of
// its half width), and how far the slab swells.
struct Frame {
    float top;
    float bottom;
    float bulge;
    float swell;
};

// The 1993 bulge is 4 x (400 - height) / 8 of its 184 columns at the middle row.
Frame FrameOf(const Edges &edges)
{
    float squash = SCREEN_ROWS * (1.0f - (edges.bottom - edges.top)) / 8.0f;
    return Frame{PICTURE_TOP + edges.top * PICTURE_HEIGHT, PICTURE_TOP + edges.bottom * PICTURE_HEIGHT, BULGE_SHARE * 4.0f * squash / 184.0f,
                 SWELL_PER_BULGE * squash};
}

// The layers' art, read on a thread of its own (started by the part before: it takes a good part of a second) and
// made textures when the part starts.
constexpr int FRONT_SIZE = 1024;
constexpr int BACK_WIDTH = 1024;
constexpr int BACK_HEIGHT = 512;
constexpr int BACKDROP_WIDTH = 128;
constexpr int BACKDROP_HEIGHT = 64;
// The blade's middle line from the guard to the tip, the glint's path (JP_BLADE.BIN): points across and down in the
// whole picture's coordinates, as tools/jelly_layers.py measured the blade for the matte.
constexpr int BLADE_POINTS = 16;
std::array<float, BLADE_POINTS * 2> bladePath{};
// The grid the picture is drawn on, and the wind's weights at its vertices (JP_WIND.BIN).
constexpr int GRID_COLUMNS = 64;
constexpr int GRID_ROWS = 48;
constexpr int GRID_VERTICES = (GRID_COLUMNS + 1) * (GRID_ROWS + 1);

// The art, read (and its DXT layers compressed) by the preparation's worker (demo/preparation.hpp) ahead of the part.
struct Art {
    render::RawArtTexels front;     // JP_FRONT.RGBA: the rider and her horse, alpha their matte
    render::RawArtTexels back;      // JP_BACK.RGB: the sky
    render::RawArtTexels lights;    // JP_LIGHTS.RGB: the rim in red, the steel in green
    std::vector<uint8_t> wind;      // JP_WIND.BIN
    std::vector<uint8_t> blade;     // JP_BLADE.BIN: the glint's path
    render::RawArtTexels backdrop;  // JP_BACKDROP.RGB: the whole picture blurred
};

Art art;
bool artQueued = false;
demo::preparation::Ticket artTicket = 0;

void ReadArt()
{
    art.front = render::PrepareRawArt("JP_FRONT.RGBA", FRONT_SIZE, FRONT_SIZE, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, false);
    art.back = render::PrepareRawArt("JP_BACK.RGB", BACK_WIDTH, BACK_HEIGHT, 3, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, false);
    art.lights = render::PrepareRawArt("JP_LIGHTS.RGB", BACK_WIDTH, BACK_HEIGHT, 3, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, false);
    art.wind = render::ReadRawArt("JP_WIND.BIN", static_cast<size_t>(GRID_VERTICES));
    art.blade = render::ReadRawArt("JP_BLADE.BIN", BLADE_POINTS * 2 * sizeof(float));
    art.backdrop = render::PrepareRawArt("JP_BACKDROP.RGB", BACKDROP_WIDTH, BACKDROP_HEIGHT, 3, GL_RGB8, false);
}

// The textures, 0 until made.
struct Textures {
    GLuint front = 0;
    GLuint back = 0;
    GLuint lights = 0;
    GLuint backdrop = 0;
    GLuint wideClouds = 0;
    GLuint fineClouds = 0;
    GLuint dot = 0;
    GLuint star = 0;
};

Textures textures;

// Rolling cloud: soft noise with clear gaps, tiling both ways, its contrast stretched by contrast.
GLuint MakeCloudTexture(int seed, float contrast)
{
    constexpr int SIZE = 128;
    std::vector<uint8_t> texels(static_cast<size_t>(SIZE * SIZE));
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float value = std::clamp((render::TiledNoise(x, y, SIZE, seed) - 0.38f) * contrast, 0.0f, 1.0f);
            texels[static_cast<size_t>(y * SIZE + x)] = static_cast<uint8_t>(255.0f * value);
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, SIZE, SIZE, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return texture;
}

// The glint's star: a bright core, four long thin rays and four short ones between them, white with alpha.
GLuint MakeStarTexture()
{
    constexpr int SIZE = 64;
    std::vector<uint8_t> texels(static_cast<size_t>(SIZE * SIZE * 4));
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float dx = (static_cast<float>(x) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float dy = (static_cast<float>(y) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float radius = std::sqrt(dx * dx + dy * dy);
            float fade = 1.0f - Ease(radius, 0.0f, 1.0f);
            float rays = std::exp(-std::fabs(dx) * 40.0f) + std::exp(-std::fabs(dy) * 40.0f);
            float diagonals = 0.45f * (std::exp(-std::fabs(dx - dy) * 30.0f) + std::exp(-std::fabs(dx + dy) * 30.0f)) * (1.0f - Ease(radius, 0.0f, 0.55f));
            float core = std::exp(-radius * radius * 60.0f);
            float value = std::min(1.0f, (rays + diagonals) * fade + core);
            uint8_t *texel = &texels[static_cast<size_t>((y * SIZE + x) * 4)];
            texel[0] = 255;
            texel[1] = 255;
            texel[2] = 255;
            texel[3] = static_cast<uint8_t>(255.0f * value);
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SIZE, SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    return texture;
}

// A vertex of the grid: where it is on the picture (across and down, 0 to 1), how much the wind moves it and the
// phase of its wave, and its colour (white).
struct GridVertex {
    float place[2];
    float wind[2];
    GLubyte colour[4];
};

GLuint gridBuffer = 0;            // the grid's vertices, a buffer object
std::vector<GLushort> gridStrip;  // the grid as one triangle strip

// The grid's vertices into a buffer object, and its strip. The wind's wave runs from right to left across the picture.
void MakeGrid()
{
    std::vector<GridVertex> vertices;
    for (int row = 0; row <= GRID_ROWS; row++) {
        float down = static_cast<float>(row) / GRID_ROWS;
        for (int column = 0; column <= GRID_COLUMNS; column++) {
            float across = static_cast<float>(column) / GRID_COLUMNS;
            auto index = static_cast<size_t>(row * (GRID_COLUMNS + 1) + column);
            float weight = art.wind.size() == GRID_VERTICES ? static_cast<float>(art.wind[index]) / 255.0f : 0.0f;
            vertices.push_back(GridVertex{{across, down}, {weight, across * 2.2f + down * 0.9f}, {255, 255, 255, 255}});
        }
    }
    glGenBuffers(1, &gridBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, gridBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(GridVertex)), vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    gridStrip.clear();
    for (int row = 0; row < GRID_ROWS; row++) {
        if (row > 0)
            gridStrip.push_back(static_cast<GLushort>(row * (GRID_COLUMNS + 1)));
        for (int column = 0; column <= GRID_COLUMNS; column++) {
            gridStrip.push_back(static_cast<GLushort>(row * (GRID_COLUMNS + 1) + column));
            gridStrip.push_back(static_cast<GLushort>((row + 1) * (GRID_COLUMNS + 1) + column));
        }
        if (row + 1 < GRID_ROWS)
            gridStrip.push_back(static_cast<GLushort>((row + 1) * (GRID_COLUMNS + 1) + GRID_COLUMNS));
    }
}

void DrawGrid()
{
    glBindBuffer(GL_ARRAY_BUFFER, gridBuffer);
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(GridVertex), reinterpret_cast<const void *>(offsetof(GridVertex, place)));
    glEnableClientState(GL_COLOR_ARRAY);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GridVertex), reinterpret_cast<const void *>(offsetof(GridVertex, colour)));
    glClientActiveTexture(GL_TEXTURE0);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2, GL_FLOAT, sizeof(GridVertex), reinterpret_cast<const void *>(offsetof(GridVertex, place)));
    glClientActiveTexture(GL_TEXTURE1);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2, GL_FLOAT, sizeof(GridVertex), reinterpret_cast<const void *>(offsetof(GridVertex, wind)));
    glDrawRangeElements(GL_TRIANGLE_STRIP, 0, GRID_VERTICES - 1, static_cast<GLsizei>(gridStrip.size()), GL_UNSIGNED_SHORT, gridStrip.data());
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glClientActiveTexture(GL_TEXTURE0);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// The layers' drift since the picture landed, as the camera pushes in: the sky slowly, the rider more, so she moves
// against it; the sky also lags the jelly's squash a little. Units' scale and offset (as env[4]).
struct LayerPlace {
    float scale;
    float offsetX;
    float offsetY;
};

LayerPlace SkyPlace(float seconds, const Edges &edges)
{
    float held = Ease(seconds, static_cast<float>(JELLY_START), PART_SECONDS);
    float zoom = 1.08f + 0.05f * held;
    float squash = std::clamp(1.0f - (edges.bottom - edges.top), -0.2f, 0.2f);
    float panX = 0.5f - 0.5f / zoom - 0.016f * held;
    float panY = 0.5f - 0.5f / zoom + 0.008f * held - 0.05f * squash;
    return LayerPlace{1.0f / zoom, panX, panY};
}

LayerPlace RiderPlace(float seconds)
{
    float held = Ease(seconds, static_cast<float>(JELLY_START), PART_SECONDS);
    float zoom = 1.0f + 0.035f * held;
    // About her chest, drifting a little right.
    return LayerPlace{1.0f / zoom, 0.42f - 0.42f / zoom + 0.004f * held, 0.45f - 0.45f / zoom + 0.002f * held};
}

// --- The vertex program

// Everything in the picture is drawn through one vertex program, its vertices given in the picture's own coordinates
// (across and down, 0 to 1), so all of it wobbles together. Its parameters:
// - env[0] the top and bottom edges in pixels and the bulge; env[1] the centre and half width in pixels, and the
//   slab's slopes across and down. Edges 0 and 720, no bulge, centre 640 and half width 640 cover the screen instead.
// - env[2] the direction to the light, env[3] the half-way vector (screen space, y down), its w the shininess.
// - env[4], env[7], env[8] units 0, 1 and 2's coordinates: scale across and down, then offset (unit 0's of the
//   vertex's texture coordinates, units 1 and 2's of its place in the picture).
// - env[5] the colour, times the vertex's; env[6] how much the slab's shading and its sheen show, the wind's reach on
//   the coordinates and its clock (in waves).
// - env[9] the lightning's glow: where (in the coordinates), how fast it falls off with distance; env[10] its colour.
// - env[11] the vignette: its weight across and down, and its strength.
// - env[12] a band of light sweeping over the picture: its direction, where it is along it, its strength (added to
//   the primary colour's alpha, which the steel's combiners read).
// The bulge's sine down the picture is the parabola 4y(1 - y), its slope 1 - 2y: a vertex program has no sines.
enum class Parameter : GLuint {
    EDGES = 0,
    FRAME = 1,
    TO_LIGHT = 2,
    HALFWAY = 3,
    UNIT0 = 4,
    TINT = 5,
    LOOK = 6,
    UNIT1 = 7,
    UNIT2 = 8,
    GLOW_PLACE = 9,
    GLOW_COLOUR = 10,
    VIGNETTE = 11,
    SWEEP = 12,
};

constexpr const char *PICTURE_PROGRAM = R"(!!ARBvp1.0
ATTRIB inPlace = vertex.position;
ATTRIB inColour = vertex.color;
ATTRIB inTexture = vertex.texcoord[0];
ATTRIB inWind = vertex.texcoord[1];
PARAM edges = program.env[0];
PARAM frame = program.env[1];
PARAM toLight = program.env[2];
PARAM halfway = program.env[3];
PARAM unit0 = program.env[4];
PARAM tint = program.env[5];
PARAM look = program.env[6];
PARAM unit1 = program.env[7];
PARAM unit2 = program.env[8];
PARAM glowPlace = program.env[9];
PARAM glowColour = program.env[10];
PARAM vignette = program.env[11];
PARAM sweep = program.env[12];
PARAM viewProjection[4] = { state.matrix.mvp };
PARAM numbers = { 1, 2, 4, 0 };
PARAM more = { 0.25, 0.2, 0.6, -300 };
PARAM aspect = { 1.7778, 1, 0, 0 };
TEMP across, place, normal, lit, work, wave, coords;

# The bulge's sine and slope down the picture; across it from -1 to 1.
SUB work.x, numbers.x, inPlace.y;
MUL work.x, work.x, inPlace.y;
MUL work.x, work.x, numbers.z;
MAD work.y, inPlace.y, -numbers.y, numbers.x;
MAD across.x, inPlace.x, numbers.y, -numbers.x;

# The row widened by the bulge; down between the edges.
MAD work.z, edges.z, work.x, numbers.x;
MUL work.z, work.z, across.x;
MAD place.x, work.z, frame.y, frame.x;
SUB work.w, edges.y, edges.x;
MAD place.y, work.w, inPlace.y, edges.x;
MOV place.z, numbers.w;
MOV place.w, numbers.x;
DP4 result.position.x, viewProjection[0], place;
DP4 result.position.y, viewProjection[1], place;
DP4 result.position.z, viewProjection[2], place;
DP4 result.position.w, viewProjection[3], place;

# The slab swells by sine x (1 - across squared): its normal leans out across and down by its slopes.
MUL work.z, across.x, across.x;
SUB work.z, numbers.x, work.z;
MUL normal.x, across.x, work.x;
MUL normal.x, normal.x, frame.z;
MUL normal.y, work.y, work.z;
MUL normal.y, normal.y, frame.w;
MOV normal.z, numbers.x;
DP3 work.w, normal, normal;
RSQ work.w, work.w;
MUL normal.xyz, normal, work.w;
DP3 lit.x, normal, toLight;
DP3 lit.y, normal, halfway;
MOV lit.w, halfway.w;
LIT lit, lit;

# Shading: 1 + amount x (diffuse / 4 - 0.2), times the vignette 1 - strength x (a x across^2 + b x slope^2).
MAD work.x, lit.y, more.x, -more.y;
MAD work.x, work.x, look.x, numbers.x;
MUL work.y, work.y, work.y;
MUL work.z, across.x, across.x;
MUL work.z, work.z, vignette.x;
MAD work.z, work.y, vignette.y, work.z;
MUL work.z, work.z, vignette.z;
SUB work.z, numbers.x, work.z;
MUL work.x, work.x, work.z;

# The lightning's glow: its colour / (1 + falloff x distance^2), distance across scaled to the picture's shape.
SUB coords.xy, inTexture, glowPlace;
MUL coords.x, coords.x, aspect.x;
MUL coords.xy, coords, coords;
ADD coords.x, coords.x, coords.y;
MAD coords.x, coords.x, glowPlace.z, numbers.x;
RCP coords.x, coords.x;
MUL wave, inColour, tint;
MUL wave.xyz, wave, work.x;
MAD result.color.primary.xyz, glowColour, coords.x, wave;

# The sweeping band: 2^(-300 x (along - place)^2) x strength, added to the alpha.
MUL coords.y, inTexture.x, sweep.x;
MAD coords.y, inTexture.y, sweep.y, coords.y;
SUB coords.y, coords.y, sweep.z;
MUL coords.y, coords.y, coords.y;
MUL coords.y, coords.y, more.w;
EX2 coords.y, coords.y;
MAD result.color.primary.w, coords.y, sweep.w, wave.w;
MUL result.color.secondary.xyz, lit.z, look.y;
MOV result.color.secondary.w, numbers.x;

# The wind: a wave 4g(1 - |g|) for g from -1 to 1 through its phase, across and (a quarter later) down, times the
# vertex's weight and the reach.
ADD wave.x, look.w, inWind.y;
ADD wave.y, wave.x, more.x;
FRC wave.xy, wave;
MAD wave.xy, wave, numbers.y, -numbers.x;
ABS wave.zw, wave.xxxy;
SUB wave.zw, numbers.x, wave;
MUL wave.xy, wave, wave.zwzw;
MUL wave.xy, wave, numbers.z;
MUL wave.xy, wave, inWind.x;
MUL wave.xy, wave, look.z;
MUL wave.y, wave.y, more.z;

# Each unit's coordinates: unit 0's from the vertex's texture coordinates, units 1 and 2's from its place.
MAD coords.xy, inTexture, unit0, unit0.zwzw;
ADD result.texcoord[0].xy, coords, wave;
MOV result.texcoord[0].zw, numbers.wwwx;
MAD coords.xy, inPlace, unit1, unit1.zwzw;
ADD result.texcoord[1].xy, coords, wave;
MOV result.texcoord[1].zw, numbers.wwwx;
MAD coords.xy, inPlace, unit2, unit2.zwzw;
ADD result.texcoord[2].xy, coords, wave;
MOV result.texcoord[2].zw, numbers.wwwx;
END
)";

GLuint pictureProgram = 0;

GLuint MakePictureProgram()
{
    GLuint program = 0;
    glGenProgramsARB(1, &program);
    glBindProgramARB(GL_VERTEX_PROGRAM_ARB, program);
    glProgramStringARB(GL_VERTEX_PROGRAM_ARB, GL_PROGRAM_FORMAT_ASCII_ARB, static_cast<GLsizei>(std::strlen(PICTURE_PROGRAM)), PICTURE_PROGRAM);
    GLint errorPosition = -1;
    glGetIntegerv(GL_PROGRAM_ERROR_POSITION_ARB, &errorPosition);
    if (errorPosition != -1) {
        xodk::debug::output::Print("jelly: the vertex program at %d: %s\n", errorPosition,
                                   reinterpret_cast<const char *>(glGetString(GL_PROGRAM_ERROR_STRING_ARB)));
        glDeleteProgramsARB(1, &program);
        return 0;
    }
    return program;
}

void SetParameter(Parameter parameter, float x, float y, float z, float w)
{
    glProgramEnvParameter4fARB(GL_VERTEX_PROGRAM_ARB, static_cast<GLuint>(parameter), x, y, z, w);
}

// Where the picture is drawn from here: frame's place on the screen, lit as a slab of jelly.
void PlaceOnPicture(const Frame &frame)
{
    float halfWidth = PICTURE_WIDTH / 2.0f;
    float height = std::max(frame.bottom - frame.top, 1.0f);
    // The slopes of the swell: across, 2 x swell / half width; down, pi x swell / height (screen y runs down).
    SetParameter(Parameter::EDGES, frame.top, frame.bottom, frame.bulge, 0.0f);
    SetParameter(Parameter::FRAME, SCREEN_WIDTH / 2.0f, halfWidth, 2.0f * frame.swell / halfWidth, -PI * frame.swell / height);
}

// Where it is drawn from here: the whole screen, flat.
void PlaceOnScreen()
{
    SetParameter(Parameter::EDGES, 0.0f, SCREEN_HEIGHT, 0.0f, 0.0f);
    SetParameter(Parameter::FRAME, SCREEN_WIDTH / 2.0f, SCREEN_WIDTH / 2.0f, 0.0f, 0.0f);
}

// The look of what is drawn next: the colour, how much shading and sheen, no wind, glow, vignette or sweep, each unit
// showing its texture once over the picture.
void SetPlainLook(float red, float green, float blue, float alpha)
{
    SetParameter(Parameter::UNIT0, 1.0f, 1.0f, 0.0f, 0.0f);
    SetParameter(Parameter::UNIT1, 1.0f, 1.0f, 0.0f, 0.0f);
    SetParameter(Parameter::UNIT2, 1.0f, 1.0f, 0.0f, 0.0f);
    SetParameter(Parameter::TINT, red, green, blue, alpha);
    SetParameter(Parameter::LOOK, 0.0f, 0.0f, 0.0f, 0.0f);
    SetParameter(Parameter::GLOW_COLOUR, 0.0f, 0.0f, 0.0f, 0.0f);
    SetParameter(Parameter::VIGNETTE, 0.0f, 0.0f, 0.0f, 0.0f);
    SetParameter(Parameter::SWEEP, 0.0f, 0.0f, 0.0f, 0.0f);
}

void BeginProgram()
{
    BeginScreen();
    glBindProgramARB(GL_VERTEX_PROGRAM_ARB, pictureProgram);
    glEnable(GL_VERTEX_PROGRAM_ARB);
    xodk::math::Vector3 toLight = xodk::math::Normalize(xodk::math::Vector3{-0.45f, -0.55f, 0.7f});
    xodk::math::Vector3 halfway = xodk::math::Normalize(toLight + xodk::math::Vector3{0.0f, 0.0f, 1.0f});
    SetParameter(Parameter::TO_LIGHT, toLight.x, toLight.y, toLight.z, 0.0f);
    SetParameter(Parameter::HALFWAY, halfway.x, halfway.y, halfway.z, 60.0f);
    glMultiTexCoord2f(GL_TEXTURE1, 0.0f, 0.0f);
}

void EndProgram()
{
    glDisable(GL_VERTEX_PROGRAM_ARB);
}

// --- The combiners

void SetInput(GLenum stage, GLenum portion, GLenum variable, GLenum input, GLenum mapping, GLenum component)
{
    glCombinerInputNV(stage, portion, variable, input, mapping, component);
}

// One for the variable: 1 is 0 inverted.
void SetOne(GLenum stage, GLenum portion, GLenum variable)
{
    glCombinerInputNV(stage, portion, variable, GL_ZERO, GL_UNSIGNED_INVERT_NV, portion == GL_RGB ? GL_RGB : GL_ALPHA);
}

// The final combiner: spare0 plus the secondary colour (the sheen), spare0's alpha.
void SetFinalCombiner()
{
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_SPARE0_PLUS_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
}

void DiscardAlpha(GLenum stage)
{
    glCombinerOutputNV(stage, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
}

// A texture times the primary colour, its alpha times the primary's: what particles, bolts and glints draw with.
void SetUpLayerCombiners()
{
    glEnable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 1);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    SetInput(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    SetInput(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    SetFinalCombiner();
}

// The sky with clouds rolling over it, in one pass: unit 0 the sky times the primary colour (its light and the
// lightning's glow, given halved and doubled here, so the lightning can light it up to twice its colours), darkened under the clouds of units 1 and 2 (each weighing cloudWeight) and lit with cloudColour
// where they are; the alpha is the primary's.
void SetUpSkyCombiners(float cloudWeight, const std::array<float, 4> &cloudColour)
{
    const std::array<float, 4> weight = {cloudWeight, cloudWeight, cloudWeight, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 3);
    // Stage 0: the clouds' density in spare1; the primary alpha in spare0's.
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, weight.data());
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE2_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    SetInput(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    SetOne(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Stage 1: the sky times its light, doubled, in spare0.
    SetInput(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    DiscardAlpha(GL_COMBINER1_NV);
    // Stage 2: sky x (1 - density) + density x the clouds' colour.
    glCombinerStageParameterfvNV(GL_COMBINER2_NV, GL_CONSTANT_COLOR0_NV, cloudColour.data());
    SetInput(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_B_NV, GL_SPARE1_NV, GL_UNSIGNED_INVERT_NV, GL_RGB);
    SetInput(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    DiscardAlpha(GL_COMBINER2_NV);
    SetFinalCombiner();
}

// The rider in one pass: unit 0 her picture times the primary colour plus unit 1's rim (red) times rimColour, both
// doubled; plus its steel (green) times the primary alpha (the sweeping band and the lightning) times steelColour. The
// alpha is the matte. Her light is given halved, so the doubling lets the lightning light her up to twice her colours.
void SetUpRiderCombiners(const std::array<float, 4> &rimColour, const std::array<float, 4> &steelColour)
{
    constexpr std::array<float, 4> RED = {1.0f, 0.0f, 0.0f, 1.0f};
    constexpr std::array<float, 4> GREEN = {0.0f, 1.0f, 0.0f, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 5);
    // Stage 0: the picture lit in spare0, the rim in spare1; the matte in spare0's alpha.
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, RED.data());
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_TRUE, GL_FALSE);
    SetInput(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    SetOne(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Stage 1: (spare0 + rim x its colour) x 2.
    glCombinerStageParameterfvNV(GL_COMBINER1_NV, GL_CONSTANT_COLOR0_NV, rimColour.data());
    SetInput(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetOne(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_D_NV);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    DiscardAlpha(GL_COMBINER1_NV);
    // Stage 2: the steel in spare1.
    glCombinerStageParameterfvNV(GL_COMBINER2_NV, GL_CONSTANT_COLOR0_NV, GREEN.data());
    SetInput(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_TRUE, GL_FALSE, GL_FALSE);
    DiscardAlpha(GL_COMBINER2_NV);
    // Stage 3: the steel times the primary alpha.
    SetInput(GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER3_NV, GL_RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    DiscardAlpha(GL_COMBINER3_NV);
    // Stage 4: spare0 + that x the steel's colour.
    glCombinerStageParameterfvNV(GL_COMBINER4_NV, GL_CONSTANT_COLOR0_NV, steelColour.data());
    SetInput(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetOne(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_D_NV);
    glCombinerOutputNV(GL_COMBINER4_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    DiscardAlpha(GL_COMBINER4_NV);
    SetFinalCombiner();
}

void EndCombiners()
{
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    glDisable(GL_REGISTER_COMBINERS_NV);
}

// Binds texture to unit (0 to unbind it).
void BindUnit(GLenum unit, GLuint texture)
{
    glActiveTexture(unit);
    if (texture == 0) {
        glDisable(GL_TEXTURE_2D);
        return;
    }
    glBindTexture(GL_TEXTURE_2D, texture);
    glEnable(GL_TEXTURE_2D);
}

void UnbindUnits()
{
    BindUnit(GL_TEXTURE2, 0);
    BindUnit(GL_TEXTURE1, 0);
    BindUnit(GL_TEXTURE0, 0);
}

// --- The storm

// A lightning strike: when, how strong, where its bolt runs in the picture (from its top to its foot, in the
// picture's coordinates; no bolt when it has none: sheet lightning in the clouds) and its shape's seed.
struct Strike {
    float seconds;
    float strength;
    bool bolt;
    float topX;
    float footX;
    float footY;
    int seed;
};

// The picture lands on JELLY_START's thunderclap; the storm builds again to a last strike whose flash whitens the screen.
constexpr std::array STRIKES = {
    Strike{0.20f, 0.45f, false, 0.80f, 0.0f, 0.0f, 1},
    Strike{static_cast<float>(JELLY_START), 1.30f, true, 0.84f, 0.97f, 0.78f, 2},
    Strike{3.40f, 0.55f, false, 0.25f, 0.0f, 0.0f, 3},
    Strike{5.85f, 1.00f, true, 0.12f, 0.03f, 0.72f, 4},
    Strike{8.30f, 0.75f, true, 0.93f, 0.86f, 0.66f, 5},
    Strike{10.30f, 0.45f, false, 0.70f, 0.0f, 0.0f, 6},
    Strike{10.70f, 0.70f, false, 0.20f, 0.0f, 0.0f, 7},
    Strike{10.98f, 1.20f, true, 0.20f, 0.07f, 0.80f, 8},
};

// A strike's light at seconds since it: three strokes and an afterglow.
float StrikeLight(float since)
{
    if (since < 0.0f || since > 2.0f)
        return 0.0f;
    float light = std::exp(-since * 14.0f) + 0.25f * std::exp(-since * 3.0f);
    if (since > 0.07f)
        light += 0.55f * std::exp(-(since - 0.07f) * 16.0f);
    if (since > 0.19f)
        light += 0.8f * std::exp(-(since - 0.19f) * 12.0f);
    return light;
}

// The storm at a moment: how bright the lightning is now, the strike lighting it most (and how much), and the time
// since the picture landed.
struct Storm {
    float light = 0.0f;
    const Strike *strike = nullptr;
    float strikeLight = 0.0f;
    float sinceLanding = -1.0f;
};

// The light the storm leaves on as the part ends, under its white-out (DrawWhiteOut).
float FinalLight(float seconds)
{
    return 0.9f * Ease(seconds, 10.95f, PART_SECONDS);
}

Storm StormAt(float seconds)
{
    Storm storm;
    for (const Strike &strike : STRIKES) {
        float light = strike.strength * StrikeLight(seconds - strike.seconds);
        storm.light += light;
        if (light > storm.strikeLight) {
            storm.strikeLight = light;
            storm.strike = &strike;
        }
    }
    storm.light += FinalLight(seconds);
    storm.sinceLanding = seconds - static_cast<float>(JELLY_START);
    return storm;
}

// Where a strike's light comes from in the picture: its bolt's top third, or its place in the clouds.
void StrikeGlowPlace(const Strike &strike, float &x, float &y)
{
    x = strike.bolt ? strike.topX + (strike.footX - strike.topX) * 0.3f : strike.topX;
    y = strike.bolt ? strike.footY * 0.3f : 0.12f;
}

// A bolt's lines: its main line from its top down to its foot, each half split at a point pushed sideways, six times
// over, and two branches leaving it, jagged. Points in the picture's coordinates, across and down in turn.
std::vector<std::vector<float>> BoltLines(const Strike &strike)
{
    constexpr int LEVELS = 6;
    std::vector<float> xs = {strike.topX, strike.footX};
    std::vector<float> ys = {-0.02f, strike.footY};
    for (int level = 0; level < LEVELS; level++) {
        std::vector<float> newXs;
        std::vector<float> newYs;
        float reach = 0.09f / static_cast<float>(1 << level);
        for (size_t point = 0; point + 1 < xs.size(); point++) {
            newXs.push_back(xs[point]);
            newYs.push_back(ys[point]);
            float push = (FixedRandom(strike.seed * 977 + level * 131 + static_cast<int>(point), 1) - 0.5f) * 2.0f * reach;
            newXs.push_back((xs[point] + xs[point + 1]) / 2.0f + push);
            newYs.push_back((ys[point] + ys[point + 1]) / 2.0f + push * 0.3f);
        }
        newXs.push_back(xs.back());
        newYs.push_back(ys.back());
        xs = newXs;
        ys = newYs;
    }
    std::vector<std::vector<float>> lines(1);
    for (size_t point = 0; point < xs.size(); point++)
        lines[0].insert(lines[0].end(), {xs[point], ys[point]});
    // Branches: from a third and from half way down, out to the side and down.
    for (int branch = 0; branch < 2; branch++) {
        auto start = static_cast<size_t>(static_cast<float>(xs.size()) * (branch == 0 ? 0.3f : 0.5f));
        float x = xs[start];
        float y = ys[start];
        float side = FixedRandom(strike.seed, 40 + branch) < 0.5f ? -1.0f : 1.0f;
        std::vector<float> line = {x, y};
        for (int step = 0; step < 10; step++) {
            x += side * (0.008f + 0.012f * FixedRandom(strike.seed * 31 + branch, step));
            y += 0.012f + 0.02f * FixedRandom(strike.seed * 37 + branch, step);
            line.insert(line.end(), {x, y});
        }
        lines.push_back(line);
    }
    return lines;
}

std::array<std::vector<std::vector<float>>, STRIKES.size()> boltLines;  // each strike's bolt (none without one)

// A soft quad from x0, y0 to x1, y1 (the picture's coordinates), halfAcross and halfDown its half width in them.
void DrawSegmentQuad(float x0, float y0, float x1, float y1, float halfAcross, float halfDown)
{
    // Across the segment, in pixels, made a unit and scaled back into the picture's coordinates.
    float dx = (x1 - x0) * PICTURE_WIDTH;
    float dy = (y1 - y0) * PICTURE_HEIGHT;
    float length = std::max(std::sqrt(dx * dx + dy * dy), 0.001f);
    float acrossX = -dy / length * halfAcross;
    float acrossY = dx / length * halfDown;
    glTexCoord2f(0.5f, 0.0f);
    glVertex2f(x0 + acrossX, y0 + acrossY);
    glTexCoord2f(0.5f, 1.0f);
    glVertex2f(x0 - acrossX, y0 - acrossY);
    glTexCoord2f(0.5f, 1.0f);
    glVertex2f(x1 - acrossX, y1 - acrossY);
    glTexCoord2f(0.5f, 0.0f);
    glVertex2f(x1 + acrossX, y1 + acrossY);
}

// Soft quads along each line (width pixels wide, in the picture's coordinates), their colour set by the caller.
void DrawLineQuads(const std::vector<std::vector<float>> &lines, float width)
{
    float halfAcross = width / 2.0f / PICTURE_WIDTH;
    float halfDown = width / 2.0f / PICTURE_HEIGHT;
    glBegin(GL_QUADS);
    for (const std::vector<float> &line : lines) {
        for (size_t point = 0; point + 3 < line.size(); point += 2)
            DrawSegmentQuad(line[point], line[point + 1], line[point + 2], line[point + 3], halfAcross, halfDown);
    }
    glEnd();
}

// The bolt of the strike lighting the storm now, if it has one, in the sky behind the rider: a wide glow and a hot
// core, flickering with its strokes. The program is on, its place the picture.
void DrawBolt(const Storm &storm, float seconds)
{
    if (storm.strike == nullptr || !storm.strike->bolt)
        return;
    float since = seconds - storm.strike->seconds;
    if (since < 0.0f || since > 0.45f)
        return;
    float light = std::min(1.0f, StrikeLight(since));
    const std::vector<std::vector<float>> &lines = boltLines[static_cast<size_t>(storm.strike - STRIKES.data())];
    SetUpLayerCombiners();
    BindUnit(GL_TEXTURE0, textures.dot);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    SetPlainLook(0.55f, 0.65f, 1.0f, 0.5f * light);
    DrawLineQuads(lines, 30.0f);
    SetPlainLook(0.85f, 0.9f, 1.0f, light);
    DrawLineQuads(lines, 7.0f);
    SetPlainLook(1.0f, 1.0f, 1.0f, light);
    DrawLineQuads(lines, 2.5f);
    glDisable(GL_BLEND);
    UnbindUnits();
    EndCombiners();
}

// --- Rain

// A depth of rain: how many drops, how long and wide their streaks are (pixels), how fast they fall (pixels a second),
// how bright.
struct RainDepth {
    int drops;
    float length;
    float width;
    float speed;
    float alpha;
    int seed;
};

// The wind blows from the right: the rain slants left as it falls, this far across for each pixel down.
constexpr float RAIN_SLANT = 0.3f;

// The rain inside the picture behind the rider, in front of her, and on the screen in front of the picture and
// behind it.
constexpr RainDepth FAR_RAIN{220, 26.0f, 1.6f, 900.0f, 0.22f, 1};
constexpr RainDepth MID_RAIN{90, 60.0f, 2.6f, 1500.0f, 0.2f, 2};
constexpr RainDepth NEAR_RAIN{26, 170.0f, 7.0f, 2600.0f, 0.1f, 3};
constexpr RainDepth BACKDROP_RAIN{150, 30.0f, 1.6f, 1000.0f, 0.16f, 4};

// A streak from x, y (its head) back along the rain's slant, length long and width wide, as a quad of the soft dot
// stretched along it. In units of across and down pixels per unit (the screen's or the picture's); kept inside 0 to 1
// when clamped (inside the picture).
void DrawRainStreak(float x, float y, const RainDepth &depth, float pixelsAcross, float pixelsDown, bool clamped)
{
    auto vertex = [&](float across, float down) {
        across /= pixelsAcross;
        down /= pixelsDown;
        if (clamped) {
            across = std::clamp(across, 0.0f, 1.0f);
            down = std::clamp(down, 0.0f, 1.0f);
        }
        glVertex2f(across, down);
    };
    float slantLength = std::sqrt(1.0f + RAIN_SLANT * RAIN_SLANT);
    float alongX = -RAIN_SLANT / slantLength;
    float alongY = 1.0f / slantLength;
    float headX = x;
    float headY = y;
    float tailX = x - alongX * depth.length;
    float tailY = y - alongY * depth.length;
    float sideX = alongY * depth.width / 2.0f;
    float sideY = -alongX * depth.width / 2.0f;
    glTexCoord2f(0.0f, 0.5f);
    vertex(tailX + sideX, tailY + sideY);
    glTexCoord2f(1.0f, 0.5f);
    vertex(tailX - sideX, tailY - sideY);
    glTexCoord2f(1.0f, 0.5f);
    vertex(headX - sideX, headY - sideY);
    glTexCoord2f(0.0f, 0.5f);
    vertex(headX + sideX, headY + sideY);
}

// A depth of rain over an area width x height pixels at seconds, brightness times its own, its drops wrapping round
// the area. The coordinates drawn are pixels / pixelsAcross and / pixelsDown, clamped as DrawRainStreak's.
void DrawRain(const RainDepth &depth, float seconds, float width, float height, float brightness, float pixelsAcross, float pixelsDown, bool clamped)
{
    float travelDown = depth.speed * seconds;
    float span = height + depth.length;
    glColor4f(0.8f, 0.86f, 1.0f, depth.alpha * brightness);
    glBegin(GL_QUADS);
    for (int drop = 0; drop < depth.drops; drop++) {
        int id = drop + depth.seed * 1000;
        float speed = 0.8f + 0.4f * FixedRandom(id, 1);
        float y = std::fmod(span * FixedRandom(id, 2) + travelDown * speed, span);
        float x = std::fmod(width * 1.4f * FixedRandom(id, 3) - RAIN_SLANT * y + width * 4.0f, width * 1.4f) - width * 0.2f;
        DrawRainStreak(x, y, depth, pixelsAcross, pixelsDown, clamped);
    }
    glEnd();
}

// Rain inside the picture: the program is on, its place the picture.
void DrawPictureRain(const RainDepth &depth, float seconds, float brightness)
{
    SetUpLayerCombiners();
    BindUnit(GL_TEXTURE0, textures.dot);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    SetPlainLook(1.0f, 1.0f, 1.0f, 1.0f);
    DrawRain(depth, seconds, PICTURE_WIDTH, PICTURE_HEIGHT, brightness, PICTURE_WIDTH, PICTURE_HEIGHT, true);
    glDisable(GL_BLEND);
    UnbindUnits();
    EndCombiners();
}

// Rain over the screen, without the program.
void DrawScreenRain(const RainDepth &depth, float seconds, float brightness)
{
    BeginScreen();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures.dot);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawRain(depth, seconds, SCREEN_WIDTH, SCREEN_HEIGHT, brightness, 1.0f, 1.0f, false);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// --- The backdrop

// The backdrop's grid: coarse, its colours worked out each frame for the picture's shadow and the vignette.
constexpr int BACKDROP_COLUMNS = 24;
constexpr int BACKDROP_ROWS = 14;
// How bright the backdrop is: dark, so the picture stands out, brighter as the lightning flashes.
constexpr float BACKDROP_LIGHT = 0.4f;

// The clouds' coordinates on units 1 and 2 for a layer seconds into the part: they roll left (the wind is from the
// right), the wide ones slowly, the fine ones faster; scale makes them larger.
void SetCloudUnits(float seconds, float scale)
{
    SetParameter(Parameter::UNIT1, 1.5f / scale, 0.85f / scale, seconds * 0.03f, seconds * 0.004f);
    SetParameter(Parameter::UNIT2, 2.6f / scale, 1.45f / scale, seconds * 0.055f + 0.37f, -seconds * 0.006f + 0.21f);
}

// The colour of the clouds lit by the storm's light.
std::array<float, 4> CloudColour(float light)
{
    float lit = std::min(light, 1.4f);
    return {0.14f + 0.55f * lit, 0.16f + 0.6f * lit, 0.21f + 0.72f * lit, 1.0f};
}

// The backdrop over the whole screen, a little larger than it: the storm blurred and dark, clouds rolling over it, a
// soft shadow round the picture (frame's place, shown 0 to 1 as it comes in), darker corners. The program is on.
void DrawBackdrop(const Frame &frame, const Storm &storm, float seconds, float shown)
{
    float halfWidth = PICTURE_WIDTH / 2.0f * (1.0f + std::max(frame.bulge, 0.0f));
    float light = BACKDROP_LIGHT * (0.35f + 0.65f * shown) * (1.0f + 0.9f * storm.light);
    PlaceOnScreen();
    SetPlainLook(1.0f, 1.0f, 1.0f, 1.0f);
    // The backdrop's texture a little larger than the screen.
    SetParameter(Parameter::UNIT0, 1.0f / 1.08f, 1.0f / 1.08f, 0.04f / 1.08f, 0.04f / 1.08f);
    SetCloudUnits(seconds, 1.6f);
    if (storm.strike != nullptr) {
        float x = 0.0f;
        float y = 0.0f;
        StrikeGlowPlace(*storm.strike, x, y);
        // The picture's coordinates to the screen's.
        x = (SCREEN_WIDTH / 2.0f + (x - 0.5f) * PICTURE_WIDTH) / SCREEN_WIDTH;
        y = (PICTURE_TOP + y * PICTURE_HEIGHT) / SCREEN_HEIGHT;
        float glow = 0.18f * storm.strikeLight;
        SetParameter(Parameter::GLOW_PLACE, x, y, 4.0f, 0.0f);
        SetParameter(Parameter::GLOW_COLOUR, 0.6f * glow, 0.7f * glow, glow, 0.0f);
    }
    SetUpSkyCombiners(0.28f, CloudColour(storm.light * 0.6f));
    BindUnit(GL_TEXTURE0, textures.backdrop);
    BindUnit(GL_TEXTURE1, textures.wideClouds);
    BindUnit(GL_TEXTURE2, textures.fineClouds);
    for (int row = 0; row < BACKDROP_ROWS; row++) {
        glBegin(GL_TRIANGLE_STRIP);
        for (int column = 0; column <= BACKDROP_COLUMNS; column++) {
            for (int side = 0; side < 2; side++) {
                float u = static_cast<float>(column) / BACKDROP_COLUMNS;
                float v = static_cast<float>(row + side) / BACKDROP_ROWS;
                float x = u * SCREEN_WIDTH;
                float y = v * SCREEN_HEIGHT;
                float outsideX = std::max(std::fabs(x - SCREEN_WIDTH / 2.0f) - halfWidth, 0.0f);
                float outsideY = std::max(std::max(frame.top - y, y - frame.bottom), 0.0f);
                float shadow = 1.0f - 0.7f * shown * std::exp(-std::sqrt(outsideX * outsideX + outsideY * outsideY) / 70.0f);
                float dx = u * 2.0f - 1.0f;
                float dy = v * 2.0f - 1.0f;
                float vignette = 1.0f - 0.55f * Ease(std::sqrt(dx * dx * 0.8f + dy * dy), 0.4f, 1.4f);
                float shade = light * shadow * vignette;
                glColor4f(shade * 0.46f, shade * 0.48f, shade * 0.54f, 1.0f);
                glTexCoord2f(u, v);
                glVertex2f(u, v);
            }
        }
        glEnd();
    }
    UnbindUnits();
    EndCombiners();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The thunderclap's light bursting out behind the picture's bottom edge as it lands. Screen space, no program.
void DrawLandingBurst(const Frame &frame, float sinceLanding)
{
    if (sinceLanding < 0.0f || sinceLanding > 1.2f)
        return;
    float burst = std::exp(-sinceLanding * 4.0f);
    BeginScreen();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures.dot);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    float spread = 700.0f + 500.0f * (1.0f - std::exp(-sinceLanding * 3.0f));
    glColor4f(0.65f, 0.78f, 1.0f, 0.8f * burst);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(SCREEN_WIDTH / 2.0f - spread, frame.bottom - 220.0f);
    glTexCoord2f(1.0f, 0.0f);
    glVertex2f(SCREEN_WIDTH / 2.0f + spread, frame.bottom - 220.0f);
    glTexCoord2f(1.0f, 1.0f);
    glVertex2f(SCREEN_WIDTH / 2.0f + spread, frame.bottom + 220.0f);
    glTexCoord2f(0.0f, 1.0f);
    glVertex2f(SCREEN_WIDTH / 2.0f - spread, frame.bottom + 220.0f);
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// --- The glint

// When a glint runs up the sword: on its own, and just after each strike with a bolt.
constexpr std::array GLINTS = {2.3f, 4.5f, 7.2f, 9.5f};
constexpr float GLINT_SECONDS = 0.55f;

// How far a glint has run up the blade at seconds (0 at the guard, 1 at the tip), or -1 when none runs.
float GlintAt(float seconds)
{
    for (float start : GLINTS) {
        if (seconds >= start && seconds < start + GLINT_SECONDS)
            return (seconds - start) / GLINT_SECONDS;
    }
    for (const Strike &strike : STRIKES) {
        float start = strike.seconds + 0.08f;
        if (strike.bolt && seconds >= start && seconds < start + GLINT_SECONDS)
            return (seconds - start) / GLINT_SECONDS;
    }
    return -1.0f;
}

// Where the glint is in the picture's place (the rider's layer moved by place) and the blade's direction there (a unit
// in the place's coordinates).
struct Glint {
    float x;
    float y;
    float alongX;
    float alongY;
};

Glint GlintPlace(float share, const LayerPlace &place)
{
    float position = std::clamp(share, 0.0f, 1.0f) * (BLADE_POINTS - 1);
    int point = std::min(static_cast<int>(position), BLADE_POINTS - 2);
    float between = position - static_cast<float>(point);
    auto index = static_cast<size_t>(point * 2);
    float x = bladePath[index] + (bladePath[index + 2] - bladePath[index]) * between;
    float y = bladePath[index + 1] + (bladePath[index + 3] - bladePath[index + 1]) * between;
    float alongX = (bladePath[index + 2] - bladePath[index]) / place.scale;
    float alongY = (bladePath[index + 3] - bladePath[index + 1]) / place.scale;
    float length = std::max(std::sqrt(alongX * alongX + alongY * alongY), 0.0001f);
    return Glint{(x - place.offsetX) / place.scale, (y - place.offsetY) / place.scale, alongX / length, alongY / length};
}

// The glint's star in the picture at glint's place, shown only on the blade (the blue of JP_LIGHTS on unit 1).
void SetUpGlintCombiners()
{
    constexpr std::array<float, 4> BLUE = {0.0f, 0.0f, 1.0f, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, BLUE.data());
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    SetInput(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    SetInput(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    SetInput(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Stage 1: the alpha times the blade.
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    SetInput(GL_COMBINER1_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    SetInput(GL_COMBINER1_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_BLUE);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    SetFinalCombiner();
}

// The star where the glint is on the blade, flaring as it runs and brightest near the tip, slowly turning, kept to
// the blade. The program is on, its place the picture; place is the rider layer's.
void DrawGlint(float glint, float seconds, const LayerPlace &place)
{
    if (glint < 0.0f)
        return;
    Glint at = GlintPlace(glint, place);
    float flare = std::sin(glint * PI) * (0.6f + 0.4f * glint);
    float size = 70.0f + 90.0f * flare;
    float turn = seconds * 0.6f;
    float cosine = std::cos(turn) * size / 2.0f;
    float sine = std::sin(turn) * size / 2.0f;
    SetUpGlintCombiners();
    BindUnit(GL_TEXTURE0, textures.star);
    BindUnit(GL_TEXTURE1, textures.lights);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    SetPlainLook(1.0f, 0.96f, 0.88f, flare);
    SetParameter(Parameter::UNIT1, place.scale, place.scale, place.offsetX, place.offsetY);
    const float corners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    glBegin(GL_QUADS);
    for (const auto &corner : corners) {
        glTexCoord2f(corner[0] * 0.5f + 0.5f, corner[1] * 0.5f + 0.5f);
        glVertex2f(at.x + (corner[0] * cosine - corner[1] * sine) / PICTURE_WIDTH, at.y + (corner[0] * sine + corner[1] * cosine) / PICTURE_HEIGHT);
    }
    glEnd();
    glDisable(GL_BLEND);
    UnbindUnits();
    EndCombiners();
}

// --- The picture's layers

// Sets the glow parameters for the strike lighting the storm now (none when there is none), strength times its light.
void SetStrikeGlow(const Storm &storm, float strength)
{
    if (storm.strike == nullptr) {
        SetParameter(Parameter::GLOW_COLOUR, 0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    float x = 0.0f;
    float y = 0.0f;
    StrikeGlowPlace(*storm.strike, x, y);
    float glow = strength * storm.strikeLight;
    SetParameter(Parameter::GLOW_PLACE, x, y, 5.0f, 0.0f);
    SetParameter(Parameter::GLOW_COLOUR, 0.55f * glow, 0.65f * glow, 0.9f * glow, 0.0f);
}

// The slab's look for the layers: its shading and sheen, the vignette inside the picture.
void SetSlabLook(float red, float green, float blue, float alpha)
{
    SetPlainLook(red, green, blue, alpha);
    SetParameter(Parameter::LOOK, 1.0f, 0.55f, 0.0f, 0.0f);
    SetParameter(Parameter::VIGNETTE, 0.65f, 0.5f, 0.4f, 0.0f);
}

// The sky layer with its rolling clouds and the lightning's glow, alpha times opaque (less for the drop's trail).
void DrawSkyLayer(const Edges &edges, const Storm &storm, float seconds, float alpha)
{
    float light = 1.0f + 0.35f * storm.light;
    LayerPlace place = SkyPlace(seconds, edges);
    SetSlabLook(0.43f * light, 0.45f * light, 0.5f * light, alpha);
    SetParameter(Parameter::UNIT0, place.scale, place.scale, place.offsetX, place.offsetY);
    SetCloudUnits(seconds, 1.0f);
    SetStrikeGlow(storm, 0.45f);
    SetUpSkyCombiners(0.3f, CloudColour(storm.light));
    BindUnit(GL_TEXTURE0, textures.back);
    BindUnit(GL_TEXTURE1, textures.wideClouds);
    BindUnit(GL_TEXTURE2, textures.fineClouds);
    DrawGrid();
    UnbindUnits();
    EndCombiners();
}

// The rider and her horse over the sky, their hair, mane and tail in the wind, lit at their rim by the storm, the
// steel catching the lightning and the glint's sweep (sweep: where it is along the blade, 0 to 1; outside, none).
void DrawRiderLayer(const Storm &storm, float seconds, float sweep)
{
    float light = 1.0f + 0.25f * storm.light;
    LayerPlace place = RiderPlace(seconds);
    SetSlabLook(0.5f * light, 0.495f * light, 0.485f * light, 0.12f + 0.75f * std::min(storm.light, 1.2f));
    SetParameter(Parameter::UNIT0, place.scale, place.scale, place.offsetX, place.offsetY);
    SetParameter(Parameter::UNIT1, place.scale, place.scale, place.offsetX, place.offsetY);
    float gust = 0.75f + 0.25f * std::sin(seconds * 0.9f);
    SetParameter(Parameter::LOOK, 1.0f, 0.55f, 0.0045f * gust, seconds * 0.85f);
    SetStrikeGlow(storm, 0.18f);
    // The band runs up along the blade with the glint, across it.
    if (sweep >= 0.0f) {
        Glint glint = GlintPlace(sweep, place);
        SetParameter(Parameter::SWEEP, glint.alongX, glint.alongY, glint.x * glint.alongX + glint.y * glint.alongY, 0.9f);
    }
    float rim = 0.3f + 1.5f * std::min(storm.light, 1.3f);
    SetUpRiderCombiners({0.31f * rim, 0.37f * rim, 0.48f * rim, 1.0f}, {0.7f, 0.82f, 1.0f, 1.0f});
    BindUnit(GL_TEXTURE0, textures.front);
    BindUnit(GL_TEXTURE1, textures.lights);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawGrid();
    glDisable(GL_BLEND);
    UnbindUnits();
    EndCombiners();
}

// The rider alone, faint and added: the trail the picture leaves as it drops.
void DrawRiderGhost(float alpha)
{
    SetSlabLook(1.0f, 1.0f, 1.0f, alpha);
    SetUpLayerCombiners();
    BindUnit(GL_TEXTURE0, textures.front);
    DrawGrid();
    UnbindUnits();
    EndCombiners();
}

// --- The landing

// The spray the picture throws up from the floor as it lands, and its mist. Screen space, no program.
void DrawSpray(const Frame &frame, float sinceLanding, float brightness)
{
    constexpr int DROPS = 140;
    constexpr int PUFFS = 12;
    if (sinceLanding < 0.0f || sinceLanding > 2.2f)
        return;
    BeginScreen();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures.dot);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    float fade = 1.0f - Ease(sinceLanding, 0.6f, 2.2f);
    float halfWidth = PICTURE_WIDTH / 2.0f;
    glBegin(GL_QUADS);
    for (int puff = 0; puff < PUFFS; puff++) {
        float startX = SCREEN_WIDTH / 2.0f + (FixedRandom(puff, 21) * 2.0f - 1.0f) * halfWidth;
        float spread = 1.0f - std::exp(-sinceLanding * 2.0f);
        float x = startX + (startX - SCREEN_WIDTH / 2.0f) * 0.3f * spread - 40.0f * sinceLanding;
        float y = frame.bottom - 50.0f * spread;
        float size = 60.0f + 200.0f * spread * (0.6f + 0.4f * FixedRandom(puff, 22));
        glColor4f(0.7f, 0.78f, 0.92f, 0.22f * fade * (1.0f - spread * 0.5f) * brightness);
        glTexCoord2f(0.0f, 0.0f);
        glVertex2f(x - size, y - size * 0.45f);
        glTexCoord2f(1.0f, 0.0f);
        glVertex2f(x + size, y - size * 0.45f);
        glTexCoord2f(1.0f, 1.0f);
        glVertex2f(x + size, y + size * 0.45f);
        glTexCoord2f(0.0f, 1.0f);
        glVertex2f(x - size, y + size * 0.45f);
    }
    for (int drop = 0; drop < DROPS; drop++) {
        float share = FixedRandom(drop, 31) * 2.0f - 1.0f;
        float startX = SCREEN_WIDTH / 2.0f + share * halfWidth;
        // Thrown out from the edge and up, slowed by the air, pulled down, blown left.
        float throwX = share * 520.0f + 260.0f * (FixedRandom(drop, 33) - 0.5f);
        float throwY = -300.0f - 600.0f * FixedRandom(drop, 34);
        float drag = 1.4f;
        float slowed = (1.0f - std::exp(-drag * sinceLanding)) / drag;
        float x = startX + throwX * slowed - 60.0f * sinceLanding;
        float y = frame.bottom + throwY * slowed + 0.5f * 1400.0f * sinceLanding * sinceLanding;
        float velocityX = throwX * std::exp(-drag * sinceLanding) - 60.0f;
        float velocityY = throwY * std::exp(-drag * sinceLanding) + 1400.0f * sinceLanding;
        float speed = std::max(std::sqrt(velocityX * velocityX + velocityY * velocityY), 1.0f);
        float size = 2.5f + 4.0f * FixedRandom(drop, 35);
        float length = size + speed / 50.0f;
        float alongX = velocityX / speed * length / 2.0f;
        float alongY = velocityY / speed * length / 2.0f;
        float sideX = -velocityY / speed * size / 2.0f;
        float sideY = velocityX / speed * size / 2.0f;
        glColor4f(0.82f, 0.88f, 1.0f, 0.7f * fade * brightness);
        glTexCoord2f(0.0f, 0.0f);
        glVertex2f(x - alongX + sideX, y - alongY + sideY);
        glTexCoord2f(1.0f, 0.0f);
        glVertex2f(x + alongX + sideX, y + alongY + sideY);
        glTexCoord2f(1.0f, 1.0f);
        glVertex2f(x + alongX - sideX, y + alongY - sideY);
        glTexCoord2f(0.0f, 1.0f);
        glVertex2f(x - alongX - sideX, y - alongY - sideY);
    }
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The screen lit white for an instant by the strongest strikes. Screen space, no program.
void DrawFlash(float light)
{
    float amount = 0.22f * std::max(light - 0.7f, 0.0f);
    if (amount <= 0.0f)
        return;
    BeginScreen();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glColor4f(0.85f, 0.9f, 1.0f, std::min(amount, 0.5f));
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(SCREEN_WIDTH, 0.0f);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The part ends in white, the last strike's flash filling the screen: from WHITE_OUT_START it builds, eased, to full
// white a few frames before the end, so U2E (whose start costs a moment) starts on the white this leaves.
constexpr float WHITE_OUT_START = PART_SECONDS - 0.8f;
constexpr float WHITE_OUT_FULL = PART_SECONDS - 0.06f;

void DrawWhiteOut(float seconds)
{
    float white = Ease(seconds, WHITE_OUT_START, WHITE_OUT_FULL);
    if (white <= 0.0f)
        return;
    render::BeginScreenSpace();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1.0f, 1.0f, 1.0f, white);
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(SCREEN_WIDTH, 0.0f);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glEnd();
    glDisable(GL_BLEND);
}

// --- Loading

bool ready = false;        // the textures, the grid and the program are made
bool startQueued = false;  // QueueJellyStart has queued the start's steps
bool started = false;      // and they have run
demo::preparation::Ticket startTicket = 0;

// Draws with each texture once, invisibly: the first draw with a new texture costs its upload, which would otherwise
// stall a frame of the drop.
void TouchTextures()
{
    const std::array all = {textures.front, textures.back, textures.lights, textures.backdrop, textures.wideClouds,
                            textures.fineClouds, textures.dot, textures.star};
    render::BeginScreenSpace();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ZERO, GL_ONE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    for (GLuint texture : all) {
        glBindTexture(GL_TEXTURE_2D, texture);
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
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

void StartReadingArt()
{
    if (artQueued || textures.front != 0)
        return;
    artQueued = true;
    artTicket = demo::preparation::RunInBackground(ReadArt);
}

// Waits for the art and makes the textures from it, letting it go; false when a layer is missing.
bool MakeArtTextures()
{
    StartReadingArt();
    demo::preparation::Finish(artTicket);
    artQueued = false;
    // Each layer's texels go once its texture is made: assigned an empty one, which lets the memory go.
    textures.front = render::MakeRawArtTexture(art.front);
    art.front = render::RawArtTexels{};
    textures.back = render::MakeRawArtTexture(art.back);
    art.back = render::RawArtTexels{};
    textures.lights = render::MakeRawArtTexture(art.lights);
    art.lights = render::RawArtTexels{};
    textures.backdrop = render::MakeRawArtTexture(art.backdrop);
    art.backdrop = render::RawArtTexels{};
    return textures.front != 0 && textures.back != 0 && textures.lights != 0 && textures.backdrop != 0;
}

// The rest of the start, after the textures: the grid, the glint's path, the program and the bolts.
void FinishStart()
{
    MakeGrid();
    art.wind = std::vector<uint8_t>();
    if (art.blade.size() == sizeof(bladePath))
        std::memcpy(bladePath.data(), art.blade.data(), sizeof(bladePath));
    art.blade = std::vector<uint8_t>();
    pictureProgram = MakePictureProgram();
    ready = ready && pictureProgram != 0;
    for (size_t strike = 0; strike < STRIKES.size(); strike++)
        boltLines[strike] = STRIKES[strike].bolt ? BoltLines(STRIKES[strike]) : std::vector<std::vector<float>>{};
    started = true;
}

void FreeTextures()
{
    const std::array all = {textures.front, textures.back, textures.lights, textures.backdrop, textures.wideClouds,
                            textures.fineClouds, textures.dot, textures.star};
    glDeleteTextures(static_cast<GLsizei>(all.size()), all.data());
    textures = Textures{};
}

}  // namespace

namespace parts {

void PreloadJellyPicture()
{
    StartReadingArt();
}

void QueueJellyStart()
{
    if (startQueued)
        return;
    startQueued = true;
    StartReadingArt();
    // A step a frame, each short: the spring, the art's textures, the clouds, the rest.
    static_cast<void>(demo::preparation::RunBetweenFrames([] {
        RunJellySpring();
    }));
    static_cast<void>(demo::preparation::RunBetweenFrames([] {
        ready = MakeArtTextures();
    }));
    static_cast<void>(demo::preparation::RunBetweenFrames([] {
        textures.wideClouds = MakeCloudTexture(61, 1.9f);
    }));
    static_cast<void>(demo::preparation::RunBetweenFrames([] {
        textures.fineClouds = MakeCloudTexture(83, 2.4f);
        textures.dot = render::MakeSoftDotTexture(32);
        textures.star = MakeStarTexture();
    }));
    startTicket = demo::preparation::RunBetweenFrames([] {
        FinishStart();
    });
}

bool DrawJellyAhead(double seconds)
{
    if (!started || !demo::preparation::IsFinished(startTicket))
        return false;
    DrawJellyPicture(demo::PartTime{"JPLOGO", seconds, 0.0, seconds * demo::VGA_HZ});
    return true;
}

void StartJellyPicture()
{
    // The dissolve from 3DSINFLD is over (render/frame_handover.hpp).
    render::FreeHandover();
    QueueJellyStart();
    demo::preparation::Finish(startTicket);
    if (ready)
        TouchTextures();
}

void DrawJellyPicture(const demo::PartTime &time)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!ready) {
        DrawPlaceholder(time);
        return;
    }
    auto seconds = static_cast<float>(time.seconds);
    Edges edges = EdgesAt(time.seconds);
    Frame frame = FrameOf(edges);
    Storm storm = StormAt(seconds);
    float rainLight = 1.0f + 1.5f * storm.light;
    float shown = std::clamp(edges.bottom, 0.0f, 1.0f);
    // The thunderclap shakes the screen as the picture lands.
    shakeDown = 0.0f;
    if (storm.sinceLanding >= 0.0f)
        shakeDown = 7.0f * std::exp(-storm.sinceLanding * 7.0f) * std::sin(storm.sinceLanding * 55.0f);
    // Behind the picture: the backdrop, its rain, the landing's burst of light.
    BeginProgram();
    DrawBackdrop(frame, storm, seconds, shown);
    EndProgram();
    DrawScreenRain(BACKDROP_RAIN, seconds, rainLight * 0.7f);
    DrawLandingBurst(frame, storm.sinceLanding);
    // The picture: while it drops, a trail of fainter copies above it, then the sky, the bolt, far rain, the rider,
    // the glint, mid rain. Before its drop it is not drawn: its frame would show along the top of the storm.
    bool dropping = time.seconds >= DROP_START;
    BeginProgram();
    if (dropping && seconds < static_cast<float>(JELLY_START)) {
        float speed = DropSpeedAt(time.seconds);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        for (int copy = 3; copy >= 1; copy--) {
            float behind = speed * 0.022f * static_cast<float>(copy);
            PlaceOnPicture(FrameOf(Edges{edges.top - behind, edges.bottom - behind}));
            DrawSkyLayer(edges, storm, seconds, 0.22f / static_cast<float>(copy));
            DrawRiderGhost(0.22f / static_cast<float>(copy));
        }
        glDisable(GL_BLEND);
    }
    if (dropping) {
        PlaceOnPicture(frame);
        DrawSkyLayer(edges, storm, seconds, 1.0f);
        DrawBolt(storm, seconds);
        DrawPictureRain(FAR_RAIN, seconds, rainLight);
        float glint = GlintAt(seconds);
        DrawRiderLayer(storm, seconds, glint < 0.0f ? -1.0f : glint);
        DrawGlint(glint, seconds, RiderPlace(seconds));
        DrawPictureRain(MID_RAIN, seconds, rainLight);
    }
    EndProgram();
    // In front: the spray, near rain, the flash.
    DrawSpray(frame, storm.sinceLanding, rainLight);
    DrawScreenRain(NEAR_RAIN, seconds, rainLight);
    DrawFlash(storm.light);
    DrawWhiteOut(seconds);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

void StopJellyPicture()
{
    if (artQueued) {
        demo::preparation::Finish(artTicket);
        artQueued = false;
    }
    art = Art{};
    FreeTextures();
    glDeleteBuffers(1, &gridBuffer);
    gridBuffer = 0;
    gridStrip = std::vector<GLushort>();
    glDeleteProgramsARB(1, &pictureProgram);
    pictureProgram = 0;
    for (std::vector<std::vector<float>> &lines : boltLines)
        lines = std::vector<std::vector<float>>();
    ready = false;
    startQueued = false;
    started = false;
}

}  // namespace parts
