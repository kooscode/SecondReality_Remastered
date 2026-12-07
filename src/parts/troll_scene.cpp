// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The troll (troll_scene.hpp): the remastered picture of the 1993 troll split at build time into depth layers
// (tools/troll_layers.py), drawn back to front with a camera that moves the nearer layers more:
//
// - the sky with twinkling stars and a faint aurora (ALKU's, alku.cpp, echoed), the mountains over them;
// - valley mist drifting across the mountains, the landing's light burst and shockwave behind the troll, far snow;
// - the troll and his rock, a cold rim light on his edges, a slow breath of light across his armour, the landing's
//   zoom blur;
// - the snow he kicks up, mid and near snow in gusts (scene/snow_storm.hpp: the near flakes large, soft and streaked), ground
//   fog, and a cool vignette.
//
// While it slides in, each layer is drawn several times along its motion: a shutter's blur.

#include "parts/troll_scene.hpp"

#include "demo/preparation.hpp"

#include <GL/gl.h>
#include <GL/glext.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <xodk.hpp>

#include "render/noise.hpp"
#include "render/raw_art.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "render/vertex_batch.hpp"
#include "scene/snow_storm.hpp"

namespace parts {

namespace {


constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr float TAU = 6.2831853f;

// The troll's layer covers this box of the screen (tools/troll_layers.py's FRONT_BOX).
constexpr float FRONT_LEFT = 256.0f;
constexpr float FRONT_RIGHT = 1120.0f;

// How far each depth moves with the camera: 0 not at all (the sky at infinity), 1 as the troll.
constexpr float BACK_DEPTH = 0.3f;
constexpr float MIST_DEPTH = 0.55f;
constexpr float FRONT_DEPTH = 1.0f;
constexpr float NEAR_DEPTH = 1.5f;

// The background is drawn this much larger than the screen, so the camera's drift and the shake show no edge.
constexpr float BACK_OVERSCAN = 1.04f;

// How long the landing's zoom blur lasts after landing, in seconds.
constexpr float ZOOM_BLUR_SECONDS = 0.5f;

// How long the shockwave in the air lasts after landing.
constexpr float AIR_SHOCKWAVE_SECONDS = 0.8f;

// How long the snow he kicks up as he lands, and its powder, last after landing.
constexpr float KICKED_SECONDS = 3.0f;

// The troll's box is drawn as a grid of LIGHT_GRID x LIGHT_GRID cells (his lights vary across it); cellsEmpty says, for
// the troll, his rim light and his shine (TROLL_FRONT, TROLL_RIM, TROLL_SHINE), which cells have nothing in them:
// neither the troll's alpha nor the lights' colour above nothing, a few texels round each cell included. Filled as the
// layers load; none empty until then.
constexpr int LIGHT_GRID = 12;
using CellsEmpty = std::array<bool, LIGHT_GRID * LIGHT_GRID>;
std::array<CellsEmpty, 3> cellsEmpty = {};

// The textures, 0 until loaded.
struct Textures {
    GLuint back = 0;
    GLuint front = 0;
    GLuint rim = 0;
    GLuint shine = 0;
    GLuint flake = 0;
    GLuint mist = 0;
    GLuint aurora = 0;
    GLuint ring = 0;
    GLuint vignette = 0;
};

Textures textures;

// Whether the scene being drawn has the vignette on unit 1.
bool vignetted = false;

// The landing's light, shockwaves and powder are large and soft: drawn into targets SOFT_SCALE times smaller each way (a
// sixteenth of the fill), then added over the screen (DrawSoftly). One for the light behind him, one for what is in
// front of him.
constexpr int SOFT_SCALE = 4;
std::array<render::RenderTarget, 2> softTargets;

// The scene's transform as DrawTrollScene set it (the camera's jolt and roll), for the shockwave in the air drawn
// within the nearer layers' soft target.
std::array<GLfloat, 16> sceneTransform = {};

// Smooth 0 to 1 as value goes from start to end.
float Ease(float value, float start, float end)
{
    float share = std::clamp((value - start) / (end - start), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

// A number 0 to 1 fixed by item and which: where a flake or a star starts, how near it is, its phase.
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

// --- Textures

GLuint MakeTexture(GLenum format, int width, int height, const std::vector<uint8_t> &texels, GLint wrap)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), width, height, 0, format, GL_UNSIGNED_BYTE, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return texture;
}

// Mist: soft noise, tiling both ways.
std::vector<uint8_t> MakeMistTexels()
{
    constexpr int SIZE = 128;
    std::vector<uint8_t> alpha(static_cast<size_t>(SIZE * SIZE));
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float value = std::clamp((render::TiledNoise(x, y, SIZE, 47) - 0.3f) * 1.8f, 0.0f, 1.0f);
            alpha[static_cast<size_t>(y * SIZE + x)] = static_cast<uint8_t>(255.0f * value);
        }
    }
    return alpha;
}

// The aurora's curtain, as ALKU's: rays across, bright at its foot (the bottom row) and fading upward.
std::vector<uint8_t> MakeAuroraTexels()
{
    constexpr int WIDTH = 256;
    constexpr int HEIGHT = 64;
    std::vector<uint8_t> alpha(static_cast<size_t>(WIDTH * HEIGHT));
    for (int y = 0; y < HEIGHT; y++) {
        float up = static_cast<float>(y) / (HEIGHT - 1);
        float profile = std::pow(up, 2.2f) * (1.0f - Ease(up, 0.88f, 1.0f));
        for (int x = 0; x < WIDTH; x++) {
            float rays = render::TiledNoise(x, 0, WIDTH, 13) * 0.6f + render::TiledNoise(x * 3 % WIDTH, 1, WIDTH, 19) * 0.4f;
            rays = std::clamp((rays - 0.3f) * 2.2f, 0.0f, 1.0f);
            alpha[static_cast<size_t>(y * WIDTH + x)] = static_cast<uint8_t>(255.0f * profile * (0.35f + 0.65f * rays));
        }
    }
    return alpha;
}

