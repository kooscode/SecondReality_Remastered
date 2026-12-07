// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// ALKU remastered: the opening. The 1993 part (WILDFIRE's ALKU/MAIN.C, the port's alku.cpp) shows black (where the
// remaster's own credit now plays, remaster_credit.cpp), then three
// title cards fading in and out on the music's cues, then fades in the night landscape and scrolls it sideways, one
// pixel every 9 VGA ticks, while four credits fade in and out over the sky. Here the same cards and credits, at the
// seconds the 1993 part showed them, are written in its font made smooth, with a soft glow (render/title_font.hpp); the
// landscape is the redrawn picture 01 (or the 1993 one) panned across the 16:9 screen with parallax, the ground moving
// faster than the mountains and the sky slower; twinkling stars as point sprites, an aurora's slow curtains over the
// mountains and mist drifting through the valley, under a vignette. That backdrop goes on after ALKU, under U2A and
// PAM (DrawNightBackdrop).

#include <GL/gl.h>
#include <GL/glext.h>
#include <xodk.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string_view>
#include <vector>

#include "parts/parts.hpp"
#include "render/noise.hpp"
#include "render/picture.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"
#include "render/title_font.hpp"
#include "scene/bloom.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr int LANDSCAPE_PICTURE = 1;
constexpr int TITLE_PICTURE = 3;  // BEGLOGO's

// A ramp from 0 to 1 between start and end, eased at both ends.
float Ease(double seconds, double start, double end)
{
    double share = std::clamp((seconds - start) / (end - start), 0.0, 1.0);
    return static_cast<float>(share * share * (3.0 - 2.0 * share));
}

// --- The 1993 script, in seconds into the part (measured on the 1993 demo: the port's headless build)

// A palette fade of 64 VGA ticks, as the cards and credits faded in and out.
constexpr double TEXT_FADE = 64.0 / demo::VGA_HZ;
// The landscape faded in over 128 ticks from here, scrolling all the while until the scroll's end.
constexpr double LANDSCAPE_START = 38.0;
constexpr double LANDSCAPE_FADE = 128.0 / demo::VGA_HZ;
constexpr double SCROLL_END = 78.959;

// Whether the start card left its sky on the screen: ALKU's opening then goes on with it at full brightness.
bool skyFromCard = false;

// A line of text: its top on the 1993 screen's 400 lines, and whether it names a role (drawn smaller, tinted).
struct Line {
    std::string_view text;
    float row;
    bool role;
};

// Text shown from fadeIn, fading out from fadeOut.
struct Card {
    double fadeIn;
    double fadeOut;
    std::array<Line, 4> lines;
    bool overLandscape;
};

constexpr std::array CARDS = {
    Card{16.125, 21.301, {Line{"A", 120.0f, false}, Line{"Future Crew", 160.0f, false}, Line{"Production", 200.0f, false}}, false},
    Card{24.125, 29.291, {Line{"First Presented", 160.0f, false}, Line{"at Assembly 93", 200.0f, false}}, false},
    Card{30.205, 35.398, {Line{"in", 120.0f, false}, Line{"\x8f", 160.0f, false}, Line{"\x99", 179.0f, false}}, false},
    Card{48.397, 52.377, {Line{"Graphics", 150.0f, true}, Line{"Marvel", 190.0f, false}, Line{"Pixel", 230.0f, false}}, true},
    Card{56.358, 60.339, {Line{"Music", 150.0f, true}, Line{"Purple Motion", 190.0f, false}, Line{"Skaven", 230.0f, false}}, true},
    Card{64.320, 68.301,
         {Line{"Code", 130.0f, true}, Line{"Psi", 170.0f, false}, Line{"Trug", 210.0f, false}, Line{"Wildfire", 248.0f, false}}, true},
    Card{72.281, 76.262, {Line{"Additional Design", 150.0f, true}, Line{"Abyss", 190.0f, false}, Line{"Gore", 230.0f, false}}, true},
};

// --- The titles

// The 1993 text 1.25 times as large; the 400 lines spread to match around the screen's middle.
constexpr float ROW_HEIGHT = 2.25f;
constexpr float LINE_SPACING = 1.8f * 1.25f;

