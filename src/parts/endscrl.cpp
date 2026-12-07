// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// ENDSCRL remastered: the closing text scroller. The 1993 part (WILDFIRE's ENDSCRL/MAIN.C, the port's endscrl.cpp) scrolls
// ENDSCROL.TXT up a 640 x 400 screen in its 25 pixel serif font, one scanline every second 70 Hz tick, each line centred;
// a line "[NN" is a gap of NN scanlines (its two characters after the bracket read as digits, so "[8" and its carriage
// return make 45), and the line starting with '%' ends the part. Here the same text, in the same font redrawn smooth,
// rises at the same pace on a plane leaning back into a starfield with drifting nebulae, so each line enters at the
// bottom of the screen and leaves at the top at the second it did in 1993; the text glows softly, and the headings
// (lines ending in a colon) are lit in gold.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/glow_targets.hpp"
#include "render/scatter_random.hpp"
#include "render/sprites.hpp"
#include "render/vintage_font.hpp"

namespace {

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;

// --- The 1993 script: the text and its pace

constexpr int FONT_WIDTH = 1550;
constexpr int FONT_HEIGHT = 25;
constexpr char FONT_ORDER[] = "ABCDEFGHIJKLMNOPQRSTUVWXabcdefghijklmnopqrstuvwxyz0123456789!?,.:\x8f\x8f()+-*='Z\x84\x94Y/&";
constexpr int SPACE_WIDTH = 16;
constexpr int GLYPH_SPACING = 2;
constexpr int WINDOW_SCANLINES = 400;  // the 1993 screen's height
constexpr int WINDOW_WIDTH = 640;
// The first scanline was drawn 3 ticks into the part, then one every 2 ticks.
constexpr double FIRST_SCANLINE_TICKS = 3.0;
constexpr double TICKS_A_SCANLINE = 2.0;

// A line of text: where its top lies in the scroll (in scanlines from the first), where it starts across the 1993
// screen, and whether it is a heading.
struct ScrollLine {
    std::string text;
    float top;
    float left;
    bool heading;
};

std::vector<ScrollLine> scrollLines;
render::VintageFont font;

// The 1993 width of a line, as the part centred it: each character's glyph and 2 pixels after it, those without a
// glyph (the carriage return) too.
float LineWidth(const std::string &text)
{
    return render::MeasureVintageText(font, text, 1.0f);
}

void LayOutText()
{
    scrollLines.clear();
    const std::vector<uint8_t> &file = demo::LoadDataFile("ENDSCROL.TXT");
    std::string text(file.begin(), file.end());
    float top = 0.0f;
    size_t position = 0;
    while (position < text.size()) {
        size_t end = text.find('\n', position);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(position, end - position);
        position = end + 1;
        if (!line.empty() && line[0] == '%')
            return;
        if (!line.empty() && line[0] == '[') {
            int first = line.size() > 1 ? line[1] - '0' : 0;
            int second = line.size() > 2 ? line[2] - '0' : -'0';
            int gap = first * 10 + second;
            top += static_cast<float>(gap > 0 ? gap : 1);
            continue;
        }
        float left = std::floor((static_cast<float>(WINDOW_WIDTH - 1) - LineWidth(line)) / 2.0f);
        std::string shown;
        for (char character : line) {
            if (character != '\r' && character != '\t')
                shown += character;
        }
        bool heading = !shown.empty() && shown.back() == ':';
        if (!shown.empty())
            scrollLines.push_back(ScrollLine{shown, top, left, heading});
        top += static_cast<float>(FONT_HEIGHT);
    }
}

// How many scanlines have scrolled in at ticks into the part, fractional between ticks.
float ScrolledScanlines(double ticks)
{
    return static_cast<float>(std::max(0.0, (ticks - FIRST_SCANLINE_TICKS) / TICKS_A_SCANLINE + 1.0));
}

// --- The view: a plane leaning back

// The frustum's half height at distance 1, the plane's lean from upright, and how far its bottom edge is.
constexpr float VIEW_HALF_HEIGHT = 0.42f;
constexpr float PLANE_LEAN = 0.38f;
constexpr float PLANE_DISTANCE = 10.0f;
// How much wider than the screen's 1280 / 640 a 1993 pixel is drawn at the bottom edge, against its height of 1.8.
constexpr float BOTTOM_PIXEL_WIDTH = 1.55f;

void SetUpProjection()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    float right = VIEW_HALF_HEIGHT * static_cast<float>(SCREEN_WIDTH) / SCREEN_HEIGHT;
    glFrustum(-right * 0.5, right * 0.5, -VIEW_HALF_HEIGHT * 0.5, VIEW_HALF_HEIGHT * 0.5, 0.5, 400.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

// The modelview that puts the 1993 screen on the plane: x across in its pixels from its left edge, y down in scanlines
// from its top, so the window's bottom row lies on the screen's bottom edge and its top row on the top edge.
void LoadPlaneMatrix()
{
    float cosine = std::cos(PLANE_LEAN);
    float sine = std::sin(PLANE_LEAN);
    float length = 2.0f * PLANE_DISTANCE * VIEW_HALF_HEIGHT / (cosine - VIEW_HALF_HEIGHT * sine);
    float rowStep = length / WINDOW_SCANLINES;
    float columnStep = BOTTOM_PIXEL_WIDTH * PLANE_DISTANCE * VIEW_HALF_HEIGHT / (SCREEN_HEIGHT / 2.0f);
    float bottomY = -PLANE_DISTANCE * VIEW_HALF_HEIGHT;
    const GLfloat matrix[16] = {
        columnStep, 0.0f, 0.0f, 0.0f,
        0.0f, -rowStep * cosine, rowStep * sine, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        -columnStep * WINDOW_WIDTH / 2.0f, bottomY + length * cosine, -PLANE_DISTANCE - length * sine, 1.0f,
    };
    glLoadMatrixf(matrix);
}

// --- The text

// How bright a line is at row (its middle, in scanlines from the window's top): fading in over the bottom rows and out
// into the distance over the top ones.
float RowFade(float row)
{
    float fromBottom = std::clamp((static_cast<float>(WINDOW_SCANLINES) - row) / 28.0f, 0.0f, 1.0f);
    float fromTop = std::clamp((row + 6.0f) / 90.0f, 0.0f, 1.0f);
    return fromBottom * fromTop * (0.55f + 0.45f * fromTop);
}

// Draws every line inside the window at scrolled scanlines, times brightness.
void DrawLines(float scrolled, float brightness)
{
    float windowTop = scrolled - WINDOW_SCANLINES;
    auto first = std::lower_bound(scrollLines.begin(), scrollLines.end(), windowTop - FONT_HEIGHT, [](const ScrollLine &line, float top) {
        return line.top < top;
    });
    for (auto line = first; line != scrollLines.end() && line->top < scrolled; ++line) {
        float row = line->top - windowTop;
        float fade = RowFade(row + FONT_HEIGHT / 2.0f) * brightness;
        if (fade <= 0.0f)
            continue;
        if (line->heading)
            render::DrawVintageText(font, line->left, row, 1.0f, line->text, 1.0f, 0.82f, 0.45f, fade);
        else
            render::DrawVintageText(font, line->left, row, 1.0f, line->text, 0.92f, 0.95f, 1.0f, fade);
    }
}

// --- The sky: stars and nebulae

constexpr int STARS = 700;
constexpr float SKY_DEPTH = 120.0f;  // stars lie this far behind the plane's bottom, wrapping
constexpr int NEBULA_SIZE = 256;

struct Star {
    float x;
    float y;
    float z;
    float colour[4];
    float twinkle;
};

std::vector<Star> stars;
GLuint dotTexture = 0;
GLuint nebulaTexture = 0;

void MakeStars()
{
    stars.clear();
    for (int index = 0; index < STARS; index++) {
        auto seed = static_cast<uint32_t>(index * 7);
        float warmth = render::ScatterRandom(seed + 4);
        float x = (render::ScatterRandom(seed) - 0.5f) * 160.0f;
        float y = (render::ScatterRandom(seed + 1) - 0.5f) * 90.0f;
        Star star{x, y, -10.0f - render::ScatterRandom(seed + 2) * SKY_DEPTH,
                  {0.75f + 0.25f * warmth, 0.8f + 0.1f * warmth, 1.0f - 0.25f * warmth, 1.0f}, render::ScatterRandom(seed + 3) * 6.28f};
        stars.push_back(star);
    }
}

// Smooth value noise on a grid of cells texels apart, wrapping across size texels.
float ValueNoise(int x, int y, int cells, uint32_t seed)
{
    int across = NEBULA_SIZE / cells;
    int cellX = x / cells;
    int cellY = y / cells;
    float shareX = static_cast<float>(x % cells) / static_cast<float>(cells);
    float shareY = static_cast<float>(y % cells) / static_cast<float>(cells);
    shareX = shareX * shareX * (3.0f - 2.0f * shareX);
    shareY = shareY * shareY * (3.0f - 2.0f * shareY);
    auto corner = [&](int column, int row) {
        auto wrappedColumn = static_cast<uint32_t>((column % across + across) % across);
        auto wrappedRow = static_cast<uint32_t>((row % across + across) % across);
        return render::ScatterRandom(seed + wrappedColumn * 7919U + wrappedRow * 104729U);
    };
    float top = corner(cellX, cellY) + (corner(cellX + 1, cellY) - corner(cellX, cellY)) * shareX;
    float bottom = corner(cellX, cellY + 1) + (corner(cellX + 1, cellY + 1) - corner(cellX, cellY + 1)) * shareX;
    return top + (bottom - top) * shareY;
}

// Clouds of violet, blue and teal that wrap at the edges, from a few octaves of value noise: the texels, worked out by
// the preparation's worker (demo/preparation.hpp), then the texture.
std::vector<uint8_t> nebulaTexels;

void MakeNebulaTexels()
{
    std::vector<uint8_t> texels(static_cast<size_t>(NEBULA_SIZE * NEBULA_SIZE * 4));
    for (int y = 0; y < NEBULA_SIZE; y++) {
        for (int x = 0; x < NEBULA_SIZE; x++) {
            float density = 0.0f;
            float hue = 0.0f;
            float weight = 0.5f;
            for (int octave = 0; octave < 5; octave++) {
                int cells = 64 >> octave;
                density += weight * ValueNoise(x, y, cells, 11U + static_cast<uint32_t>(octave));
                hue += weight * ValueNoise(x, y, cells, 101U + static_cast<uint32_t>(octave));
                weight *= 0.5f;
            }
            float cloud = std::clamp((density - 0.42f) * 2.2f, 0.0f, 1.0f);
            cloud = cloud * cloud;
            // Teal through blue to magenta as hue rises.
            float shade = std::clamp((hue - 0.3f) * 2.5f, 0.0f, 1.0f);
            float red = shade < 0.5f ? 0.1f + 0.3f * shade : 0.25f + 1.3f * (shade - 0.5f);
            float green = shade < 0.5f ? 0.6f - 0.6f * shade : 0.3f - 0.2f * (shade - 0.5f);
            float blue = shade < 0.5f ? 0.8f + 0.4f * shade : 1.0f - 0.3f * (shade - 0.5f);
            uint8_t *texel = &texels[static_cast<size_t>((y * NEBULA_SIZE + x) * 4)];
            texel[0] = static_cast<uint8_t>(std::clamp(red * cloud, 0.0f, 1.0f) * 255.0f);
            texel[1] = static_cast<uint8_t>(std::clamp(green * cloud, 0.0f, 1.0f) * 255.0f);
            texel[2] = static_cast<uint8_t>(std::clamp(blue * cloud, 0.0f, 1.0f) * 255.0f);
            texel[3] = 255;
        }
    }
    nebulaTexels = std::move(texels);
}

void MakeNebula()
{
    const std::vector<uint8_t> &texels = nebulaTexels;
    glGenTextures(1, &nebulaTexture);
    glBindTexture(GL_TEXTURE_2D, nebulaTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, NEBULA_SIZE, NEBULA_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    nebulaTexels = std::vector<uint8_t>();
}

// Two layers of the nebula over the whole screen, drifting at their own pace, the far one fainter.
void DrawNebula(float seconds, float brightness)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, nebulaTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int layer = 0; layer < 2; layer++) {
        float scale = layer == 0 ? 1.3f : 0.8f;
        float driftX = seconds * (layer == 0 ? 0.0021f : -0.0013f);
        float driftY = seconds * (layer == 0 ? 0.0046f : 0.0071f) + static_cast<float>(layer) * 0.37f;
        float level = brightness * (layer == 0 ? 0.55f : 0.4f);
        float tint = 0.5f + 0.5f * std::sin(seconds * 0.02f + static_cast<float>(layer) * 2.0f);
        glColor4f(level * (0.8f + 0.2f * tint), level * 0.85f, level * (1.0f - 0.25f * tint), 1.0f);
        glBegin(GL_QUADS);
        glTexCoord2f(driftX, driftY);
        glVertex2f(0.0f, 0.0f);
        glTexCoord2f(driftX + scale * 1.78f, driftY);
        glVertex2f(1.0f, 0.0f);
        glTexCoord2f(driftX + scale * 1.78f, driftY + scale);
        glVertex2f(1.0f, 1.0f);
        glTexCoord2f(driftX, driftY + scale);
        glVertex2f(0.0f, 1.0f);
        glEnd();
    }
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

struct StarVertex {
    float position[3];
    float colour[4];
};

std::vector<StarVertex> starVertices;

// The stars, drifting slowly towards the viewer and up with the text, twinkling.
void DrawStars(float seconds, float scrolled, float brightness)
{
    starVertices.clear();
    float rise = scrolled * 0.004f;
    for (const Star &star : stars) {
        float z = star.z + std::fmod(seconds * 0.9f, SKY_DEPTH);
        if (z > -10.0f)
            z -= SKY_DEPTH;
        float y = std::fmod(star.y + rise * (60.0f / -z) + 45.0f, 90.0f) - 45.0f;
        float twinkle = 0.65f + 0.35f * std::sin(seconds * 2.3f + star.twinkle);
        float fade = std::clamp((z + SKY_DEPTH + 10.0f) / 30.0f, 0.0f, 1.0f) * twinkle * brightness;
        starVertices.push_back(StarVertex{{star.x, y, z}, {star.colour[0] * fade, star.colour[1] * fade, star.colour[2] * fade, fade}});
    }
    SetUpProjection();
    render::BeginDots(dotTexture, 25.0f);
    glPointSize(12.0f);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(StarVertex), starVertices.data()->position);
    glColorPointer(4, GL_FLOAT, sizeof(StarVertex), starVertices.data()->colour);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(starVertices.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    render::EndDots();
}

// --- The frame

render::Afterglow glow;
bool glowReady = false;
bool textReady = false;

// The part fades in from black over its first second; at its end the sky stays, and the end card comes up over it.
float PartBrightness(const demo::PartTime &time)
{
    return std::clamp(static_cast<float>(time.seconds) / 1.0f, 0.0f, 1.0f);
}

bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;  // the preparation's step

// The sky (nebula and stars) outlives the part: the start and end cards are drawn over it (parts.hpp), so it is made
// once and kept. Where the part left it, so the end card goes on from there.
bool skyReady = false;
bool skyOnScreen = false;  // a card left the sky on the screen (LeaveEndSkyOnScreen)
float lastSkySeconds = 0.0f;
float lastScrolled = 0.0f;
// The text's pace in scanlines a second (one every 2 ticks of 70 Hz), at which the stars keep rising on the end card.
constexpr float SCANLINES_A_SECOND = static_cast<float>(demo::VGA_HZ / TICKS_A_SCANLINE);

void MakeSky()
{
    if (skyReady)
        return;
    if (nebulaTexels.empty())
        MakeNebulaTexels();
    MakeStars();
    MakeNebula();
    dotTexture = render::MakeSoftDotTexture(32);
    skyReady = true;
}

}  // namespace

namespace parts {

void PrepareEndScroller()
{
    if (prepared || skyReady)
        return;
    prepared = true;
    preparedTicket = demo::preparation::RunInBackground(MakeNebulaTexels);
}

void PrepareEndSky()
{
    MakeSky();
}

void DrawEndSky(double secondsSinceCard, float brightness)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!skyReady)
        return;
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    auto since = static_cast<float>(secondsSinceCard);
    float seconds = lastSkySeconds + since;
    DrawNebula(seconds, brightness);
    DrawStars(seconds, lastScrolled + SCANLINES_A_SECOND * since, brightness);
}