// The shockwave: a bright thin ring at 80% of the radius with a soft glow inside it.
std::vector<uint8_t> MakeRingTexels()
{
    constexpr int SIZE = 128;
    std::vector<uint8_t> alpha(static_cast<size_t>(SIZE * SIZE));
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float dx = (static_cast<float>(x) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float dy = (static_cast<float>(y) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float radius = std::sqrt(dx * dx + dy * dy);
            float ring = std::exp(-std::pow((radius - 0.8f) / 0.07f, 2.0f));
            float inside = radius < 0.8f ? 0.25f * std::pow(radius / 0.8f, 3.0f) : 0.0f;
            float value = std::min(1.0f, ring + inside) * (1.0f - Ease(radius, 0.9f, 1.0f));
            alpha[static_cast<size_t>(y * SIZE + x)] = static_cast<uint8_t>(255.0f * value);
        }
    }
    return alpha;
}

// The vignette, multiplied over the screen: white in the middle, a cool dark blue in the corners.
std::vector<uint8_t> MakeVignetteTexels()
{
    constexpr int SIZE = 64;
    std::vector<uint8_t> texels(static_cast<size_t>(SIZE * SIZE * 3));
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float dx = (static_cast<float>(x) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float dy = (static_cast<float>(y) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float edge = Ease(std::sqrt(dx * dx * 0.8f + dy * dy), 0.45f, 1.45f);
            const float corner[3] = {0.3f, 0.38f, 0.52f};
            for (int channel = 0; channel < 3; channel++) {
                float value = 1.0f + (corner[channel] - 1.0f) * edge;
                texels[static_cast<size_t>((y * SIZE + x) * 3 + channel)] = static_cast<uint8_t>(255.0f * value);
            }
        }
    }
    return texels;
}

// --- The camera

// The camera's drift since landing: a slow push in towards the troll's chest and a drift left and down, the nearer
// layers moving more; and on landing a punch in that recoils.
struct Camera {
    float panX;
    float panY;
    float zoom;
};

Camera CameraAt(float secondsSinceLanding)
{
    float held = std::max(secondsSinceLanding, 0.0f);
    float punch = secondsSinceLanding >= 0.0f ? 0.06f * std::exp(-held * 6.0f) * std::cos(held * 9.0f) : 0.0f;
    return Camera{-2.6f * held, 1.6f * held, 1.0f + 0.007f * held + punch};
}

// Points drawing at a layer depth's place: moved by the camera's pan and zoomed about its centre in proportion to
// depth, slid right by slide, at base scale. Pop with glPopMatrix.
void PushLayer(const Camera &camera, float depth, float slide, float scale)
{
    float zoom = (1.0f + (camera.zoom - 1.0f) * depth) * scale;
    glPushMatrix();
    glTranslatef(640.0f + camera.panX * depth + slide, 300.0f + camera.panY * depth, 0.0f);
    glScalef(zoom, zoom, 1.0f);
    glTranslatef(-640.0f, -300.0f, 0.0f);
}

void DrawTexturedRectangle(float left, float top, float right, float bottom)
{
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(left, top);
    glTexCoord2f(1.0f, 0.0f);
    glVertex2f(right, top);
    glTexCoord2f(1.0f, 1.0f);
    glVertex2f(right, bottom);
    glTexCoord2f(0.0f, 1.0f);
    glVertex2f(left, bottom);
}

// DrawTexturedRectangle's corners added to the vertex batch.
void BatchRectangle(float left, float top, float right, float bottom)
{
    render::AddBatchVertex(left, top, 0.0f, 0.0f);
    render::AddBatchVertex(right, top, 1.0f, 0.0f);
    render::AddBatchVertex(right, bottom, 1.0f, 1.0f);
    render::AddBatchVertex(left, bottom, 0.0f, 1.0f);
}

void BindTexture(GLuint texture)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

// --- The vignette: a cool darkening towards the corners, multiplied into every layer as it is drawn (the layers blend
// linearly, so this is the vignette over the finished picture) instead of a pass of its own over the screen. A texture
// unit holds the vignette, its coordinates the screen place of each point (eye-linear texture generation: the scene's
// eye space is the screen's pixels).


void StartVignette(GLenum unit)
{
    const GLfloat across[4] = {1.0f / SCREEN_WIDTH, 0.0f, 0.0f, 0.0f};
    const GLfloat down[4] = {0.0f, 1.0f / SCREEN_HEIGHT, 0.0f, 0.0f};
    glActiveTexture(unit);
    glBindTexture(GL_TEXTURE_2D, textures.vignette);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    // The planes are taken through the modelview matrix of the moment: the screen's own.
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    glTexGenfv(GL_S, GL_EYE_PLANE, across);
    glTexGenfv(GL_T, GL_EYE_PLANE, down);
    glPopMatrix();
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glActiveTexture(GL_TEXTURE0);
}

void StopVignette(GLenum unit)
{
    glActiveTexture(unit);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
}

// --- The sky

constexpr int STARS = 240;

// Twinkling stars over the sky, above the mountains' ridge (the background layer, drawn over them, covers those below it),
// added.
void DrawStars(float seconds)
{
    constexpr std::array SIZES = {3.0f, 4.5f, 7.0f};
    std::array<std::array<float, STARS * 2>, 3> positions;
    std::array<std::array<float, STARS * 4>, 3> colours;
    std::array<size_t, 3> counts = {};
    for (int star = 0; star < STARS; star++) {
        float x = -40.0f + 1360.0f * FixedRandom(star, 1);
        float y = 380.0f * FixedRandom(star, 2) * FixedRandom(star, 3);
        float kind = FixedRandom(star, 4);
        size_t size = kind < 0.7f ? 0 : kind < 0.94f ? 1 : 2;
        float twinkle = 0.5f + 0.5f * std::sin(seconds * (1.5f + 4.0f * FixedRandom(star, 5)) + TAU * FixedRandom(star, 6));
        float brightness = (0.45f + 0.55f * FixedRandom(star, 7)) * twinkle * twinkle;
        float warmth = FixedRandom(star, 8);
        size_t index = counts[size]++;
        positions[size][index * 2] = x;
        positions[size][index * 2 + 1] = y;
        const float colour[4] = {0.75f + 0.25f * warmth, 0.82f + 0.1f * warmth, 1.0f - 0.2f * warmth, brightness};
        std::copy(colour, colour + 4, &colours[size][index * 4]);
    }
    render::BeginDots(textures.flake, 1.0f);
    const GLfloat constantSize[3] = {1.0f, 0.0f, 0.0f};
    glPointParameterfv(GL_POINT_DISTANCE_ATTENUATION, constantSize);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    for (size_t size = 0; size < SIZES.size(); size++) {
        if (counts[size] == 0)
            continue;
        glPointSize(SIZES[size]);
        glVertexPointer(2, GL_FLOAT, 0, positions[size].data());
        glColorPointer(4, GL_FLOAT, 0, colours[size].data());
        glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(counts[size]));
    }
    // The brightest once more, large and faint: their glow.
    for (size_t index = 3; index < counts[2] * 4; index += 4)
        colours[2][index] *= 0.2f;
    glPointSize(24.0f);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(counts[2]));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    render::EndDots();
}