void DrawCard(const Card &card, double seconds)
{
    if (seconds < card.fadeIn || seconds > card.fadeOut + TEXT_FADE)
        return;
    // Linear, as the 1993 palette fades were.
    double fadingIn = std::clamp((seconds - card.fadeIn) / TEXT_FADE, 0.0, 1.0);
    double fadingOut = std::clamp((seconds - card.fadeOut) / TEXT_FADE, 0.0, 1.0);
    auto shown = static_cast<float>(fadingIn * (1.0 - fadingOut));
    // While shown the text drifts up a little and its letters spread, as film titles do.
    float age = static_cast<float>((seconds - card.fadeIn) / (card.fadeOut + TEXT_FADE - card.fadeIn));
    for (const Line &line : card.lines) {
        if (line.text.empty())
            continue;
        render::TitleStyle style;
        style.rowHeight = (line.role ? ROW_HEIGHT * 0.8f : ROW_HEIGHT) * (1.0f + 0.03f * age);
        style.tracking = 2.0f + 0.8f * age;
        style.alpha = shown;
        style.glow = 0.35f + 0.65f * (1.0f - shown);
        if (line.role) {
            style.red = 0.62f;
            style.green = 0.72f;
            style.blue = 1.0f;
        }
        float top = SCREEN_HEIGHT / 2.0f + (line.row + 8.0f - 200.0f) * LINE_SPACING - 8.0f * style.rowHeight - 6.0f * age;
        if (card.overLandscape)
            top -= 40.0f;
        render::DrawTitleText(SCREEN_WIDTH / 2.0f, top, line.text, style);
    }
}

// --- The landscape

// The picture is drawn this tall, a little taller than the screen, at its own shape.
constexpr float LANDSCAPE_HEIGHT = 770.0f;
constexpr float LANDSCAPE_TOP = (SCREEN_HEIGHT - LANDSCAPE_HEIGHT) / 2.0f;
constexpr int LANDSCAPE_STRIPS = 32;
constexpr float FASTEST_LAYER = 1.35f;

const render::Picture *landscape = nullptr;

// How fast the picture at height v (0 top, 1 bottom) moves against the mountains: the sky slower, the ground nearer
// the bottom faster.
float LayerSpeed(float v)
{
    if (v < 0.45f)
        return 0.75f + 0.25f * Ease(v, 0.0, 0.45);
    if (v < 0.66f)
        return 1.0f;
    return 1.0f + (FASTEST_LAYER - 1.0f) * Ease(v, 0.66, 1.0);
}

// The landscape's width on screen, and the share of the picture's width the screen shows.
float LandscapeWidth()
{
    return LANDSCAPE_HEIGHT * static_cast<float>(landscape->width) / static_cast<float>(landscape->height);
}

float VisibleShare()
{
    return std::min(1.0f, SCREEN_WIDTH / LandscapeWidth());
}

// Where the screen's left edge is in the picture (0 to 1 across) at height v, the pan going from 0 to 1.
float LeftEdgeAt(float v, float pan)
{
    float panRange = (1.0f - VisibleShare()) / FASTEST_LAYER;
    return pan * panRange * LayerSpeed(v);
}

// The pan, 0 to 1: the 1993 scroll was steady from the landscape's start to its end; here it eases in and out.
float PanAt(double seconds)
{
    double share = std::clamp((seconds - LANDSCAPE_START) / (SCROLL_END - LANDSCAPE_START), 0.0, 1.0);
    constexpr double EASED = 0.05;
    if (share < EASED)
        return static_cast<float>(share * share / (2.0 * EASED) / (1.0 - EASED));
    if (share > 1.0 - EASED) {
        double left = 1.0 - share;
        return static_cast<float>(1.0 - left * left / (2.0 * EASED) / (1.0 - EASED));
    }
    return static_cast<float>((share - EASED / 2.0) / (1.0 - EASED));
}

