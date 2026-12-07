// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// CRED remastered: the credits. The 1993 part (WILDFIRE's CREDITS/MAIN.C, the port's cred.cpp) shows 21 screens, one a
// part of the demo: its picture (160 x 100) pans in from the right while its credit lines rise from below, easing in
// (each 70 Hz tick takes 12/13 of the way left, 103 ticks); they hold 200 ticks; then the picture speeds away to the
// left and the lines drop (59 ticks, the speed growing by a step each tick); 362 ticks a screen. Here every screen keeps
// those moves and times: the picture, enlarged smooth, is a framed card that swings as it slides, the lines are in the
// 1993 font redrawn crisp (vintage_font.hpp), the role tinted and the name white, and both glow; behind them a live
// motif of the part the screen credits, drawn in a few hundred points or lines, fades in and out with the screen.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <string_view>
#include <utility>
#include <vector>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/compressed_texture.hpp"
#include "render/glow_targets.hpp"
#include "render/picture.hpp"
#include "render/scatter_random.hpp"
#include "render/sprites.hpp"
#include "render/vintage_font.hpp"

namespace {

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr float PI = std::numbers::pi_v<float>;

// --- The 1993 script: the screens and their timing

constexpr double SCREEN_TICKS = 362.0;
constexpr double SLIDE_IN_TICKS = 103.0;
constexpr double SLIDE_OUT_START_TICKS = 303.0;
constexpr double SLIDE_DISTANCE = 25600.0;  // the 1993 slide's units: 128 to a line of the split screen

// The live motif behind each screen, after the part it credits.
enum class Motif : uint8_t {
    MOUNTAINS,
    RAYS,
    STARS,
    GLASS,
    DOT_TUNNEL,
    CIRCLES,
    STRIPES,
    EMBERS,
    LENSES,
    PLASMA,
    DOT_BALL,
    RIPPLES,
    DOT_FIELD,
    CITY,
    RING,
};

// A screen: its picture (in the order of the data files), its lines (an empty one leaves its row empty), its motif.
struct CreditScreen {
    int picture;
    std::array<const char *, 4> lines;
    Motif motif;
};

constexpr std::array<CreditScreen, 21> SCREENS = {{
    {0, {"GRAPHICS - MARVEL", "MUSIC - SKAVEN", "CODE - WILDFIRE", nullptr}, Motif::MOUNTAINS},
    {1, {"GRAPHICS - MARVEL", "MUSIC - SKAVEN", "CODE - PSI", nullptr}, Motif::RAYS},
    {2, {"GRAPHICS - MARVEL", "MUSIC - SKAVEN", "CODE - WILDFIRE", "ANIMATION - TRUG"}, Motif::STARS},
    {3, {"", "GRAPHICS - PIXEL", nullptr, nullptr}, Motif::RAYS},
    {4, {"GRAPHICS - PIXEL", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::GLASS},
    {5, {"", "MUSIC - PURPLE MOTION", "CODE - TRUG", nullptr}, Motif::DOT_TUNNEL},
    {6, {"", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::CIRCLES},
    {7, {"", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::STRIPES},
    {8, {"", "GRAPHICS - PIXEL", "MUSIC - PURPLE MOTION", nullptr}, Motif::EMBERS},
    {9, {"GRAPHICS - PIXEL", "MUSIC - PURPLE MOTION", "CODE - TRUG", "RENDERING - TRUG"}, Motif::MOUNTAINS},
    {10, {"GRAPHICS - PIXEL, SKAVEN", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::LENSES},
    {11, {"GRAPHICS - PIXEL, SKAVEN", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::LENSES},
    {12, {"", "MUSIC - PURPLE MOTION", "CODE - WILDFIRE", nullptr}, Motif::PLASMA},
    {13, {"", "MUSIC - PURPLE MOTION", "CODE - WILDFIRE", nullptr}, Motif::PLASMA},
    {14, {"", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::DOT_BALL},
    {15, {"GRAPHICS - PIXEL", "MUSIC - PURPLE MOTION", "CODE - TRUG", "RENDERING - TRUG"}, Motif::RIPPLES},
    {16, {"", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::DOT_FIELD},
    {17, {"GRAPHICS - MARVEL", "MUSIC - PURPLE MOTION", "CODE - PSI", nullptr}, Motif::RAYS},
    {18, {"", "MUSIC - SKAVEN", "CODE - PSI", nullptr}, Motif::CITY},
    {19, {"", "GRAPHICS - PIXEL", "MUSIC - PURPLE MOTION", nullptr}, Motif::RING},
    {20, {"GRAPHICS - PIXEL", "MUSIC - PURPLE MOTION", "CODE - WILDFIRE", nullptr}, Motif::STARS},
}};

// Where a screen's slide is: the share of the way still to go (1 off the screen, 0 in place), the side it is on (1 the
// right, coming in; -1 the left, going out), and the share it moves a tick.
struct Slide {
    float share;
    float side;
    float speed;
};

Slide SlideAt(double tick)
{
    if (tick < SLIDE_IN_TICKS) {
        auto share = static_cast<float>(std::pow(12.0 / 13.0, tick));
        return Slide{share, 1.0f, share * 0.08f};
    }
    if (tick < SLIDE_OUT_START_TICKS)
        return Slide{0.0f, 1.0f, 0.0f};
    double out = tick - SLIDE_OUT_START_TICKS;
    auto share = static_cast<float>(std::min(1.0, 15.0 * out * (out + 1.0) / 2.0 / SLIDE_DISTANCE));
    return Slide{share, -1.0f, static_cast<float>(15.0 * (out + 0.5) / SLIDE_DISTANCE)};
}

// --- The pictures: enlarged twice with bicubic filtering into textures

constexpr int PICTURE_BYTES = 16784;  // 16 bytes of header, a 768 byte palette (6 bits a channel), 160 x 100 pixels
constexpr int PICTURE_WIDTH = 160;
constexpr int PICTURE_HEIGHT = 100;
constexpr int PICTURES = 21;
constexpr int TEXTURE_WIDTH = 512;
constexpr int TEXTURE_HEIGHT = 256;
constexpr float PICTURE_RIGHT = 2.0f * PICTURE_WIDTH / TEXTURE_WIDTH;
constexpr float PICTURE_BOTTOM = 2.0f * PICTURE_HEIGHT / TEXTURE_HEIGHT;

// A picture's texture and the colour its motif and frame are tinted with: its own, brightened.
struct CreditPicture {
    GLuint texture = 0;
    float tint[3] = {1.0f, 1.0f, 1.0f};
    float right = PICTURE_RIGHT;  // where the picture ends in its texture
    float bottom = PICTURE_BOTTOM;
};

std::array<CreditPicture, PICTURES> pictures;

// A picture's texels, worked out by the preparation (demo/preparation.hpp) until they are its texture: the remastered
// part's shot when there is one, else the 1993 picture enlarged.
struct CreditTexels {
    render::CompressedTexels shot;
    std::vector<uint8_t> enlarged;
};

std::array<CreditTexels, PICTURES> pictureTexels;

// The Catmull-Rom weights of the four samples around a point share of the way from the second to the third.
void CubicWeights(float share, float *weights)
{
    float square = share * share;
    float cube = square * share;
    weights[0] = 0.5f * (-cube + 2.0f * square - share);
    weights[1] = 0.5f * (3.0f * cube - 5.0f * square + 2.0f);
    weights[2] = 0.5f * (-3.0f * cube + 4.0f * square + share);
    weights[3] = 0.5f * (cube - square);
}

// Doubles count samples of three channels, stride floats apart, from source into target: target sample i lies at
// source position i / 2 - 1/4.
void DoubleLine(const float *source, float *target, int count, int stride)
{
    for (int index = 0; index < count * 2; index++) {
        float position = static_cast<float>(index) / 2.0f - 0.25f;
        float base = std::floor(position);
        float weights[4];
        CubicWeights(position - base, weights);
        for (int channel = 0; channel < 3; channel++) {
            float sum = 0.0f;
            for (int tap = 0; tap < 4; tap++) {
                int sample = std::clamp(static_cast<int>(base) - 1 + tap, 0, count - 1);
                sum += weights[tap] * source[sample * stride * 3 + channel];
            }
            target[index * stride * 3 + channel] = sum;
        }
    }
}

// The picture's tint, and its texels unless the remastered shot replaces them.
void MakePictureTexels(CreditPicture &picture, CreditTexels &made, const uint8_t *bytes)
{
    const uint8_t *palette = bytes + 16;
    const uint8_t *pixels = bytes + 784;
    std::vector<float> colours(PICTURE_WIDTH * PICTURE_HEIGHT * 3);
    float sums[3] = {0.0f, 0.0f, 0.0f};
    for (int index = 0; index < PICTURE_WIDTH * PICTURE_HEIGHT; index++) {
        float brightness = 0.0f;
        for (int channel = 0; channel < 3; channel++) {
            float value = static_cast<float>(std::min<int>(palette[pixels[index] * 3 + channel], 63)) / 63.0f;
            colours[static_cast<size_t>(index * 3 + channel)] = value;
            brightness += value;
        }
        for (int channel = 0; channel < 3; channel++)
            sums[channel] += colours[static_cast<size_t>(index * 3 + channel)] * brightness;
    }
    float largest = std::max({sums[0], sums[1], sums[2], 1e-3f});
    for (int channel = 0; channel < 3; channel++)
        picture.tint[channel] = 0.35f + 0.65f * sums[channel] / largest;
    if (!made.shot.levels.empty())
        return;
    // Across, then down.
    std::vector<float> wide(PICTURE_WIDTH * 2 * PICTURE_HEIGHT * 3);
    for (int row = 0; row < PICTURE_HEIGHT; row++)
        DoubleLine(&colours[static_cast<size_t>(row * PICTURE_WIDTH * 3)], &wide[static_cast<size_t>(row * PICTURE_WIDTH * 2 * 3)], PICTURE_WIDTH, 1);
    std::vector<float> large(PICTURE_WIDTH * 2 * PICTURE_HEIGHT * 2 * 3);
    for (int column = 0; column < PICTURE_WIDTH * 2; column++)
        DoubleLine(&wide[static_cast<size_t>(column * 3)], &large[static_cast<size_t>(column * 3)], PICTURE_HEIGHT, PICTURE_WIDTH * 2);
    std::vector<uint8_t> texels(TEXTURE_WIDTH * TEXTURE_HEIGHT * 4, 0);
    for (int row = 0; row < PICTURE_HEIGHT * 2; row++) {
        for (int column = 0; column < PICTURE_WIDTH * 2; column++) {
            const float *colour = &large[static_cast<size_t>((row * PICTURE_WIDTH * 2 + column) * 3)];
            uint8_t *texel = &texels[static_cast<size_t>((row * TEXTURE_WIDTH + column) * 4)];
            for (int channel = 0; channel < 3; channel++)
                texel[channel] = static_cast<uint8_t>(std::clamp(colour[channel], 0.0f, 1.0f) * 255.0f + 0.5f);
            texel[3] = 255;
        }
    }
    made.enlarged = std::move(texels);
}

void MakePictureTexture(CreditPicture &picture, CreditTexels &made)
{
    if (!made.shot.levels.empty()) {
        picture.texture = render::UploadCompressed(made.shot);
        picture.right = 1.0f;
        picture.bottom = 1.0f;
        made = CreditTexels{};
        return;
    }
    if (made.enlarged.empty())
        return;
    glGenTextures(1, &picture.texture);
    glBindTexture(GL_TEXTURE_2D, picture.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB5, TEXTURE_WIDTH, TEXTURE_HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, made.enlarged.data());
    made = CreditTexels{};
}

// The remastered part's shot for picture index (CRED_NN.JPG, made by the build from assets/credits/NN.jpg: 512 x 256,
// so the 16:10 card shows it at its own shape) in place of the 1993 picture, when there is one; the 1993 picture keeps
// setting the tint.
render::CompressedTexels ReadRemasteredShot(int index)
{
    char path[32];
    std::snprintf(path, sizeof(path), "D:\\data\\CRED_%02d.JPG", index);
    xodk::graphics::image::Image shot;
    if (xodk::graphics::image::Load(path, &shot) != xodk::graphics::image::LoadResult::SUCCESS)
        return {};
    std::vector<uint8_t> rgba(shot.pixels.size() * 4);
    for (size_t pixel = 0; pixel < shot.pixels.size(); pixel++) {
        uint32_t value = shot.pixels[pixel];
        rgba[pixel * 4 + 0] = static_cast<uint8_t>(value >> 16);
        rgba[pixel * 4 + 1] = static_cast<uint8_t>(value >> 8);
        rgba[pixel * 4 + 2] = static_cast<uint8_t>(value);
        rgba[pixel * 4 + 3] = 255;
    }
    return render::CompressMipmapped(std::move(rgba), static_cast<int>(shot.width), static_cast<int>(shot.height), false);
}

// Every picture's tint and texels. Any thread.
bool MakePicturesTexels()
{
    const std::vector<uint8_t> &first = demo::LoadDataFile("CRED_PICS1.BIN");
    const std::vector<uint8_t> &second = demo::LoadDataFile("CRED_PICS2.BIN");
    if (first.size() < 12U * PICTURE_BYTES || second.size() < 9U * PICTURE_BYTES)
        return false;
    for (int index = 0; index < PICTURES; index++) {
        const uint8_t *bytes = index < 12 ? &first[static_cast<size_t>(index * PICTURE_BYTES)] : &second[static_cast<size_t>((index - 12) * PICTURE_BYTES)];
        CreditTexels &made = pictureTexels[static_cast<size_t>(index)];
        made.shot = ReadRemasteredShot(index);
        MakePictureTexels(pictures[static_cast<size_t>(index)], made, bytes);
    }
    return true;
}

// --- Drawing helpers

struct ColourVertex {
    float position[3];
    float colour[4];
};

// The vertices the motifs gather each frame.
std::vector<ColourVertex> batch;
GLuint dotTexture = 0;

void AddVertex(float x, float y, float z, float red, float green, float blue, float alpha)
{
    batch.push_back(ColourVertex{{x, y, z}, {red, green, blue, alpha}});
}

void DrawBatch(GLenum mode)
{
    if (batch.empty())
        return;
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(ColourVertex), batch.data()->position);
    glColorPointer(4, GL_FLOAT, sizeof(ColourVertex), batch.data()->colour);
    glDrawArrays(mode, 0, static_cast<GLsizei>(batch.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    batch.clear();
}

// The batch as soft dots of size pixels at fullSizeDistance from the eye.
void DrawBatchAsDots(float size, float fullSizeDistance)
{
    render::BeginDots(dotTexture, fullSizeDistance);
    glPointSize(size);
    DrawBatch(GL_POINTS);
    render::EndDots();
}

// A perspective of 60 degrees from the origin looking down -z.
void SetPerspective()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    double top = 0.1 * std::tan(PI / 6.0);
    glFrustum(-top * SCREEN_WIDTH / SCREEN_HEIGHT, top * SCREEN_WIDTH / SCREEN_HEIGHT, -top, top, 0.1, 200.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

// Screen pixels, y down, at an eye distance of 1 (so dots keep their size).
void SetScreenPixels()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0, 0.0, 2.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, -1.0f);
}

// Screen pixels, y down, in a perspective that shows the plane z = 0 at exactly those pixels: things turned out of it
// foreshorten.
void SetPixelPerspective()
{
    constexpr double DISTANCE = 1600.0;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    double halfWidth = SCREEN_WIDTH / 2.0 / DISTANCE;
    double halfHeight = SCREEN_HEIGHT / 2.0 / DISTANCE;
    glFrustum(-halfWidth, halfWidth, -halfHeight, halfHeight, 1.0, 4000.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(-SCREEN_WIDTH / 2.0f, SCREEN_HEIGHT / 2.0f, static_cast<float>(-DISTANCE));
    glScalef(1.0f, -1.0f, 1.0f);
}

void Additive()
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
}

// A hue (0 to 1 round the wheel) as red, green and blue.
void HueColour(float hue, float *colour)
{
    float wheel = (hue - std::floor(hue)) * 6.0f;
    const float centres[3] = {0.0f, 2.0f, 4.0f};
    for (int channel = 0; channel < 3; channel++) {
        float distance = std::fabs(wheel - centres[channel]);
        distance = std::min(distance, 6.0f - distance);
        colour[channel] = std::clamp(2.0f - distance, 0.0f, 1.0f);
    }
}

// --- The motifs, each drawn with presence (0 to 1) and the picture's tint

using Tint = const float *;

void DrawStars(float seconds, float presence, Tint tint, float speed)
{
    SetPerspective();
    for (uint32_t index = 0; index < 500; index++) {
        float depth = std::fmod(render::ScatterRandom(index * 3 + 2) * 60.0f + seconds * speed, 60.0f);
        float z = -61.0f + depth;
        float x = (render::ScatterRandom(index * 3) - 0.5f) * 80.0f;
        float y = (render::ScatterRandom(index * 3 + 1) - 0.5f) * 46.0f;
        float fade = std::clamp(depth / 20.0f, 0.0f, 1.0f) * presence;
        AddVertex(x, y, z, 0.6f + 0.4f * tint[0], 0.6f + 0.4f * tint[1], 0.6f + 0.4f * tint[2], fade);
    }
    DrawBatchAsDots(14.0f, 8.0f);
}

void DrawRays(float seconds, float presence, Tint tint)
{
    SetScreenPixels();
    Additive();
    constexpr int RAYS = 36;
    float centreX = SCREEN_WIDTH / 2.0f;
    float centreY = SCREEN_HEIGHT * 0.4f;
    glBegin(GL_TRIANGLES);
    for (int ray = 0; ray < RAYS; ray++) {
        float angle = 2.0f * PI * static_cast<float>(ray) / RAYS + seconds * (ray % 2 == 0 ? 0.05f : -0.03f);
        float length = 600.0f + 400.0f * render::ScatterRandom(static_cast<uint32_t>(ray));
        float width = 0.035f;
        glColor4f(tint[0], tint[1], tint[2], 0.22f * presence);
        glVertex3f(centreX, centreY, 0.0f);
        glColor4f(tint[0], tint[1], tint[2], 0.0f);
        glVertex3f(centreX + length * std::cos(angle - width), centreY + length * std::sin(angle - width), 0.0f);
        glVertex3f(centreX + length * std::cos(angle + width), centreY + length * std::sin(angle + width), 0.0f);
    }
    glEnd();
    // The glow in the middle, as a fan from a bright centre.
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(tint[0], tint[1], tint[2], 0.35f * presence);
    glVertex3f(centreX, centreY, 0.0f);
    glColor4f(tint[0], tint[1], tint[2], 0.0f);
    for (int step = 0; step <= 48; step++) {
        float angle = 2.0f * PI * static_cast<float>(step) / 48.0f;
        glVertex3f(centreX + 420.0f * std::cos(angle), centreY + 420.0f * std::sin(angle), 0.0f);
    }
    glEnd();
    glDisable(GL_BLEND);
}

// Three translucent octahedra turning, their faces in two colours by turns as glass vectors are, their edges bright.
void DrawGlass(float seconds, float presence, Tint tint)
{
    SetPerspective();
    Additive();
    const float corners[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const int faces[8][3] = {{0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4}, {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}};
    for (int shape = 0; shape < 3; shape++) {
        glLoadIdentity();
        float across = -13.0f + 13.0f * static_cast<float>(shape);
        glTranslatef(across, 3.0f + 1.2f * std::sin(seconds + static_cast<float>(shape) * 2.0f), -26.0f - 4.0f * static_cast<float>(shape % 2));
        glRotatef(seconds * (30.0f + 10.0f * static_cast<float>(shape)), 0.3f, 1.0f, 0.2f);
        glRotatef(seconds * 17.0f, 1.0f, 0.0f, 0.0f);
        glScalef(2.6f, 2.6f, 2.6f);
        glBegin(GL_TRIANGLES);
        for (int face = 0; face < 8; face++) {
            if (face % 2 == 0)
                glColor4f(tint[0], tint[1], tint[2], 0.16f * presence);
            else
                glColor4f(0.9f, 0.95f, 1.0f, 0.1f * presence);
            for (int corner = 0; corner < 3; corner++)
                glVertex3fv(corners[faces[face][corner]]);
        }
        glEnd();
        glColor4f(0.7f + 0.3f * tint[0], 0.7f + 0.3f * tint[1], 0.7f + 0.3f * tint[2], 0.4f * presence);
        glBegin(GL_LINES);
        for (int face = 0; face < 8; face++) {
            for (int corner = 0; corner < 3; corner++) {
                glVertex3fv(corners[faces[face][corner]]);
                glVertex3fv(corners[faces[face][(corner + 1) % 3]]);
            }
        }
        glEnd();
    }
    glLoadIdentity();
    glDisable(GL_BLEND);
}

// Rings of rainbow dots flying past along a winding path.
void DrawDotTunnel(float seconds, float presence)
{
    SetPerspective();
    constexpr int RINGS = 26;
    constexpr int DOTS = 40;
    float travel = seconds * 7.0f;
    for (int ring = 0; ring < RINGS; ring++) {
        float spawn = std::floor(travel / 2.0f) + static_cast<float>(ring);
        float z = -(spawn * 2.0f - travel) - 1.0f;
        if (z > -1.0f)
            continue;
        float centreX = 2.5f * std::sin(spawn * 0.21f) - 2.5f * std::sin(travel / 2.0f * 0.21f);
        float centreY = 1.6f * std::cos(spawn * 0.17f) - 1.6f * std::cos(travel / 2.0f * 0.17f);
        float colour[3];
        HueColour(spawn * 0.03f, colour);
        float fade = std::clamp((z + 52.0f) / 20.0f, 0.0f, 1.0f) * presence;
        for (int dot = 0; dot < DOTS; dot++) {
            float angle = 2.0f * PI * static_cast<float>(dot) / DOTS;
            AddVertex(centreX + 5.0f * std::cos(angle), centreY + 5.0f * std::sin(angle), z, colour[0], colour[1], colour[2], fade);
        }
    }
    DrawBatchAsDots(30.0f, 8.0f);
}

// Two sets of rings round wandering centres, whose overlap makes moire.
void DrawCircles(float seconds, float presence, Tint tint)
{
    // A circle's points, once: 6 480 lines a frame, each end's sine and cosine, cost the 1.6 a few milliseconds.
    constexpr size_t CIRCLE_STEPS = 72;
    static const std::array<std::array<float, 2>, CIRCLE_STEPS + 1> CIRCLE = [] {
        std::array<std::array<float, 2>, CIRCLE_STEPS + 1> points{};
        for (size_t step = 0; step <= CIRCLE_STEPS; step++) {
            float angle = 2.0f * PI * static_cast<float>(step) / static_cast<float>(CIRCLE_STEPS);
            points[step] = {std::cos(angle), std::sin(angle)};
        }
        return points;
    }();
    SetScreenPixels();
    Additive();
    glLineWidth(2.0f);
    for (int set = 0; set < 2; set++) {
        float centreX = SCREEN_WIDTH / 2.0f + 260.0f * std::sin(seconds * (0.4f + 0.13f * static_cast<float>(set)) + static_cast<float>(set) * 2.0f);
        float centreY = SCREEN_HEIGHT / 2.0f + 160.0f * std::cos(seconds * (0.31f + 0.1f * static_cast<float>(set)));
        for (int ring = 1; ring < 46; ring++) {
            float radius = static_cast<float>(ring) * 22.0f;
            for (size_t step = 0; step < CIRCLE_STEPS; step++) {
                const std::array<float, 2> &from = CIRCLE[step];
                const std::array<float, 2> &to = CIRCLE[step + 1];
                float alpha = 0.3f * presence;
                AddVertex(centreX + radius * from[0], centreY + radius * from[1], 0.0f, tint[0], tint[1], tint[2], alpha);
                AddVertex(centreX + radius * to[0], centreY + radius * to[1], 0.0f, tint[0], tint[1], tint[2], alpha);
            }
        }
    }
    DrawBatch(GL_LINES);
    glLineWidth(1.0f);
    glDisable(GL_BLEND);
}

// Two sets of parallel stripes turning at their own pace.
void DrawStripes(float seconds, float presence, Tint tint)
{
    SetScreenPixels();
    Additive();
    glLineWidth(3.0f);
    for (int set = 0; set < 2; set++) {
        float angle = seconds * (set == 0 ? 0.11f : -0.07f) + static_cast<float>(set) * 0.4f;
        float alongX = std::cos(angle);
        float alongY = std::sin(angle);
        for (int stripe = -40; stripe <= 40; stripe++) {
            float offset = static_cast<float>(stripe) * 24.0f;
            float middleX = SCREEN_WIDTH / 2.0f - alongY * offset;
            float middleY = SCREEN_HEIGHT / 2.0f + alongX * offset;
            float alpha = 0.28f * presence;
            AddVertex(middleX - alongX * 1600.0f, middleY - alongY * 1600.0f, 0.0f, tint[0], tint[1], tint[2], alpha);
            AddVertex(middleX + alongX * 1600.0f, middleY + alongY * 1600.0f, 0.0f, tint[0], tint[1], tint[2], alpha);
        }
    }
    DrawBatch(GL_LINES);
    glLineWidth(1.0f);
    glDisable(GL_BLEND);
}

// Embers rising out of a red glow at the bottom.
void DrawEmbers(float seconds, float presence)
{
    SetScreenPixels();
    Additive();
    glBegin(GL_QUADS);
    glColor4f(0.8f, 0.2f, 0.05f, 0.0f);
    glVertex3f(0.0f, SCREEN_HEIGHT * 0.45f, 0.0f);
    glVertex3f(SCREEN_WIDTH, SCREEN_HEIGHT * 0.45f, 0.0f);
    glColor4f(0.9f, 0.3f, 0.05f, 0.45f * presence);
    glVertex3f(SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f);
    glVertex3f(0.0f, SCREEN_HEIGHT, 0.0f);
    glEnd();
    glDisable(GL_BLEND);
    for (uint32_t index = 0; index < 360; index++) {
        float speed = 0.08f + 0.12f * render::ScatterRandom(index * 5);
        float rise = std::fmod(render::ScatterRandom(index * 5 + 1) + seconds * speed, 1.0f);
        float x = render::ScatterRandom(index * 5 + 2) * SCREEN_WIDTH + 40.0f * std::sin(seconds * 1.3f + static_cast<float>(index));
        float y = SCREEN_HEIGHT + 20.0f - rise * (SCREEN_HEIGHT + 40.0f);
        float flicker = 0.6f + 0.4f * std::sin(seconds * 9.0f + static_cast<float>(index) * 1.7f);
        float fade = (1.0f - rise) * flicker * presence;
        AddVertex(x, y, 0.0f, 1.0f, 0.45f + 0.3f * render::ScatterRandom(index * 5 + 3), 0.1f, fade);
    }
    DrawBatchAsDots(12.0f, 1.0f);
}

// A dusk sky with stars over three ranges of mountains drifting by at their own depths.
void DrawMountains(float seconds, float presence, Tint tint)
{
    SetScreenPixels();
    // The sky over the black of the clear: its colour times presence, written without blending (the same, and a blended
    // layer this large costs the 1.6 a few milliseconds).
    glBegin(GL_QUADS);
    glColor4f(0.0f, 0.0f, 0.04f * presence, 1.0f);
    glVertex3f(0.0f, 0.0f, 0.0f);
    glVertex3f(SCREEN_WIDTH, 0.0f, 0.0f);
    glColor4f(0.25f * tint[0] * presence, 0.18f * tint[1] * presence, 0.3f * tint[2] * presence, 1.0f);
    glVertex3f(SCREEN_WIDTH, SCREEN_HEIGHT * 0.75f, 0.0f);
    glVertex3f(0.0f, SCREEN_HEIGHT * 0.75f, 0.0f);
    glEnd();
    for (uint32_t index = 0; index < 160; index++) {
        float twinkle = 0.5f + 0.5f * std::sin(seconds * 2.0f + static_cast<float>(index));
        AddVertex(render::ScatterRandom(index * 2) * SCREEN_WIDTH, render::ScatterRandom(index * 2 + 1) * SCREEN_HEIGHT * 0.6f, 0.0f, 0.9f, 0.9f, 1.0f,
                  twinkle * 0.8f * presence);
    }
    DrawBatchAsDots(7.0f, 1.0f);
    // The ranges cover what is behind them: blended only while the screen fades.
    bool fading = presence < 0.999f;
    if (fading) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    // A range's ridge at x, in pixels down.
    auto ridgeAt = [seconds](int range, float x) {
        float depth = static_cast<float>(range);
        float base = SCREEN_HEIGHT * (0.55f + 0.12f * depth);
        float u = (x + seconds * (12.0f + 22.0f * depth)) * (0.004f + 0.002f * depth);
        return base - (60.0f + 30.0f * depth) * (std::sin(u) * 0.6f + std::sin(u * 2.3f + depth) * 0.3f + std::sin(u * 5.1f) * 0.1f + 0.8f);
    };
    constexpr int RANGES = 3;
    for (int range = 0; range < RANGES; range++) {
        float depth = static_cast<float>(range);
        float shade = 0.05f + 0.06f * (2.0f - depth);
        glBegin(GL_TRIANGLE_STRIP);
        for (int step = 0; step <= 64; step++) {
            float x = static_cast<float>(step) * SCREEN_WIDTH / 64.0f;
            float ridge = ridgeAt(range, x);
            // Opaque, a range only down to the nearer one's ridge, which covers the rest (as filled, its pixels cost
            // the 1.6 several milliseconds); its colour there as it would have been.
            float bottom = SCREEN_HEIGHT;
            if (!fading && range + 1 < RANGES)
                bottom = std::clamp(ridgeAt(range + 1, x), ridge, static_cast<float>(SCREEN_HEIGHT));
            float share = (bottom - ridge) / std::max(static_cast<float>(SCREEN_HEIGHT) - ridge, 1.0f);
            float red = shade * tint[0] + 0.02f;
            float green = shade * tint[1] + 0.02f;
            float blue = shade * tint[2] + 0.04f;
            glColor4f(red, green, blue, presence);
            glVertex3f(x, ridge, 0.0f);
            glColor4f(red + (0.0f - red) * share, green + (0.0f - green) * share, blue + (0.01f - blue) * share, presence);
            glVertex3f(x, bottom, 0.0f);
        }
        glEnd();
    }
    glDisable(GL_BLEND);
}

// Soft glass lenses drifting, each a faint disc with a bright rim.
void DrawLenses(float seconds, float presence, Tint tint)
{
    SetScreenPixels();
    Additive();
    for (uint32_t lens = 0; lens < 7; lens++) {
        float radius = 70.0f + 90.0f * render::ScatterRandom(lens * 4);
        float x = std::fmod(render::ScatterRandom(lens * 4 + 1) * (SCREEN_WIDTH + 400.0f) + seconds * (25.0f + 20.0f * render::ScatterRandom(lens * 4 + 2)),
                            SCREEN_WIDTH + 400.0f) - 200.0f;
        float y = SCREEN_HEIGHT * (0.15f + 0.7f * render::ScatterRandom(lens * 4 + 3)) + 30.0f * std::sin(seconds * 0.7f + static_cast<float>(lens));
        glBegin(GL_TRIANGLE_FAN);
        glColor4f(tint[0], tint[1], tint[2], 0.03f * presence);
        glVertex3f(x, y, 0.0f);
        for (int step = 0; step <= 48; step++) {
            float angle = 2.0f * PI * static_cast<float>(step) / 48.0f;
            glColor4f(tint[0], tint[1], tint[2], 0.14f * presence);
            glVertex3f(x + radius * std::cos(angle), y + radius * std::sin(angle), 0.0f);
        }
        glEnd();
        glBegin(GL_LINE_STRIP);
        for (int step = 0; step <= 48; step++) {
            float angle = 2.0f * PI * static_cast<float>(step) / 48.0f;
            float highlight = std::max(0.0f, std::cos(angle + 2.3f));
            glColor4f(0.8f + 0.2f * tint[0], 0.8f + 0.2f * tint[1], 0.9f, (0.15f + 0.5f * highlight) * presence);
            glVertex3f(x + radius * std::cos(angle), y + radius * std::sin(angle), 0.0f);
        }
        glEnd();
    }
    glDisable(GL_BLEND);
}

// A plasma of sine waves in a 64 x 64 texture, made anew each frame and stretched over the screen.
constexpr int PLASMA_SIZE = 64;
GLuint plasmaTexture = 0;
std::vector<uint8_t> plasmaTexels(PLASMA_SIZE * PLASMA_SIZE * 4);

void DrawPlasma(float seconds, float presence, Tint tint)
{
    for (int y = 0; y < PLASMA_SIZE; y++) {
        for (int x = 0; x < PLASMA_SIZE; x++) {
            auto u = static_cast<float>(x) / PLASMA_SIZE;
            auto v = static_cast<float>(y) / PLASMA_SIZE;
            float value = std::sin(u * 9.0f + seconds) + std::sin(v * 7.0f - seconds * 1.3f) + std::sin((u + v) * 6.0f + seconds * 0.7f) +
                          std::sin(std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)) * 14.0f - seconds * 2.0f);
            float colour[3];
            HueColour(value * 0.12f + seconds * 0.03f, colour);
            uint8_t *texel = &plasmaTexels[static_cast<size_t>((y * PLASMA_SIZE + x) * 4)];
            for (int channel = 0; channel < 3; channel++)
                texel[channel] = static_cast<uint8_t>(255.0f * (0.5f * colour[channel] + 0.5f * tint[channel]) * (0.55f + 0.45f * std::sin(value * 1.5f)));
            texel[3] = 255;
        }
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, plasmaTexture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, PLASMA_SIZE, PLASMA_SIZE, GL_RGBA, GL_UNSIGNED_BYTE, plasmaTexels.data());
    SetScreenPixels();
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(0.4f * presence, 0.4f * presence, 0.4f * presence, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(0.0f, 0.0f, 0.0f);
    glTexCoord2f(1.0f, 0.0f);
    glVertex3f(SCREEN_WIDTH, 0.0f, 0.0f);
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f);
    glTexCoord2f(0.0f, 1.0f);
    glVertex3f(0.0f, SCREEN_HEIGHT, 0.0f);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// A ball of dots bouncing on its shadow and turning.
void DrawDotBall(float seconds, float presence, Tint tint)
{
    SetPerspective();
    constexpr int DOTS = 360;
    float bounce = std::fabs(std::sin(seconds * 1.9f));
    float centreY = -2.6f + 4.2f * bounce;
    float turn = seconds * 0.8f;
    for (int dot = 0; dot < DOTS; dot++) {
        // Points spread evenly over the sphere along a spiral (the golden angle apart).
        float height = 1.0f - 2.0f * (static_cast<float>(dot) + 0.5f) / DOTS;
        float ring = std::sqrt(1.0f - height * height);
        float angle = static_cast<float>(dot) * 2.39996f + turn;
        float x = 3.0f * ring * std::cos(angle);
        float z = 3.0f * ring * std::sin(angle);
        float facing = 0.5f + 0.5f * z / 3.0f;
        AddVertex(x, centreY + 3.0f * height, -18.0f + z, tint[0], tint[1], tint[2], (0.35f + 0.65f * facing) * presence);
        AddVertex(x * 1.1f, -6.6f, -18.0f + z * 1.1f, 0.2f * tint[0], 0.2f * tint[1], 0.25f * tint[2], (0.25f + 0.3f * bounce) * presence);
    }
    DrawBatchAsDots(14.0f, 16.0f);
}

// Rings of ripples spreading over dark water.
void DrawRipples(float seconds, float presence, Tint tint)
{
    SetPerspective();
    glRotatef(24.0f, 1.0f, 0.0f, 0.0f);
    Additive();
    glLineWidth(2.0f);
    for (int ring = 0; ring < 26; ring++) {
        float radius = std::fmod(static_cast<float>(ring) * 1.4f + seconds * 2.0f, 36.4f);
        float alpha = std::clamp(radius / 4.0f, 0.0f, 1.0f) * (1.0f - radius / 36.4f) * 0.55f * presence;
        for (int step = 0; step < 96; step++) {
            float from = 2.0f * PI * static_cast<float>(step) / 96.0f;
            float to = 2.0f * PI * static_cast<float>(step + 1) / 96.0f;
            AddVertex(radius * std::cos(from), -5.0f, -22.0f + radius * std::sin(from), 0.5f * tint[0], 0.7f * tint[1], tint[2], alpha);
            AddVertex(radius * std::cos(to), -5.0f, -22.0f + radius * std::sin(to), 0.5f * tint[0], 0.7f * tint[1], tint[2], alpha);
        }
    }
    DrawBatch(GL_LINES);
    glLineWidth(1.0f);
    glDisable(GL_BLEND);
}

// A field of dots rolling in sine waves towards the viewer.
void DrawDotField(float seconds, float presence, Tint tint)
{
    SetPerspective();
    constexpr int ACROSS = 44;
    constexpr int DEEP = 40;
    float travel = std::fmod(seconds * 4.0f, 1.5f);
    for (int row = 0; row < DEEP; row++) {
        float z = -3.0f - static_cast<float>(row) * 1.5f + travel;
        float phase = seconds * 4.0f - travel - static_cast<float>(row) * 1.5f;
        for (int column = 0; column < ACROSS; column++) {
            float x = (static_cast<float>(column) - ACROSS / 2.0f) * 1.3f;
            float wave = std::sin(x * 0.35f + seconds * 1.1f) * std::cos(phase * 0.3f) * 1.4f;
            float fade = std::clamp((z + 60.0f) / 25.0f, 0.0f, 1.0f) * presence;
            float lift = 0.5f + 0.5f * wave / 1.4f;
            AddVertex(x, -4.0f + wave, z, tint[0] * (0.4f + 0.6f * lift), tint[1] * (0.6f + 0.4f * lift), tint[2], fade);
        }
    }
    DrawBatchAsDots(10.0f, 6.0f);
}

// A city's lights rushing by below, under a glowing horizon.
void DrawCity(float seconds, float presence, Tint tint)
{
    SetScreenPixels();
    Additive();
    glBegin(GL_QUADS);
    glColor4f(tint[0], tint[1] * 0.7f, tint[2] * 0.6f, 0.0f);
    glVertex3f(0.0f, SCREEN_HEIGHT * 0.3f, 0.0f);
    glVertex3f(SCREEN_WIDTH, SCREEN_HEIGHT * 0.3f, 0.0f);
    glColor4f(tint[0], tint[1] * 0.7f, tint[2] * 0.6f, 0.3f * presence);
    glVertex3f(SCREEN_WIDTH, SCREEN_HEIGHT * 0.52f, 0.0f);
    glVertex3f(0.0f, SCREEN_HEIGHT * 0.52f, 0.0f);
    glEnd();
    glDisable(GL_BLEND);
    SetPerspective();
    constexpr float SPACING = 3.0f;
    float travel = std::fmod(seconds * 9.0f, SPACING);
    for (int row = 0; row < 32; row++) {
        auto block = static_cast<uint32_t>(std::floor(seconds * 9.0f / SPACING)) + static_cast<uint32_t>(row);
        float z = -2.0f - static_cast<float>(row) * SPACING + travel;
        for (int column = -16; column <= 16; column++) {
            auto seed = block * 97U + static_cast<uint32_t>(column + 16);
            if (render::ScatterRandom(seed) < 0.45f)
                continue;
            float warm = render::ScatterRandom(seed + 7);
            float fade = std::clamp((z + 96.0f) / 40.0f, 0.0f, 1.0f) * presence;
            AddVertex(static_cast<float>(column) * SPACING, -4.0f, z, 1.0f, 0.55f + 0.4f * warm, 0.25f + 0.7f * warm, fade);
        }
    }
    DrawBatchAsDots(9.0f, 6.0f);
}

// A ring of dots turning about a leaning axis.
void DrawRing(float seconds, float presence, Tint tint)
{
    SetPerspective();
    glTranslatef(0.0f, 0.0f, -20.0f);
    glRotatef(62.0f, 1.0f, 0.0f, 0.2f);
    glRotatef(seconds * 20.0f, 0.0f, 0.0f, 1.0f);
    for (int around = 0; around < 64; around++) {
        float angle = 2.0f * PI * static_cast<float>(around) / 64.0f;
        for (int tube = 0; tube < 10; tube++) {
            float tubeAngle = 2.0f * PI * static_cast<float>(tube) / 10.0f;
            float radius = 7.0f + 1.4f * std::cos(tubeAngle);
            float light = 0.4f + 0.6f * std::max(0.0f, std::sin(tubeAngle + 0.8f));
            AddVertex(radius * std::cos(angle), radius * std::sin(angle), 1.4f * std::sin(tubeAngle), tint[0] * light, tint[1] * light, tint[2] * light,
                      presence);
        }
    }
    DrawBatchAsDots(12.0f, 20.0f);
}

void DrawMotif(Motif motif, float seconds, float presence, Tint tint)
{
    switch (motif) {
    case Motif::MOUNTAINS:
        DrawMountains(seconds, presence, tint);
        break;
    case Motif::RAYS:
        DrawRays(seconds, presence, tint);
        break;
    case Motif::STARS:
        DrawStars(seconds, presence, tint, 6.0f);
        break;
    case Motif::GLASS:
        DrawGlass(seconds, presence, tint);
        break;
    case Motif::DOT_TUNNEL:
        DrawDotTunnel(seconds, presence);
        break;
    case Motif::CIRCLES:
        DrawCircles(seconds, presence, tint);
        break;
    case Motif::STRIPES:
        DrawStripes(seconds, presence, tint);
        break;
    case Motif::EMBERS:
        DrawEmbers(seconds, presence);
        break;
    case Motif::LENSES:
        DrawLenses(seconds, presence, tint);
        break;
    case Motif::PLASMA:
        DrawPlasma(seconds, presence, tint);
        break;
    case Motif::DOT_BALL:
        DrawDotBall(seconds, presence, tint);
        break;
    case Motif::RIPPLES:
        DrawRipples(seconds, presence, tint);
        break;
    case Motif::DOT_FIELD:
        DrawDotField(seconds, presence, tint);
        break;
    case Motif::CITY:
        DrawCity(seconds, presence, tint);
        break;
    case Motif::RING:
        DrawRing(seconds, presence, tint);
        break;
    }
}

// --- The card and the lines

// A shade of black behind the lines, so the motif never runs through the text: it fades in from above them.
void DrawTextShade(float presence)
{
    SetScreenPixels();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    float strength = 0.82f * presence;
    glBegin(GL_QUADS);
    glColor4f(0.0f, 0.0f, 0.0f, 0.0f);
    glVertex3f(0.0f, 330.0f, 0.0f);
    glVertex3f(SCREEN_WIDTH, 330.0f, 0.0f);
    glColor4f(0.0f, 0.0f, 0.0f, strength);
    glVertex3f(SCREEN_WIDTH, 400.0f, 0.0f);
    glVertex3f(0.0f, 400.0f, 0.0f);
    glVertex3f(0.0f, 400.0f, 0.0f);
    glVertex3f(SCREEN_WIDTH, 400.0f, 0.0f);
    glVertex3f(SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f);
    glVertex3f(0.0f, SCREEN_HEIGHT, 0.0f);
    glEnd();
    glDisable(GL_BLEND);
}

// The glow: the card's frame and the lines drawn again (the lines GLOW_LINES as strong, the frame GLOW_FRAME as bright),
// blurred and added over the screen once. Their glow was 1.1 strong from sources a tenth dimmer; over 1 it is added in
// two full-screen passes, each costing the 1.6 some 3 ms (2026-12-06).
constexpr float GLOW_LINES = 0.77f;
constexpr float GLOW_FRAME = 0.99f;
// Its target, a fifth of the screen across (its blur at twice that cost the 1.6 some 4 ms more, 2026-12-06), and the
// blur's spread in its texels: as wide on the screen as at twice the size.
constexpr int GLOW_WIDTH = 256;
constexpr int GLOW_HEIGHT = 128;
constexpr float GLOW_SPREAD = 0.9f;
constexpr float CARD_WIDTH = 512.0f;
constexpr float CARD_HEIGHT = 320.0f;
constexpr float CARD_CENTRE_Y = 196.0f;
constexpr float FRAME = 5.0f;
constexpr float TEXT_TOP = 392.0f;
constexpr float LINE_STEP = 72.0f;      // the 1993 42 lines, larger
constexpr float TEXT_WIDTH_SCALE = 2.4f;  // a 1993 pixel across, and down
constexpr float TEXT_HEIGHT_SCALE = 1.72f;

render::VintageFont font;
bool fontReady = false;

// The card: its frame in the tint, the picture inside; swung about its upright axis by its speed.
void DrawCard(const CreditPicture &picture, const Slide &slide, bool frameOnly)
{
    SetPixelPerspective();
    float centreX = SCREEN_WIDTH / 2.0f + slide.side * slide.share * (SCREEN_WIDTH + CARD_WIDTH) / 2.0f * 1.05f;
    glTranslatef(centreX, CARD_CENTRE_Y, 0.0f);
    glRotatef(std::clamp(slide.speed * slide.side * 260.0f, -40.0f, 40.0f), 0.0f, 1.0f, 0.0f);
    float halfWidth = CARD_WIDTH / 2.0f;
    float halfHeight = CARD_HEIGHT / 2.0f;
    float level = frameOnly ? GLOW_FRAME : 1.0f;
    glBegin(GL_QUADS);
    glColor4f(picture.tint[0] * level, picture.tint[1] * level, picture.tint[2] * level, 1.0f);
    glVertex3f(-halfWidth - FRAME, -halfHeight - FRAME, 0.0f);
    glVertex3f(halfWidth + FRAME, -halfHeight - FRAME, 0.0f);
    glColor4f(picture.tint[0] * 0.4f * level, picture.tint[1] * 0.4f * level, picture.tint[2] * 0.4f * level, 1.0f);
    glVertex3f(halfWidth + FRAME, halfHeight + FRAME, 0.0f);
    glVertex3f(-halfWidth - FRAME, halfHeight + FRAME, 0.0f);
    glEnd();
    if (frameOnly) {
        // Black over the picture, so only the frame glows.
        glColor4f(0.0f, 0.0f, 0.0f, 1.0f);
    } else {
        glActiveTexture(GL_TEXTURE0);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, picture.texture);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    }
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(-halfWidth, -halfHeight, 0.0f);
    glTexCoord2f(picture.right, 0.0f);
    glVertex3f(halfWidth, -halfHeight, 0.0f);
    glTexCoord2f(picture.right, picture.bottom);
    glVertex3f(halfWidth, halfHeight, 0.0f);
    glTexCoord2f(0.0f, picture.bottom);
    glVertex3f(-halfWidth, halfHeight, 0.0f);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// The screen's lines, centred, the role (before " - ") in the tint and the name in white, lowered by drop pixels.
void DrawLines(const CreditScreen &screen, const CreditPicture &picture, float drop, float alpha)
{
    SetScreenPixels();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    for (size_t index = 0; index < screen.lines.size(); index++) {
        if (screen.lines[index] == nullptr)
            break;
        std::string_view line = screen.lines[index];
        if (line.empty())
            continue;
        size_t dash = line.find(" - ");
        std::string_view role = dash == std::string_view::npos ? std::string_view{} : line.substr(0, dash + 3);
        std::string_view name = dash == std::string_view::npos ? line : line.substr(dash + 3);
        float width = render::MeasureVintageText(font, line, 1.0f);
        glPushMatrix();
        glTranslatef(SCREEN_WIDTH / 2.0f, TEXT_TOP + static_cast<float>(index) * LINE_STEP + drop, 0.0f);
        glScalef(TEXT_WIDTH_SCALE, TEXT_HEIGHT_SCALE, 1.0f);
        float left = -width / 2.0f;
        const float *tint = picture.tint;
        render::DrawVintageText(font, left, 0.0f, 1.0f, role, 0.55f + 0.45f * tint[0], 0.55f + 0.45f * tint[1], 0.55f + 0.45f * tint[2], alpha);
        render::DrawVintageText(font, left + render::MeasureVintageText(font, role, 1.0f), 0.0f, 1.0f, name, 1.0f, 1.0f, 1.0f, alpha);
        glPopMatrix();
    }
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The frame

constexpr int FONT_WIDTH = 1500;
constexpr int FONT_HEIGHT = 32;
constexpr char FONT_ORDER[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/?!:,.\"()+-";

render::Afterglow glow;
bool glowReady = false;
bool picturesReady = false;
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;  // the preparation's last step

}  // namespace

namespace parts {

void PrepareCredits()
{
    if (prepared)
        return;
    prepared = true;
    demo::preparation::RunInBackground([] {
        picturesReady = MakePicturesTexels();
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        for (size_t index = 0; index < pictures.size(); index++)
            MakePictureTexture(pictures[index], pictureTexels[index]);
    });
}

void StartCredits()
{
    PrepareCredits();
    demo::preparation::Finish(preparedTicket);
    const std::vector<uint8_t> &strip = demo::LoadDataFile("CRED_FONT.BIN");
    fontReady = false;
    if (strip.size() >= static_cast<size_t>(FONT_WIDTH * FONT_HEIGHT)) {
        render::VintageStrip source{strip.data(), FONT_WIDTH, FONT_HEIGHT, 9, FONT_ORDER, 8, 2};
        fontReady = render::BuildVintageFont(font, source, 2);
    }
    dotTexture = render::MakeSoftDotTexture(32);
    glGenTextures(1, &plasmaTexture);
    glBindTexture(GL_TEXTURE_2D, plasmaTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, PLASMA_SIZE, PLASMA_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, plasmaTexels.data());
    glowReady = render::CreateAfterglow(glow, GLOW_WIDTH, GLOW_HEIGHT, false);
}

void DrawCredits(const demo::PartTime &time)
{
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    if (!picturesReady)
        return;
    auto index = static_cast<size_t>(std::clamp(time.ticks / SCREEN_TICKS, 0.0, static_cast<double>(SCREENS.size() - 1)));
    double tick = time.ticks - static_cast<double>(index) * SCREEN_TICKS;
    const CreditScreen &screen = SCREENS[index];
    const CreditPicture &picture = pictures[static_cast<size_t>(screen.picture)];
    Slide slide = SlideAt(tick);
    float presence = 1.0f - slide.share;
    auto seconds = static_cast<float>(time.seconds);
    DrawMotif(screen.motif, seconds, presence * 0.9f, picture.tint);
    DrawTextShade(presence);
    DrawCard(picture, slide, false);
    float drop = slide.share * SCREEN_HEIGHT / 2.0f;
    if (fontReady)
        DrawLines(screen, picture, drop, presence);
    if (!glowReady)
        return;
    render::BeginAfterglow(glow);
    DrawCard(picture, slide, true);
    if (fontReady)
        DrawLines(screen, picture, drop, presence * GLOW_LINES);
    render::FinishAfterglow(glow, GLOW_SPREAD, 1.0f);
}

void StopCredits()
{
    prepared = false;
    for (CreditPicture &picture : pictures) {
        glDeleteTextures(1, &picture.texture);
        picture.texture = 0;
    }
    if (fontReady)
        render::DeleteVintageFont(font);
    fontReady = false;
    glDeleteTextures(1, &dotTexture);
    glDeleteTextures(1, &plasmaTexture);
    dotTexture = 0;
    plasmaTexture = 0;
    if (glowReady)
        render::DeleteAfterglow(glow);
    glowReady = false;
}

}  // namespace parts