// A curtain of the aurora: its foot's height, how tall, its colours at its foot and top, how it waves, how strong.
struct Curtain {
    float foot;
    float height;
    float footColour[3];
    float topColour[3];
    float waveLength;
    float waveSpeed;
    float strength;
};

constexpr std::array CURTAINS = {
    Curtain{250.0f, 220.0f, {0.2f, 1.0f, 0.55f}, {0.35f, 0.5f, 1.0f}, 560.0f, 0.3f, 0.75f},
    Curtain{205.0f, 170.0f, {0.6f, 0.3f, 1.0f}, {1.0f, 0.35f, 0.7f}, 780.0f, -0.22f, 0.55f},
};

// Added over what is there.
void DrawAurora(float seconds, float visibility)
{
    constexpr int SEGMENTS = 40;
    BindTexture(textures.aurora);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    for (const Curtain &curtain : CURTAINS) {
        for (int segment = 0; segment <= SEGMENTS; segment++) {
            float x = -80.0f + (SCREEN_WIDTH + 160.0f) * static_cast<float>(segment) / SEGMENTS;
            float phase = x / curtain.waveLength * TAU + seconds * curtain.waveSpeed;
            float foot = curtain.foot + 34.0f * std::sin(phase) + 14.0f * std::sin(phase * 2.3f + 1.7f);
            float sway = 40.0f * std::sin(phase * 0.7f + seconds * 0.35f);
            float strength = 0.45f + 0.55f * std::sin(x * 0.004f - seconds * 0.25f + curtain.waveLength);
            float alpha = curtain.strength * std::max(0.0f, strength) * visibility;
            float u = x / 900.0f + seconds * 0.006f;
            render::SetBatchColour(curtain.footColour[0], curtain.footColour[1], curtain.footColour[2], alpha);
            render::AddBatchVertex(x, foot, u, 1.0f);
            render::SetBatchColour(curtain.topColour[0], curtain.topColour[1], curtain.topColour[2], alpha);
            render::AddBatchVertex(x + sway, foot - curtain.height, u + 0.02f, 0.0f);
        }
        render::DrawBatch(GL_TRIANGLE_STRIP);
    }
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The background picture (sky and mountains, the troll painted out), copies times its colour each.
void DrawBackPicture(float brightness)
{
    float halfWidth = SCREEN_WIDTH / 2.0f;
    float halfHeight = SCREEN_HEIGHT / 2.0f;
    BindTexture(textures.back);
    glColor4f(brightness, brightness, brightness, 1.0f);
    glBegin(GL_QUADS);
    DrawTexturedRectangle(640.0f - halfWidth, 360.0f - halfHeight, 640.0f + halfWidth, 360.0f + halfHeight);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// --- Mist

// A band of mist from top to bottom, densest in its middle, its texture tile tile pixels wide, moving with wind.
void DrawMistBand(float top, float bottom, float tile, float wind, float seconds, float alpha)
{
    float u = seconds * wind / tile;
    float v = seconds * 0.012f;
    float middle = (top + bottom) / 2.0f;
    float across = (SCREEN_WIDTH + 80.0f) / tile;
    float down = (bottom - top) / tile * 2.5f;
    const float rows[3][2] = {{top, 0.0f}, {middle, 1.0f}, {bottom, 0.0f}};
    glBegin(GL_QUADS);
    for (int row = 0; row < 2; row++) {
        float v0 = v + down * static_cast<float>(row) / 2.0f;
        float v1 = v + down * static_cast<float>(row + 1) / 2.0f;
        glColor4f(0.6f, 0.68f, 0.84f, alpha * rows[row][1]);
        glTexCoord2f(u, v0);
        glVertex2f(-40.0f, rows[row][0]);
        glTexCoord2f(u + across, v0);
        glVertex2f(SCREEN_WIDTH + 40.0f, rows[row][0]);
        glColor4f(0.6f, 0.68f, 0.84f, alpha * rows[row + 1][1]);
        glTexCoord2f(u + across, v1);
        glVertex2f(SCREEN_WIDTH + 40.0f, rows[row + 1][0]);
        glTexCoord2f(u, v1);
        glVertex2f(-40.0f, rows[row + 1][0]);
    }
    glEnd();
}

// --- The landing

// Draws what draw draws (with the transform of the moment) into target at a quarter size, then adds it over the screen's
// rows from the one draw returns (less a margin for the camera's movement) down, vignetted. Only while vignetted (the
// scene drawn for the screen); for the glow's small capture draw draws directly.
template <typename Draw>
void DrawSoftly(const render::RenderTarget &target, Draw draw)
{
    if (!vignetted || target.framebuffer == 0) {
        static_cast<void>(draw());
        return;
    }
    StopVignette(GL_TEXTURE1);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glViewport(0, 0, target.width, target.height);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    float highest = draw();
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, static_cast<GLsizei>(SCREEN_WIDTH), static_cast<GLsizei>(SCREEN_HEIGHT));
    StartVignette(GL_TEXTURE1);
    float top = std::clamp(highest - 80.0f, 0.0f, SCREEN_HEIGHT);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    BindTexture(target.texture);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    // The target's rows run up from the screen's bottom.
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 1.0f - top / SCREEN_HEIGHT);
    glVertex2f(0.0f, top);
    glTexCoord2f(1.0f, 1.0f - top / SCREEN_HEIGHT);
    glVertex2f(SCREEN_WIDTH, top);
    glTexCoord2f(1.0f, 0.0f);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glPopMatrix();
}