// While it fades in (brightness below 1) the landscape is added over ALKU's sky, which fades out as it comes in.
void DrawLandscape(float pan, float brightness)
{
    if (brightness < 1.0f) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
    }
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, landscape->texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(brightness, brightness, brightness, 1.0f);
    float share = VisibleShare();
    glBegin(GL_TRIANGLE_STRIP);
    for (int strip = 0; strip <= LANDSCAPE_STRIPS; strip++) {
        float v = static_cast<float>(strip) / LANDSCAPE_STRIPS;
        float y = LANDSCAPE_TOP + v * LANDSCAPE_HEIGHT;
        float left = LeftEdgeAt(v, pan);
        glTexCoord2f(left, v);
        glVertex2f(0.0f, y);
        glTexCoord2f(left + share, v);
        glVertex2f(SCREEN_WIDTH, y);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

// --- Stars

// How far down the picture its sky reaches, above every mountain: the redrawn picture's mountains rise higher.
float SkyBottom()
{
    return landscape->redrawn ? 0.52f : 0.40f;
}

struct Star {
    float u;  // where in the picture, 0 to 1 across
    float v;  // and down, within the sky
    float brightness;
    float twinkleRate;
    float twinklePhase;
    float colour[3];
    uint8_t size;  // 0 small, 1 medium, 2 bright with a glow
};

constexpr int STAR_COUNT = 320;
constexpr std::array<float, 3> STAR_SIZES = {3.0f, 5.0f, 9.0f};

std::vector<Star> stars;
GLuint dotTexture = 0;

// A small fixed random sequence, so the stars stand in the same places every time.
uint32_t randomState = 0x2468ACE1u;

float Random()
{
    randomState = randomState * 1664525u + 1013904223u;
    return static_cast<float>(randomState >> 8) / 16777216.0f;
}

void MakeStars()
{
    stars.clear();
    randomState = 0x2468ACE1u;
    for (int index = 0; index < STAR_COUNT; index++) {
        Star star{};
        star.u = Random();
        star.v = Random() * Random() * SkyBottom();
        float kind = Random();
        star.size = kind < 0.72f ? 0 : kind < 0.95f ? 1 : 2;
        star.brightness = 0.35f + 0.65f * Random();
        star.twinkleRate = 1.5f + 4.0f * Random();
        star.twinklePhase = 6.2832f * Random();
        float warmth = Random();
        star.colour[0] = 0.75f + 0.25f * warmth;
        star.colour[1] = 0.82f + 0.1f * warmth;
        star.colour[2] = 1.0f - 0.2f * warmth * warmth;
        stars.push_back(star);
    }
}

struct DotVertex {
    float position[2];
    float colour[4];
};

void DrawStars(double seconds, float pan, float visibility)
{
    std::array<std::vector<DotVertex>, 3> batches;
    float width = SCREEN_WIDTH / VisibleShare();
    for (const Star &star : stars) {
        float x = (star.u - LeftEdgeAt(star.v, pan)) * width;
        if (x < -10.0f || x > SCREEN_WIDTH + 10.0f)
            continue;
        float y = LANDSCAPE_TOP + star.v * LANDSCAPE_HEIGHT;
        float twinkle = 0.55f + 0.45f * std::sin(static_cast<float>(seconds) * star.twinkleRate + star.twinklePhase);
        // Near the mountains the haze dims them.
        float haze = 1.0f - Ease(star.v, SkyBottom() * 0.7, SkyBottom());
        float alpha = star.brightness * twinkle * twinkle * haze * visibility;
        batches[star.size].push_back(DotVertex{{x, y}, {star.colour[0], star.colour[1], star.colour[2], alpha}});
    }
    render::BeginDots(dotTexture, 1.0f);
    // Screen-space points: the same size at every distance.
    const GLfloat constantSize[3] = {1.0f, 0.0f, 0.0f};
    glPointParameterfv(GL_POINT_DISTANCE_ATTENUATION, constantSize);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    for (size_t size = 0; size < batches.size(); size++) {
        if (batches[size].empty())
            continue;
        glPointSize(STAR_SIZES[size]);
        glVertexPointer(2, GL_FLOAT, sizeof(DotVertex), batches[size].data()->position);
        glColorPointer(4, GL_FLOAT, sizeof(DotVertex), batches[size].data()->colour);
        glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(batches[size].size()));
        if (size == 2) {
            // The brightest once more, large and faint: their glow.
            for (DotVertex &vertex : batches[size])
                vertex.colour[3] *= 0.18f;
            glPointSize(28.0f);
            glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(batches[size].size()));
        }
    }
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    render::EndDots();
}

// --- Textures

GLuint MakeTexture(GLenum format, int width, int height, const std::vector<uint8_t> &pixels, GLint wrap)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), width, height, 0, format, GL_UNSIGNED_BYTE, pixels.data());
    return texture;
}

// --- The aurora