void LeaveEndSkyOnScreen(double secondsSinceCard)
{
    auto since = static_cast<float>(secondsSinceCard);
    lastSkySeconds += since;
    lastScrolled += SCANLINES_A_SECOND * since;
    skyOnScreen = true;
}

bool EndSkyOnScreen()
{
    return skyOnScreen;
}


void StartEndScroller()
{
    PrepareEndScroller();
    if (prepared)
        demo::preparation::Finish(preparedTicket);
    const std::vector<uint8_t> &strip = demo::LoadDataFile("ENDSCRL_FONT.BIN");
    textReady = false;
    if (strip.size() >= static_cast<size_t>(FONT_WIDTH * FONT_HEIGHT)) {
        render::VintageStrip source{strip.data(), FONT_WIDTH, FONT_HEIGHT, 3, FONT_ORDER, SPACE_WIDTH, GLYPH_SPACING};
        textReady = render::BuildVintageFont(font, source, 4);
    }
    if (textReady)
        LayOutText();
    MakeSky();
    glowReady = render::CreateAfterglow(glow, 512, 256, false);
}

void DrawEndScroller(const demo::PartTime &time)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    auto seconds = static_cast<float>(time.seconds);
    float scrolled = ScrolledScanlines(time.ticks);
    float brightness = PartBrightness(time);
    lastSkySeconds = seconds;
    lastScrolled = scrolled;
    DrawNebula(seconds, brightness);
    DrawStars(seconds, scrolled, brightness);
    if (!textReady)
        return;
    SetUpProjection();
    LoadPlaneMatrix();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawLines(scrolled, 1.0f);
    glDisable(GL_BLEND);
    if (!glowReady)
        return;
    render::BeginAfterglow(glow);
    SetUpProjection();
    LoadPlaneMatrix();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawLines(scrolled, 0.8f);
    glDisable(GL_BLEND);
    render::FinishAfterglow(glow, 1.6f, 0.9f);
}

void StopEndScroller()
{
    prepared = false;
    render::DeleteVintageFont(font);
    if (glowReady)
        render::DeleteAfterglow(glow);
    glowReady = false;
    scrollLines.clear();
}

}  // namespace parts