// The light burst behind the troll as he lands, and the shockwave running out over the valley.
void DrawBurstLight(float sinceLanding)
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    BindTexture(textures.flake);
    float burst = std::exp(-sinceLanding * 4.0f);
    glBegin(GL_QUADS);
    glColor4f(1.0f, 0.92f, 0.8f, 0.5f * burst);
    DrawTexturedRectangle(640.0f - 900.0f, 420.0f - 420.0f, 640.0f + 900.0f, 420.0f + 420.0f);
    glColor4f(0.7f, 0.85f, 1.0f, 0.6f * burst);
    DrawTexturedRectangle(640.0f - 420.0f, 330.0f - 260.0f, 640.0f + 420.0f, 330.0f + 260.0f);
    glEnd();
    BindTexture(textures.ring);
    float radius = 1500.0f * (1.0f - std::exp(-sinceLanding * 2.6f));
    float fade = std::pow(std::max(0.0f, 1.0f - sinceLanding / 1.6f), 2.0f);
    glBegin(GL_QUADS);
    glColor4f(0.75f, 0.88f, 1.0f, 0.85f * fade);
    DrawTexturedRectangle(640.0f - radius, 545.0f - radius * 0.28f, 640.0f + radius, 545.0f + radius * 0.28f);
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

void DrawLandingBurst(float sinceLanding)
{
    if (sinceLanding < 0.0f || sinceLanding > 1.6f)
        return;
    DrawSoftly(softTargets[0], [sinceLanding]() {
        DrawBurstLight(sinceLanding);
        return 0.0f;
    });
}

// The shockwave in the air, in front of everything: a ring of light rushing out from his chest.
void DrawAirShockwave(float sinceLanding)
{
    if (sinceLanding < 0.0f || sinceLanding > AIR_SHOCKWAVE_SECONDS)
        return;
    float radius = 1300.0f * (1.0f - std::exp(-sinceLanding * 4.5f));
    float fade = std::pow(1.0f - sinceLanding / AIR_SHOCKWAVE_SECONDS, 2.0f);
    BindTexture(textures.ring);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_QUADS);
    glColor4f(0.8f, 0.9f, 1.0f, 0.5f * fade);
    DrawTexturedRectangle(640.0f - radius, 300.0f - radius * 0.8f, 640.0f + radius, 300.0f + radius * 0.8f);
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The troll

void DrawFrontQuad()
{
    glBegin(GL_QUADS);
    DrawTexturedRectangle(FRONT_LEFT, 0.0f, FRONT_RIGHT, SCREEN_HEIGHT);
    glEnd();
}