constexpr int AURORA_SIZE = 256;
constexpr int AURORA_SEGMENTS = 48;

GLuint auroraTexture = 0;

// The curtain: rays across (noise stretched tall), bright at its lower edge and fading upward.
GLuint MakeAuroraTexture()
{
    constexpr int HEIGHT = 64;
    std::vector<uint8_t> alpha(static_cast<size_t>(AURORA_SIZE * HEIGHT));
    for (int y = 0; y < HEIGHT; y++) {
        float up = static_cast<float>(y) / (HEIGHT - 1);  // 0 at the curtain's top, 1 at its foot
        float profile = std::pow(up, 2.2f) * (1.0f - Ease(up, 0.88, 1.0));
        for (int x = 0; x < AURORA_SIZE; x++) {
            float rays = render::TiledNoise(x, 0, AURORA_SIZE, 11) * 0.6f + render::TiledNoise(x * 3 % AURORA_SIZE, 1, AURORA_SIZE, 17) * 0.4f;
            rays = std::clamp((rays - 0.3f) * 2.2f, 0.0f, 1.0f);
            alpha[static_cast<size_t>(y * AURORA_SIZE + x)] = static_cast<uint8_t>(255.0f * profile * (0.35f + 0.65f * rays));
        }
    }
    return MakeTexture(GL_ALPHA, AURORA_SIZE, HEIGHT, alpha, GL_REPEAT);
}

// A curtain: its foot's height on screen, how tall it is, its colour at its foot and at its top, how it waves.
struct Curtain {
    float foot;
    float height;
    float footColour[3];
    float topColour[3];
    float waveLength;
    float waveSpeed;
    float drift;
    float strength;
};

constexpr std::array CURTAINS = {
    Curtain{305.0f, 240.0f, {0.2f, 1.0f, 0.55f}, {0.35f, 0.5f, 1.0f}, 520.0f, 0.32f, 0.008f, 0.5f},
    Curtain{255.0f, 200.0f, {0.6f, 0.3f, 1.0f}, {1.0f, 0.35f, 0.7f}, 760.0f, -0.24f, -0.006f, 0.4f},
    Curtain{345.0f, 150.0f, {0.15f, 0.85f, 0.8f}, {0.3f, 0.95f, 0.45f}, 410.0f, 0.18f, 0.004f, 0.26f},
};

void DrawAurora(double seconds, float pan, float visibility)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, auroraTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    auto time = static_cast<float>(seconds);
    // The curtains hang far away: they move with the sky.
    float skyShift = LeftEdgeAt(0.2f, pan) * SCREEN_WIDTH / VisibleShare();
    for (const Curtain &curtain : CURTAINS) {
        glBegin(GL_TRIANGLE_STRIP);
        for (int segment = 0; segment <= AURORA_SEGMENTS; segment++) {
            float x = -80.0f + (SCREEN_WIDTH + 160.0f) * static_cast<float>(segment) / AURORA_SEGMENTS;
            float world = x + skyShift;
            float phase = world / curtain.waveLength * 6.2832f + time * curtain.waveSpeed;
            float foot = curtain.foot + 38.0f * std::sin(phase) + 16.0f * std::sin(phase * 2.3f + 1.7f);
            // The curtain's top sways slowly, folding it.
            float sway = 46.0f * std::sin(phase * 0.7f + time * 0.35f);
            // Brighter and dimmer along its length, the bright stretches drifting slowly along it, and breathing.
            float strength = (0.45f + 0.55f * std::sin(world * 0.004f - time * 0.25f + curtain.waveLength)) *
                             (0.8f + 0.2f * std::sin(time * 0.5f + curtain.waveLength * 0.01f));
            float edges = Ease(x, -80.0, 200.0) * (1.0f - Ease(x, SCREEN_WIDTH - 200.0f, SCREEN_WIDTH + 80.0f));
            float alpha = curtain.strength * std::max(0.0f, strength) * edges * visibility;
            float u = world / 900.0f + time * curtain.drift;
            glColor4f(curtain.footColour[0], curtain.footColour[1], curtain.footColour[2], alpha);
            glTexCoord2f(u, 1.0f);
            glVertex2f(x, foot);
            glColor4f(curtain.topColour[0], curtain.topColour[1], curtain.topColour[2], alpha);
            glTexCoord2f(u + 0.02f, 0.0f);
            glVertex2f(x + sway, foot - curtain.height);
        }
        glEnd();
    }
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The mist

constexpr int MIST_SIZE = 128;

GLuint mistTexture = 0;

GLuint MakeMistTexture()
{
    std::vector<uint8_t> alpha(static_cast<size_t>(MIST_SIZE * MIST_SIZE));
    for (int y = 0; y < MIST_SIZE; y++) {
        for (int x = 0; x < MIST_SIZE; x++) {
            float value = std::clamp((render::TiledNoise(x, y, MIST_SIZE, 31) - 0.35f) * 2.0f, 0.0f, 1.0f);
            alpha[static_cast<size_t>(y * MIST_SIZE + x)] = static_cast<uint8_t>(255.0f * value);
        }
    }
    GLuint texture = MakeTexture(GL_ALPHA, MIST_SIZE, MIST_SIZE, alpha, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    return texture;
}

// A band of mist: from v top to v bottom of the landscape, densest in its middle, its texture across screen pixels at
// scale, moving with the ground at its height and with the wind.
void DrawMistBand(float top, float bottom, float scale, float wind, double seconds, float pan, float alpha)
{
    float width = SCREEN_WIDTH / VisibleShare();
    float ground = LeftEdgeAt((top + bottom) / 2.0f, pan) * width;
    float u = (ground + static_cast<float>(seconds) * wind) / scale;
    float v = static_cast<float>(seconds) * 0.01f;
    float yTop = LANDSCAPE_TOP + top * LANDSCAPE_HEIGHT;
    float yBottom = LANDSCAPE_TOP + bottom * LANDSCAPE_HEIGHT;
    float yMiddle = (yTop + yBottom) / 2.0f;
    float across = SCREEN_WIDTH / scale;
    float down = (yBottom - yTop) / scale * 2.0f;
    glBegin(GL_TRIANGLE_STRIP);
    const float rows[3] = {yTop, yMiddle, yBottom};
    const float alphas[3] = {0.0f, alpha, 0.0f};
    for (int row = 0; row < 3; row++) {
        float t = v + down * static_cast<float>(row) / 2.0f;
        glColor4f(0.62f, 0.7f, 0.9f, alphas[row]);
        glTexCoord2f(u, t);
        glVertex2f(0.0f, rows[row]);
        glTexCoord2f(u + across, t);
        glVertex2f(SCREEN_WIDTH, rows[row]);
    }
    glEnd();
}

void DrawMist(double seconds, float pan, float visibility)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, mistTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawMistBand(0.6f, 0.82f, 700.0f, 9.0f, seconds, pan, 0.16f * visibility);
    DrawMistBand(0.68f, 0.98f, 420.0f, 16.0f, seconds + 50.0, pan, 0.12f * visibility);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The vignette

GLuint vignetteTexture = 0;

// Darker towards the corners, multiplied over the whole screen.
GLuint MakeVignetteTexture()
{
    constexpr int SIZE = 64;
    std::vector<uint8_t> luminance(static_cast<size_t>(SIZE * SIZE));
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float dx = (static_cast<float>(x) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float dy = (static_cast<float>(y) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float distance = dx * dx * 0.8f + dy * dy;
            luminance[static_cast<size_t>(y * SIZE + x)] = static_cast<uint8_t>(255.0f * std::clamp(1.0f - 0.42f * distance, 0.0f, 1.0f));
        }
    }
    GLuint texture = MakeTexture(GL_LUMINANCE, SIZE, SIZE, luminance, GL_CLAMP_TO_EDGE);
    return texture;
}

// The vignette on unit 1 over what is drawn next, its coordinates from the screen position: every layer drawn
// darkened at the corners, as one multiplying pass over the finished backdrop would (the layers are added over the
// landscape), without that pass's read and write of the whole screen.
void UseVignette()
{
    static const GLfloat ACROSS[4] = {1.0f / SCREEN_WIDTH, 0.0f, 0.0f, 0.0f};
    static const GLfloat DOWN[4] = {0.0f, 1.0f / SCREEN_HEIGHT, 0.0f, 0.0f};
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, vignetteTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, ACROSS);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, DOWN);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glActiveTexture(GL_TEXTURE0);
}

void StopVignette()
{
    glActiveTexture(GL_TEXTURE1);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
}

// --- The night backdrop: the landscape with its sky, which U2A and PAM go on drawing