// The troll and his rock, blended over what is behind them by their matte.
void DrawFrontPicture(float red, float green, float blue, float alpha)
{
    BindTexture(textures.front);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(red, green, blue, alpha);
    DrawFrontQuad();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The cold rim light's strength on his edges, brighter for the landing's burst behind him.
float RimStrength(float sinceLanding, float seconds)
{
    float strength = 0.55f * Ease(sinceLanding, 0.1f, 1.4f) * (0.85f + 0.15f * std::sin(seconds * 0.9f));
    if (sinceLanding >= 0.0f)
        strength += 1.4f * std::exp(-sinceLanding * 3.5f);
    return std::max(strength, 0.0f);
}

// The troll's lights, added over him: the cold rim light on his edges, and a breath of light across his armour, a glow
// that rises and falls and a sheen sweeping over the steel diagonally once every few seconds. With withFront, the troll
// himself in the same pass, blended over what is behind him by his matte, the lights added on top: one pass over his
// box instead of three. Units 0 to 2 hold the troll, the rim light and the shine; the register combiners add the rim
// times its colour and the shine times the grid's light (both halved, the stage doubling them), then the troll times
// his matte.
void DrawTrollWithLights(float sinceLanding, float seconds, bool withFront)
{
    constexpr int COLUMNS = LIGHT_GRID;
    constexpr int ROWS = LIGHT_GRID;
    float rim = RimStrength(sinceLanding, seconds);
    float visibility = Ease(sinceLanding, 0.3f, 1.6f);
    if (!withFront && rim <= 0.0f && visibility <= 0.0f)
        return;
    float breath = 0.14f + 0.1f * std::sin(seconds * 1.3f);
    float sweep = std::fmod(seconds * 0.28f, 1.0f) * 2.2f - 0.6f;
    // The vignette moves to unit 3 for the pass, multiplied in by the final combiner.
    if (vignetted) {
        StopVignette(GL_TEXTURE1);
        StartVignette(GL_TEXTURE3);
    }
    const std::array<GLuint, 3> units = {withFront ? textures.front : textures.rim, textures.rim, textures.shine};
    for (int unit = 2; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, units[static_cast<size_t>(unit)]);
        glEnable(GL_TEXTURE_2D);
    }
    const GLfloat rimColour[4] = {0.5f * rim / 2.0f, 0.68f * rim / 2.0f, 1.0f * rim / 2.0f, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, rimColour);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE2_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Stage 1: the troll times his matte, plus the lights (or the lights alone).
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_A_NV, withFront ? GL_TEXTURE0_ARB : GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_B_NV, withFront ? GL_TEXTURE0_ARB : GL_ZERO, GL_UNSIGNED_IDENTITY_NV, withFront ? GL_ALPHA : GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, vignetted ? GL_TEXTURE3_ARB : GL_ZERO, vignetted ? GL_UNSIGNED_IDENTITY_NV : GL_UNSIGNED_INVERT_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, withFront ? GL_TEXTURE0_ARB : GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // The light at each point of the grid, then the grid as quads.
    std::array<float, (COLUMNS + 1) * (ROWS + 1)> lights;
    for (int row = 0; row <= ROWS; row++) {
        for (int column = 0; column <= COLUMNS; column++) {
            float across = 0.6f * static_cast<float>(column) / COLUMNS + 0.4f * static_cast<float>(row) / ROWS - sweep;
            float light = visibility <= 0.0f ? 0.0f : visibility * (breath + 0.9f * std::exp(-across * across / 0.012f)) / 2.0f;
            lights[static_cast<size_t>(row * (COLUMNS + 1) + column)] = light;
        }
    }
    for (int row = 0; row < ROWS; row++) {
        for (int column = 0; column < COLUMNS; column++) {
            // A cell with nothing of him and none of his lights changes nothing.
            auto cell = static_cast<size_t>(row * COLUMNS + column);
            if (!(withFront && !cellsEmpty[0][cell]) && !(rim > 0.0f && !cellsEmpty[1][cell]) && !(visibility > 0.0f && !cellsEmpty[2][cell]))
                continue;
            const int corners[4][2] = {{column, row}, {column + 1, row}, {column + 1, row + 1}, {column, row + 1}};
            for (const auto &corner : corners) {
                float u = static_cast<float>(corner[0]) / COLUMNS;
                float v = static_cast<float>(corner[1]) / ROWS;
                float light = lights[static_cast<size_t>(corner[1] * (COLUMNS + 1) + corner[0])];
                render::SetBatchColour(0.45f * light, 0.65f * light, 1.0f * light, 1.0f);
                render::AddBatchVertex(FRONT_LEFT + (FRONT_RIGHT - FRONT_LEFT) * u, SCREEN_HEIGHT * v, u, v);
            }
        }
    }
    render::DrawBatch(GL_QUADS, 3);
    glDisable(GL_BLEND);
    glDisable(GL_REGISTER_COMBINERS_NV);
    for (int unit = 2; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisable(GL_TEXTURE_2D);
    }
    if (vignetted) {
        StopVignette(GL_TEXTURE3);
        StartVignette(GL_TEXTURE1);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The landing's zoom blur: the troll copied a little larger and fainter, each time, rushing out of him. A copy fainter
// than FAINTEST_COPY (a few pixels out, under the landing's light) is left out.
constexpr float FAINTEST_COPY = 0.04f;

void DrawZoomBlur(float sinceLanding)
{
    if (sinceLanding < 0.0f || sinceLanding > ZOOM_BLUR_SECONDS)
        return;
    float strength = std::exp(-sinceLanding * 7.0f);
    for (int copy = 1; copy <= 4; copy++) {
        if (0.45f * strength / static_cast<float>(copy) < FAINTEST_COPY)
            break;
        float zoom = 1.0f + 0.014f * static_cast<float>(copy) * strength;
        glPushMatrix();
        glTranslatef(640.0f, 330.0f, 0.0f);
        glScalef(zoom, zoom, 1.0f);
        glTranslatef(-640.0f, -330.0f, 0.0f);
        DrawFrontPicture(1.0f, 1.0f, 1.0f, 0.45f * strength / static_cast<float>(copy));
        glPopMatrix();
    }
}

// --- Snow

// The powder: puffs of it spreading from under his feet. Returns the highest screen row they reach.
float DrawPuffs(float sinceLanding, float brightness)
{
    constexpr int PUFFS = 14;
    BindTexture(textures.flake);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    float fade = 1.0f - Ease(sinceLanding, 1.2f, KICKED_SECONDS);
    float highest = SCREEN_HEIGHT;
    for (int puff = 0; puff < PUFFS; puff++) {
        float startX = 400.0f + 640.0f * FixedRandom(puff, 21);
        float spread = 1.0f - std::exp(-sinceLanding * 2.5f);
        float x = startX + (startX - 720.0f) * 0.5f * spread + 30.0f * sinceLanding;
        float y = 560.0f + 20.0f * FixedRandom(puff, 22) - 70.0f * spread;
        float size = 80.0f + 260.0f * spread * (0.6f + 0.4f * FixedRandom(puff, 23));
        render::SetBatchColour(0.75f, 0.82f, 0.95f, 0.28f * fade * (1.0f - spread * 0.5f) * brightness);
        BatchRectangle(x - size, y - size * 0.6f, x + size, y + size * 0.6f);
        highest = std::min(highest, y - size * 0.6f);
    }
    render::DrawBatch(GL_QUADS);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    return highest;
}

// The flakes he kicks up: thrown from under his feet, streaked by their speed.
void DrawKickedFlakes(float sinceLanding, float brightness)
{
    constexpr int FLAKES = 150;
    BindTexture(textures.flake);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    float fade = 1.0f - Ease(sinceLanding, 1.2f, KICKED_SECONDS);
    for (int flake = 0; flake < FLAKES; flake++) {
        float startX = 380.0f + 680.0f * FixedRandom(flake, 31);
        float startY = 545.0f + 30.0f * FixedRandom(flake, 32);
        // Thrown out from under his feet and up, slowed by the air, pulled down, blown by the wind.
        float throwX = (startX - 720.0f) * 2.2f + 220.0f * (FixedRandom(flake, 33) - 0.5f);
        float throwY = -260.0f - 520.0f * FixedRandom(flake, 34);
        float drag = 1.6f;
        float slowed = (1.0f - std::exp(-drag * sinceLanding)) / drag;
        float x = startX + throwX * slowed + 40.0f * sinceLanding;
        float y = startY + throwY * slowed + 0.5f * 260.0f * sinceLanding * sinceLanding;
        float velocityX = throwX * std::exp(-drag * sinceLanding) + 40.0f;
        float velocityY = throwY * std::exp(-drag * sinceLanding) + 260.0f * sinceLanding;
        float size = 3.0f + 8.0f * FixedRandom(flake, 35);
        scene::AddSnowStreak(x, y, size, velocityX, velocityY, 0.9f * fade * brightness);
    }
    render::DrawBatch(GL_QUADS);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The snow he kicks up from the rock as he lands, and its powder hanging in the air.
void DrawKickedSnow(float sinceLanding, float brightness)
{
    if (sinceLanding < 0.0f || sinceLanding > KICKED_SECONDS)
        return;
    // The shockwave in the air shares the powder's target, in the scene's own transform (the order of added light
    // does not matter).
    DrawSoftly(softTargets[1], [sinceLanding, brightness]() {
        float highest = DrawPuffs(sinceLanding, brightness);
        if (vignetted && sinceLanding <= AIR_SHOCKWAVE_SECONDS) {
            glPushMatrix();
            glLoadMatrixf(sceneTransform.data());
            DrawAirShockwave(sinceLanding);
            glPopMatrix();
            highest = 0.0f;
        }
        return highest;
    });
    DrawKickedFlakes(sinceLanding, brightness);
}

// --- The scene

// The layers that the slide blurs: the background's copies added up, the troll's averaged over each other, as the
// shutter of a camera panning with them.
constexpr int BLUR_COPIES = 8;
constexpr float SHUTTER_SECONDS = 1.0f / 120.0f;

// The slide drawn sharp at full size (16-bit colour: nothing in it needs more), for the four moments of its blur to be
// read from: made as the scene loads, freed once he lands.
GLuint slideTexture = 0;
GLuint slideFramebuffer = 0;

void FreeSlideTarget()
{
    glDeleteFramebuffersEXT(1, &slideFramebuffer);
    glDeleteTextures(1, &slideTexture);
    slideFramebuffer = 0;
    slideTexture = 0;
}

bool MakeSlideTarget()
{
    if (slideFramebuffer != 0)
        return true;
    glGenTextures(1, &slideTexture);
    glBindTexture(GL_TEXTURE_2D, slideTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB5, static_cast<GLsizei>(SCREEN_WIDTH), static_cast<GLsizei>(SCREEN_HEIGHT), 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                 nullptr);
    glGenFramebuffersEXT(1, &slideFramebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, slideFramebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, slideTexture, 0);
    bool complete = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    if (!complete)
        FreeSlideTarget();
    return complete;
}

// The copies drawn one over another: for the glow's small capture, or when the slide's target cannot be made.
void DrawSlidingCopies(const TrollView &view, const Camera &camera, float trail)
{
    int copies = trail > 2.0f ? BLUR_COPIES : 1;
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int copy = 0; copy < copies; copy++) {
        float behind = trail * static_cast<float>(copy) / static_cast<float>(BLUR_COPIES);
        PushLayer(camera, BACK_DEPTH, view.slide + behind, BACK_OVERSCAN);
        DrawBackPicture(1.0f / static_cast<float>(copies));
        glPopMatrix();
    }
    glDisable(GL_BLEND);
    for (int copy = 0; copy < copies; copy++) {
        float behind = trail * static_cast<float>(copy) / static_cast<float>(BLUR_COPIES);
        PushLayer(camera, FRONT_DEPTH, view.slide + behind, 1.0f);
        DrawFrontPicture(1.0f, 1.0f, 1.0f, 1.0f / static_cast<float>(copy + 1));
        glPopMatrix();
    }
}

// The slide's layers drawn once, sharp, into the slide's target (vignetted there), then over the whole screen read at
// four moments along the shutter's trail, averaged in the register combiners: one pass instead of sixteen.
void DrawSlidingLayers(const TrollView &view, const Camera &camera)
{
    float trail = view.slideSpeed * SHUTTER_SECONDS;
    if (!vignetted || !MakeSlideTarget()) {
        DrawSlidingCopies(view, camera, trail);
        return;
    }
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, slideFramebuffer);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    PushLayer(camera, BACK_DEPTH, view.slide, BACK_OVERSCAN);
    DrawBackPicture(1.0f);
    glPopMatrix();
    PushLayer(camera, FRONT_DEPTH, view.slide, 1.0f);
    DrawFrontPicture(1.0f, 1.0f, 1.0f, 1.0f);
    glPopMatrix();
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    StopVignette(GL_TEXTURE1);
    for (int unit = 3; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, slideTexture);
        glEnable(GL_TEXTURE_2D);
    }
    const GLfloat quarter[4] = {0.25f, 0.25f, 0.25f, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, quarter);
    for (int stage = 0; stage < 2; stage++) {
        GLenum combiner = GL_COMBINER0_NV + static_cast<GLenum>(stage);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB + static_cast<GLenum>(2 * stage), GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB + static_cast<GLenum>(2 * stage), GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerOutputNV(combiner, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, stage == 0 ? GL_SPARE0_NV : GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE,
                           GL_FALSE);
    }
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    // The four moments: the picture as it is, and where it was along seven eighths of the trail (the copies' span);
    // the target's rows run up from the screen's bottom. A linear texture's coordinates must not go below 0 (they
    // wrap round), so the screen's left strip as wide as the trail reads from the target's left edge.
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    float span = trail * 7.0f / 8.0f;
    const std::array<float, 3> columns = {0.0f, std::min(span, SCREEN_WIDTH), SCREEN_WIDTH};
    glBegin(GL_QUADS);
    for (size_t strip = 0; strip < 2; strip++) {
        const float corners[4][2] = {{columns[strip], 0.0f}, {columns[strip + 1], 0.0f}, {columns[strip + 1], SCREEN_HEIGHT}, {columns[strip], SCREEN_HEIGHT}};
        for (const auto &corner : corners) {
            for (int moment = 0; moment < 4; moment++) {
                float behind = span * static_cast<float>(moment) / 3.0f;
                glMultiTexCoord2f(GL_TEXTURE0 + static_cast<GLenum>(moment), std::max(corner[0] - behind, 0.0f) / SCREEN_WIDTH,
                                  1.0f - corner[1] / SCREEN_HEIGHT);
            }
            glVertex2f(corner[0], corner[1]);
        }
    }
    glEnd();
    glPopMatrix();
    glDisable(GL_REGISTER_COMBINERS_NV);
    for (int unit = 3; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisable(GL_TEXTURE_2D);
    }
    StartVignette(GL_TEXTURE1);
}