bool backdropPrepared = false;

// The landscape, its aurora, stars (unless stars is false) and mist, and the vignette, at seconds since ALKU began:
// faded in from the landscape's start, the pan held at the scroll's end after it.
void DrawBackdropLayers(double seconds, bool stars)
{
    if (seconds < LANDSCAPE_START || landscape == nullptr || landscape->texture == 0)
        return;
    float visibility = Ease(seconds, LANDSCAPE_START, LANDSCAPE_START + LANDSCAPE_FADE);
    // The sky's lights come up a little after the land.
    float lights = Ease(seconds, LANDSCAPE_START + 0.6, LANDSCAPE_START + LANDSCAPE_FADE + 1.5);
    float pan = PanAt(seconds);
    UseVignette();
    DrawLandscape(pan, visibility);
    DrawAurora(seconds, pan, lights);
    if (stars)
        DrawStars(seconds, pan, lights);
    DrawMist(seconds, pan, visibility);
    StopVignette();
}

// --- The backdrop kept in a texture for U2A and PAM

// Under U2A and PAM the backdrop is drawn into a texture holding the screen a sixth of its height a frame, in turn, and
// the texture put on the screen: there the pan holds still and the aurora, stars and mist move slowly, so a sixth
// renewed each frame (all of it ten times a second) looks the same, at a third of the cost of drawing every layer every
// frame (about 8 ms of the 1.6's frame at 720p). The texture is made with the backdrop, at ALKU's start: made when U2A
// began, it stalled that frame for 0.8 s.
constexpr int CACHE_STRIPS = 6;
// The texture's sides, powers of two holding the screen: swizzled, it is read far faster than a linear one.
constexpr int CACHE_WIDTH = 2048;
constexpr int CACHE_HEIGHT = 1024;

GLuint cacheTexture = 0;
GLuint cacheFramebuffer = 0;
int nextStrip = -1;  // the strip drawn next; -1 until the whole texture has been drawn once

// Makes the texture and its framebuffer object; false when the GL cannot (the backdrop is then drawn every frame).
bool CreateCache()
{
    glGenTextures(1, &cacheTexture);
    glBindTexture(GL_TEXTURE_2D, cacheTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, CACHE_WIDTH, CACHE_HEIGHT, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffersEXT(1, &cacheFramebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, cacheFramebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, cacheTexture, 0);
    bool complete = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    nextStrip = -1;
    if (!complete) {
        glDeleteFramebuffersEXT(1, &cacheFramebuffer);
        glDeleteTextures(1, &cacheTexture);
        cacheFramebuffer = 0;
        cacheTexture = 0;
    }
    return complete;
}

void DestroyCache()
{
    glDeleteFramebuffersEXT(1, &cacheFramebuffer);
    glDeleteTextures(1, &cacheTexture);
    cacheFramebuffer = 0;
    cacheTexture = 0;
}

// Draws the next strip into the texture (all of them the first time) and the texture over the screen, which is the
// framebuffer bound and in screen space.
void DrawCachedBackdrop(double seconds)
{
    GLint bound = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &bound);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, cacheFramebuffer);
    if (nextStrip >= 0) {
        constexpr int STRIP_HEIGHT = static_cast<int>(SCREEN_HEIGHT) / CACHE_STRIPS;
        glScissor(0, nextStrip * STRIP_HEIGHT, static_cast<GLsizei>(SCREEN_WIDTH), STRIP_HEIGHT);
        glEnable(GL_SCISSOR_TEST);
    }
    DrawBackdropLayers(seconds, true);
    glDisable(GL_SCISSOR_TEST);
    nextStrip = (nextStrip + 1) % CACHE_STRIPS;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, static_cast<GLuint>(bound));
    glDisable(GL_BLEND);
    constexpr float RIGHT = SCREEN_WIDTH / CACHE_WIDTH;
    constexpr float TOP = SCREEN_HEIGHT / CACHE_HEIGHT;
    // With the bloom's glow when it waits (scene/bloom.hpp): one pass over the screen for both.
    if (scene::DrawPictureWithBloomLight(cacheTexture, RIGHT, TOP))
        return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, cacheTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, TOP);
    glVertex2f(0.0f, 0.0f);
    glTexCoord2f(0.0f, 0.0f);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glTexCoord2f(RIGHT, 0.0f);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glTexCoord2f(RIGHT, TOP);
    glVertex2f(SCREEN_WIDTH, 0.0f);
    glEnd();
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace

namespace parts {

void PrepareNightBackdrop()
{
    if (backdropPrepared)
        return;
    landscape = &render::LoadPicture(LANDSCAPE_PICTURE);
    dotTexture = render::MakeSoftDotTexture(32);
    auroraTexture = MakeAuroraTexture();
    mistTexture = MakeMistTexture();
    vignetteTexture = MakeVignetteTexture();
    MakeStars();
    if (!CreateCache())
        xodk::debug::output::Print("ALKU: no texture for the backdrop: drawn whole under U2A and PAM\n");
    backdropPrepared = true;
}

void ReleaseNightBackdrop()
{
    if (!backdropPrepared)
        return;
    glDeleteTextures(1, &dotTexture);
    glDeleteTextures(1, &auroraTexture);
    glDeleteTextures(1, &mistTexture);
    glDeleteTextures(1, &vignetteTexture);
    DestroyCache();
    dotTexture = 0;
    auroraTexture = 0;
    mistTexture = 0;
    vignetteTexture = 0;
    render::ReleasePicture(LANDSCAPE_PICTURE);
    landscape = nullptr;
    backdropPrepared = false;
}

void DrawNightBackdrop(double seconds, bool stars)
{
    PrepareNightBackdrop();
    // What the backdrop changes, put back afterwards (XODK's OpenGL has no glPushAttrib).
    GLint viewport[4] = {};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC, &blendSource);
    glGetIntegerv(GL_BLEND_DST, &blendDestination);
    const std::array<GLenum, 4> capabilities = {GL_DEPTH_TEST, GL_CULL_FACE, GL_BLEND, GL_TEXTURE_2D};
    std::array<GLboolean, 4> enabled{};
    for (size_t index = 0; index < capabilities.size(); index++)
        enabled[index] = glIsEnabled(capabilities[index]);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    render::BeginScreenSpace();
    // The screen's through the texture once the landscape is up; else in the viewport drawn into (the screen's, or the
    // bloom's small target).
    if (stars && seconds >= LANDSCAPE_START + LANDSCAPE_FADE && cacheFramebuffer != 0) {
        DrawCachedBackdrop(seconds);
    } else {
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        DrawBackdropLayers(seconds, stars);
    }
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
    for (size_t index = 0; index < capabilities.size(); index++) {
        if (enabled[index] != GL_FALSE)
            glEnable(capabilities[index]);
        else
            glDisable(capabilities[index]);
    }
    glDepthMask(depthWrites);
}

void StartAlku()
{
    // The start card's sky (ENDSCRL's nebula and stars) goes on behind the opening's black until the landscape comes in;
    // made here when no card showed it (a replay, or a development start).
    parts::PrepareEndSky();
    skyFromCard = parts::EndSkyOnScreen();
    if (!render::LoadTitleFont())
        xodk::debug::output::Print("ALKU: ALKU_FONT.BIN is missing: no titles\n");
    PrepareNightBackdrop();
    parts::StartRemasterCredit();
    // U2A's and PAM's bloom (and above, the backdrop's texture): their targets take almost half a second to allocate,
    // unseen here, before the music starts.
    static_cast<void>(scene::CreateLightBloom());
}

void DrawAlku(const demo::PartTime &time)
{
    double seconds = time.seconds;
    // The sky as the start card left it (else fading in from black), crossfading into the landscape as it comes in: the
    // landscape is added over it at the same ease (DrawLandscape).
    float sky = (skyFromCard ? 1.0f : Ease(seconds, 0.0, 1.0)) * (1.0f - Ease(seconds, LANDSCAPE_START, LANDSCAPE_START + LANDSCAPE_FADE));
    if (sky > 0.0f) {
        parts::DrawEndSky(seconds, sky);
    } else {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    render::BeginScreenSpace();
    DrawBackdropLayers(seconds, true);
    parts::DrawRemasterCredit(seconds);
    for (const Card &card : CARDS)
        DrawCard(card, seconds);
}

void StopAlku()
{
    parts::StopRemasterCredit();
    render::FreeTitleFont();
    // U2A and PAM go on drawing the backdrop (DrawNightBackdrop): it stays prepared until one of them releases it.
}

}  // namespace parts