void DrawHeldLayers(const TrollView &view, const Camera &camera, float seconds)
{
    float since = view.secondsSinceLanding;
    // The sky's light first, its stars and aurora added over the cleared screen (16-bit: the screen has no alpha to
    // draw them under the mountains with), then the background over them: its sky added (its alpha is 0 there, so the
    // light shows through it), its mountains covering the light by their alpha (tools/troll_layers.py).
    PushLayer(camera, BACK_DEPTH, view.slide, BACK_OVERSCAN);
    if (!view.forGlow)
        DrawStars(seconds);
    DrawAurora(seconds, 0.25f + 0.75f * Ease(since, 0.3f, 3.5f));
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    DrawBackPicture(1.0f);
    glDisable(GL_BLEND);
    glPopMatrix();
    // The valley's mist, the burst behind him, far snow.
    PushLayer(camera, MIST_DEPTH, view.slide, 1.0f);
    BindTexture(textures.mist);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawMistBand(380.0f, 560.0f, 420.0f, 16.0f, seconds, 0.3f);
    DrawMistBand(300.0f, 420.0f, 520.0f, 9.0f, seconds + 40.0f, 0.18f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    DrawLandingBurst(since);
    scene::DrawSnowDepth(textures.flake, scene::FAR_SNOW, seconds, 0.45f + 0.55f * Ease(since, 0.0f, 4.0f), view.snow);
    glPopMatrix();
    // The troll, his lights, and the landing's zoom blur.
    PushLayer(camera, FRONT_DEPTH, view.slide, 1.0f);
    // While the zoom blur's copies of him rush out (half a second after landing) they come over him and under his
    // lights; after it, he and his lights are one pass.
    if (since < ZOOM_BLUR_SECONDS) {
        DrawFrontPicture(1.0f, 1.0f, 1.0f, 1.0f);
        DrawZoomBlur(since);
        DrawTrollWithLights(since, seconds, false);
    } else {
        DrawTrollWithLights(since, seconds, true);
    }
    glPopMatrix();
}

// Draws with each texture once, invisibly: the first draw with a new texture costs its upload, which would otherwise
// stall the frame the troll comes in on.
void TouchTextures()
{
    const std::array all = {textures.back, textures.front, textures.rim, textures.shine, textures.flake,
                            textures.mist, textures.aurora, textures.ring, textures.vignette};
    glEnable(GL_BLEND);
    glBlendFunc(GL_ZERO, GL_ONE);
    for (GLuint texture : all) {
        BindTexture(texture);
        glBegin(GL_QUADS);
        DrawTexturedRectangle(0.0f, 0.0f, 1.0f, 1.0f);
        glEnd();
    }
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- Loading: the preparation (demo/preparation.hpp) reads and compresses the four painted layers and works out the
// small textures' texels on its worker, noting which cells of the troll's box are empty; then, between frames, the
// painted layers become textures, and in a second step the small ones and the scene's targets.

// Clears the cells of empty that texels (side x side, channels bytes each, rows from the top) reach with anything:
// alpha for texels with it, colour for those without; a texel counts for the cells within CELL_MARGIN texels.
constexpr int CELL_MARGIN = 4;

void MarkShownCells(CellsEmpty &empty, const std::vector<uint8_t> &texels, int side, int channels)
{
    for (int row = 0; row < side; row++) {
        int top = std::max(0, (row - CELL_MARGIN) * LIGHT_GRID / side);
        int bottom = std::min(LIGHT_GRID - 1, (row + CELL_MARGIN) * LIGHT_GRID / side);
        const uint8_t *texel = &texels[static_cast<size_t>(row * side * channels)];
        for (int x = 0; x < side; x++, texel += channels) {
            bool something = channels == 4 ? texel[3] > 2 : (texel[0] | texel[1] | texel[2]) > 2;
            if (!something)
                continue;
            int left = std::max(0, (x - CELL_MARGIN) * LIGHT_GRID / side);
            int right = std::min(LIGHT_GRID - 1, (x + CELL_MARGIN) * LIGHT_GRID / side);
            for (int y = top; y <= bottom; y++) {
                for (int column = left; column <= right; column++)
                    empty[static_cast<size_t>(y * LIGHT_GRID + column)] = false;
            }
        }
    }
}

// A painted layer read: its empty cells (cellsEmpty[cells], when cells is below 3: none empty when it cannot be read),
// then compressed. On the worker, before the textures exist (nothing reads the cells until then).
render::RawArtTexels PrepareLayer(const char *file, int side, int channels, GLenum format, size_t cells)
{
    std::vector<uint8_t> texels = render::ReadRawArt(file, static_cast<size_t>(side * side * channels));
    if (cells < cellsEmpty.size()) {
        CellsEmpty empty = {};
        if (!texels.empty()) {
            empty.fill(true);
            MarkShownCells(empty, texels, side, channels);
        }
        cellsEmpty[cells] = empty;
    }
    return render::PrepareRawArt(std::move(texels), side, side, channels, format);
}

// What the worker makes until the textures are made of it: the painted layers, and the small textures' texels.
std::array<render::RawArtTexels, 4> layers;
std::vector<uint8_t> mistTexels;
std::vector<uint8_t> auroraTexels;
std::vector<uint8_t> ringTexels;
std::vector<uint8_t> vignetteTexels;

// The preparation's last step (0 while none is queued).
demo::preparation::Ticket preparing = 0;

void MakeWorkerTexels()
{
    layers[0] = PrepareLayer("TROLL_BACK.RGBA", 1024, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, cellsEmpty.size());
    layers[1] = PrepareLayer("TROLL_FRONT.RGBA", 1024, 4, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0);
    layers[2] = PrepareLayer("TROLL_RIM.RGB", 512, 3, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 1);
    layers[3] = PrepareLayer("TROLL_SHINE.RGB", 512, 3, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 2);
    mistTexels = MakeMistTexels();
    auroraTexels = MakeAuroraTexels();
    ringTexels = MakeRingTexels();
    vignetteTexels = MakeVignetteTexels();
}

void MakePaintedTextures()
{
    textures.back = render::MakeRawArtTexture(layers[0]);
    textures.front = render::MakeRawArtTexture(layers[1]);
    textures.rim = render::MakeRawArtTexture(layers[2]);
    textures.shine = render::MakeRawArtTexture(layers[3]);
    layers = {};
}

// The small textures and the scene's targets, made between frames a few at a time (each takes tens of milliseconds).
void MakeSkyTextures()
{
    textures.flake = render::MakeSoftDotTexture(32);
    textures.mist = MakeTexture(GL_ALPHA, 128, 128, mistTexels, GL_REPEAT);
    textures.aurora = MakeTexture(GL_ALPHA, 256, 64, auroraTexels, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    mistTexels = std::vector<uint8_t>();
    auroraTexels = std::vector<uint8_t>();
}

void MakeLightTextures()
{
    textures.ring = MakeTexture(GL_ALPHA, 128, 128, ringTexels, GL_CLAMP_TO_EDGE);
    textures.vignette = MakeTexture(GL_RGB, 64, 64, vignetteTexels, GL_CLAMP_TO_EDGE);
    ringTexels = std::vector<uint8_t>();
    vignetteTexels = std::vector<uint8_t>();
}

void MakeSoftTarget(size_t which)
{
    softTargets[which] = render::CreateRenderTarget(static_cast<int>(SCREEN_WIDTH) / SOFT_SCALE, static_cast<int>(SCREEN_HEIGHT) / SOFT_SCALE);
}

void MakeBehindTarget()
{
    MakeSoftTarget(0);
}

void MakeFrontTarget()
{
    MakeSoftTarget(1);
}

void FinishScene()
{
    static_cast<void>(MakeSlideTarget());
}

}  // namespace

void PrepareTrollScene()
{
    if (preparing != 0 || textures.front != 0)
        return;
    demo::preparation::RunInBackground(MakeWorkerTexels);
    const std::array<void (*)(), 7> steps = {MakePaintedTextures, MakeSkyTextures, MakeLightTextures, MakeBehindTarget, MakeFrontTarget, FinishScene,
                                             TouchTextures};
    for (auto step : steps)
        demo::preparation::RunBetweenFrames(step);
    // The last step marks the preparation done.
    preparing = demo::preparation::RunBetweenFrames([] { preparing = 0; });
}

bool LoadTrollScene()
{
    if (textures.front == 0 || preparing != 0) {
        PrepareTrollScene();
        demo::preparation::Finish(preparing);
    }
    return textures.back != 0 && textures.front != 0 && textures.rim != 0 && textures.shine != 0;
}

void FreeTrollScene()
{
    const std::array all = {textures.back, textures.front, textures.rim, textures.shine, textures.flake,
                            textures.mist, textures.aurora, textures.ring, textures.vignette};
    glDeleteTextures(static_cast<GLsizei>(all.size()), all.data());
    textures = Textures{};
    for (render::RenderTarget &target : softTargets)
        render::FreeRenderTarget(target);
    FreeSlideTarget();
    cellsEmpty = {};
}

void DrawTrollScene(const TrollView &view)
{
    if (textures.front == 0)
        return;
    float since = view.secondsSinceLanding;
    // The scene's own clock, which runs on from before the slide, so the snow is already falling as it comes in.
    float seconds = since + 3.0f;
    vignetted = !view.forGlow;
    if (vignetted)
        StartVignette(GL_TEXTURE1);
    Camera camera = CameraAt(since);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glTranslatef(640.0f, 360.0f + view.shakeY, 0.0f);
    glRotatef(view.tilt, 0.0f, 0.0f, 1.0f);
    glScalef(view.stretch, view.heightShare, 1.0f);
    glTranslatef(-640.0f, -360.0f, 0.0f);
    glGetFloatv(GL_MODELVIEW_MATRIX, sceneTransform.data());
    if (since < 0.0f) {
        DrawSlidingLayers(view, camera);
    } else {
        FreeSlideTarget();
        DrawHeldLayers(view, camera, seconds);
    }
    // What is in front of him: the snow he kicks up, mid snow (blowing in a little ahead of the picture as it slides),
    // the ground fog, near snow, the shockwave.
    float storm = 0.45f + 0.55f * Ease(since, 0.0f, 4.0f);
    PushLayer(camera, FRONT_DEPTH, view.slide * 1.3f, 1.0f);
    DrawKickedSnow(since, view.snow);
    scene::DrawSnowDepth(textures.flake, scene::MID_SNOW, seconds, storm, view.snow);
    glPopMatrix();
    PushLayer(camera, NEAR_DEPTH, view.slide, 1.0f);
    BindTexture(textures.mist);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawMistBand(590.0f, 760.0f, 360.0f, 34.0f, seconds + 13.0f, 0.3f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glPopMatrix();
    // The snow nearest the camera, blowing in ahead of the picture as it slides.
    if (!view.forGlow) {
        PushLayer(camera, NEAR_DEPTH, view.slide * 1.5f, 1.0f);
        scene::DrawSnowDepth(textures.flake, scene::NEAR_SNOW, seconds, storm, view.snow);
        glPopMatrix();
    }
    // Drawn with the powder (DrawKickedSnow) when the soft target is there.
    if (!vignetted || softTargets[1].framebuffer == 0 || since > KICKED_SECONDS)
        DrawAirShockwave(since);
    glPopMatrix();
    if (vignetted)
        StopVignette(GL_TEXTURE1);
    vignetted = false;
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

bool TrollSceneCoversScreen(float secondsSinceLanding)
{
    // Sliding, the slide's blur is drawn over the whole screen; landed, the sky's light is added over the cleared screen
    // first. Not by the slide's target alone: it is freed only as the first landed frame is drawn.
    return textures.front != 0 && secondsSinceLanding < 0.0f && slideFramebuffer != 0;
}

void DrawTrollGhost(float secondsSinceLanding, float red, float green, float blue)
{
    if (textures.front == 0)
        return;
    Camera camera = CameraAt(secondsSinceLanding);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    PushLayer(camera, BACK_DEPTH, 0.0f, BACK_OVERSCAN);
    BindTexture(textures.back);
    glColor4f(red, green, blue, 1.0f);
    glBegin(GL_QUADS);
    DrawTexturedRectangle(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT);
    glEnd();
    glPopMatrix();
    PushLayer(camera, FRONT_DEPTH, 0.0f, 1.0f);
    BindTexture(textures.front);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glColor4f(red, green, blue, 1.0f);
    DrawFrontQuad();
    glPopMatrix();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

}  // namespace parts
