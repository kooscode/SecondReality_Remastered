// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The tech font (tech_font.hpp). Each letter is a few polylines through points on a grid 10 units tall (y down), its
// corners cut at 45 degrees; its strokes are 2 * HALF_WIDTH units wide around them. The atlas holds each letter at
// SCALE texels a unit, worked out from each texel's distance to the nearest stroke: alpha its coverage, luminance a
// thin line just inside the stroke's edge. A quarter-size copy of the coverage, blurred a little, is the glow.

#include "render/tech_font.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace render {

namespace {

constexpr float CAP_HEIGHT = 10.0f;
constexpr float HALF_WIDTH = 0.75f;    // half a stroke, in units
constexpr float LETTER_GAP = 2.2f;     // between two letters' strokes
constexpr float SPACE_ADVANCE = 5.0f;

// --- The letters

struct Point {
    float x;
    float y;
};

using Polyline = std::vector<Point>;

struct Letter {
    float width = 0.0f;  // the strokes' extent across, from 0; 0 with no strokes: not in the font
    std::vector<Polyline> strokes;
};

std::array<Letter, 128> letters;

void DefineLetters()
{
    letters = {};
    auto define = [](char character, float width, std::vector<Polyline> strokes) {
        letters[static_cast<size_t>(character)] = Letter{width, std::move(strokes)};
    };
    define('A', 7.0f, {{{0, 10}, {0, 2}, {2, 0}, {5, 0}, {7, 2}, {7, 10}}, {{0, 6}, {7, 6}}});
    define('B', 7.0f, {{{0, 0}, {5, 0}, {7, 2}, {7, 3.5f}, {5.5f, 5}, {0, 5}}, {{5.5f, 5}, {7, 6.5f}, {7, 8}, {5, 10}, {0, 10}, {0, 0}}});
    define('D', 7.0f, {{{0, 0}, {5, 0}, {7, 2}, {7, 8}, {5, 10}, {0, 10}, {0, 0}}});
    define('E', 6.5f, {{{6.5f, 0}, {0, 0}, {0, 10}, {6.5f, 10}}, {{0, 5}, {5, 5}}});
    define('H', 7.0f, {{{0, 0}, {0, 10}}, {{7, 0}, {7, 10}}, {{0, 5}, {7, 5}}});
    define('I', 0.0001f, {{{0, 0}, {0, 10}}});
    define('K', 7.0f, {{{0, 0}, {0, 10}}, {{7, 0}, {2.5f, 5}, {7, 10}}, {{0, 5}, {2.5f, 5}}});
    define('L', 6.5f, {{{0, 0}, {0, 10}, {6.5f, 10}}});
    define('M', 9.0f, {{{0, 10}, {0, 0}, {4.5f, 5}, {9, 0}, {9, 10}}});
    define('O', 7.0f, {{{2, 0}, {5, 0}, {7, 2}, {7, 8}, {5, 10}, {2, 10}, {0, 8}, {0, 2}, {2, 0}}});
    define('R', 7.0f, {{{0, 10}, {0, 0}, {5, 0}, {7, 2}, {7, 3.5f}, {5.5f, 5}, {0, 5}}, {{4, 5}, {7, 8.5f}, {7, 10}}});
    define('S', 7.0f, {{{7, 1.5f}, {5.5f, 0}, {1.5f, 0}, {0, 1.5f}, {0, 3.5f}, {1.5f, 5}, {5.5f, 5}, {7, 6.5f}, {7, 8.5f}, {5.5f, 10}, {1.5f, 10}, {0, 8.5f}}});
    define('T', 7.0f, {{{0, 0}, {7, 0}}, {{3.5f, 0}, {3.5f, 10}}});
    define('W', 9.0f, {{{0, 0}, {0, 10}, {4.5f, 5}, {9, 10}, {9, 0}}});
    define('X', 7.0f, {{{0, 0}, {7, 10}}, {{7, 0}, {0, 10}}});
    define('Y', 7.0f, {{{0, 0}, {3.5f, 4.5f}, {7, 0}}, {{3.5f, 4.5f}, {3.5f, 10}}});
}

const Letter *FindLetter(char character)
{
    auto index = static_cast<unsigned char>(character);
    if (index >= letters.size() || letters[index].width <= 0.0f)
        return nullptr;
    return &letters[index];
}

// The distance in units from x, y (units, from the letter's origin) to the letter's nearest stroke centre line.
float StrokeDistance(const Letter &letter, float x, float y)
{
    float nearest = 1.0e9f;
    for (const Polyline &line : letter.strokes) {
        for (size_t index = 0; index + 1 < line.size(); index++) {
            Point a = line[index];
            Point b = line[index + 1];
            float abX = b.x - a.x;
            float abY = b.y - a.y;
            float length = abX * abX + abY * abY;
            float share = length > 0.0f ? std::clamp(((x - a.x) * abX + (y - a.y) * abY) / length, 0.0f, 1.0f) : 0.0f;
            float dx = x - (a.x + abX * share);
            float dy = y - (a.y + abY * share);
            nearest = std::min(nearest, dx * dx + dy * dy);
        }
    }
    return std::sqrt(nearest);
}

// How far the pen moves past letter (or a space, or what the font lacks).
float Advance(char character)
{
    const Letter *letter = FindLetter(character);
    return letter != nullptr ? letter->width + 2.0f * HALF_WIDTH + LETTER_GAP : SPACE_ADVANCE;
}

// --- The atlas

constexpr int SCALE = 8;             // texels a unit
constexpr float PADDING = 2.5f;      // units round each letter's strokes, for the glow and the mipmaps
constexpr int ATLAS_WIDTH = 2048;
constexpr int ATLAS_HEIGHT = 128;
constexpr int GLOW_REDUCTION = 4;

// Each letter's cell in the atlas: its left texel (its width follows from the letter's).
std::array<int, 128> cellLefts = {};

GLuint letterTexture = 0;
GLuint glowTexture = 0;

int CellWidth(const Letter &letter)
{
    return static_cast<int>(std::ceil((letter.width + 2.0f * PADDING) * SCALE));
}

constexpr int CELL_HEIGHT = static_cast<int>((CAP_HEIGHT + 2.0f * PADDING) * SCALE);
static_assert(CELL_HEIGHT <= ATLAS_HEIGHT);

// Luminance and alpha for each texel: the edge line and the coverage.
std::vector<uint8_t> DrawAtlas()
{
    std::vector<uint8_t> texels(static_cast<size_t>(ATLAS_WIDTH * ATLAS_HEIGHT * 2), 0);
    int left = 0;
    for (size_t index = 0; index < letters.size(); index++) {
        const Letter &letter = letters[index];
        if (letter.width <= 0.0f)
            continue;
        cellLefts[index] = left;
        int width = CellWidth(letter);
        for (int y = 0; y < CELL_HEIGHT; y++) {
            float unitY = (static_cast<float>(y) + 0.5f) / SCALE - PADDING;
            for (int x = 0; x < width && left + x < ATLAS_WIDTH; x++) {
                float unitX = (static_cast<float>(x) + 0.5f) / SCALE - PADDING;
                float distance = StrokeDistance(letter, unitX, unitY);
                float coverage = std::clamp((HALF_WIDTH + 0.09f - distance) / 0.18f, 0.0f, 1.0f);
                float fromEdge = (distance - (HALF_WIDTH - 0.17f)) / 0.12f;
                float edge = std::exp(-fromEdge * fromEdge) * coverage;
                uint8_t *texel = &texels[static_cast<size_t>((y * ATLAS_WIDTH + left + x) * 2)];
                texel[0] = static_cast<uint8_t>(255.0f * edge + 0.5f);
                texel[1] = static_cast<uint8_t>(255.0f * coverage + 0.5f);
            }
        }
        left += width;
    }
    return texels;
}

// One pass of a box blur, radius 2, along rows or columns.
void BoxBlur(std::vector<float> &values, int width, int height, bool alongRows)
{
    std::vector<float> source = values;
    int length = alongRows ? width : height;
    int lines = alongRows ? height : width;
    for (int line = 0; line < lines; line++) {
        for (int position = 0; position < length; position++) {
            float sum = 0.0f;
            for (int offset = -2; offset <= 2; offset++) {
                int at = std::clamp(position + offset, 0, length - 1);
                sum += alongRows ? source[static_cast<size_t>(line * width + at)] : source[static_cast<size_t>(at * width + line)];
            }
            size_t target = alongRows ? static_cast<size_t>(line * width + position) : static_cast<size_t>(position * width + line);
            values[target] = sum / 5.0f;
        }
    }
}

// The coverage a quarter the size, blurred once each way (a tight glow), brightened.
std::vector<uint8_t> DrawGlow(const std::vector<uint8_t> &atlas)
{
    constexpr int WIDTH = ATLAS_WIDTH / GLOW_REDUCTION;
    constexpr int HEIGHT = ATLAS_HEIGHT / GLOW_REDUCTION;
    std::vector<float> values(static_cast<size_t>(WIDTH * HEIGHT), 0.0f);
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            float sum = 0.0f;
            for (int down = 0; down < GLOW_REDUCTION; down++) {
                for (int across = 0; across < GLOW_REDUCTION; across++)
                    sum += atlas[static_cast<size_t>(((y * GLOW_REDUCTION + down) * ATLAS_WIDTH + x * GLOW_REDUCTION + across) * 2 + 1)];
            }
            values[static_cast<size_t>(y * WIDTH + x)] = sum / (GLOW_REDUCTION * GLOW_REDUCTION * 255.0f);
        }
    }
    BoxBlur(values, WIDTH, HEIGHT, true);
    BoxBlur(values, WIDTH, HEIGHT, false);
    std::vector<uint8_t> glow(values.size());
    for (size_t index = 0; index < values.size(); index++)
        glow[index] = static_cast<uint8_t>(std::min(1.0f, values[index] * 2.0f) * 255.0f + 0.5f);
    return glow;
}

GLuint MakeTexture(GLenum format, int width, int height, const std::vector<uint8_t> &texels)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), width, height, 0, format, GL_UNSIGNED_BYTE, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return texture;
}

}  // namespace

void MakeTechFont()
{
    DefineLetters();
    std::vector<uint8_t> atlas = DrawAtlas();
    std::vector<uint8_t> glow = DrawGlow(atlas);
    letterTexture = MakeTexture(GL_LUMINANCE_ALPHA, ATLAS_WIDTH, ATLAS_HEIGHT, atlas);
    glowTexture = MakeTexture(GL_ALPHA, ATLAS_WIDTH / GLOW_REDUCTION, ATLAS_HEIGHT / GLOW_REDUCTION, glow);
}

void FreeTechFont()
{
    glDeleteTextures(1, &letterTexture);
    glDeleteTextures(1, &glowTexture);
    letterTexture = 0;
    glowTexture = 0;
}

GLuint GetTechFontTexture(bool glow)
{
    return glow ? glowTexture : letterTexture;
}

float TechCapHeight(float unit)
{
    return CAP_HEIGHT * unit;
}

float MeasureTechText(std::string_view text, float unit)
{
    float width = 0.0f;
    for (char character : text)
        width += Advance(character);
    // No gap after the last letter.
    if (!text.empty() && FindLetter(text.back()) != nullptr)
        width -= LETTER_GAP;
    return width * unit;
}

void SendTechTextQuads(float centreX, float top, std::string_view text, float unit)
{
    float pen = centreX - MeasureTechText(text, unit) / 2.0f;
    glBegin(GL_QUADS);
    for (char character : text) {
        const Letter *letter = FindLetter(character);
        if (letter != nullptr) {
            float left = pen + (HALF_WIDTH - PADDING) * unit;
            float right = left + static_cast<float>(CellWidth(*letter)) / SCALE * unit;
            float cellTop = top - PADDING * unit;
            float bottom = cellTop + static_cast<float>(CELL_HEIGHT) / SCALE * unit;
            float u0 = static_cast<float>(cellLefts[static_cast<unsigned char>(character)]) / ATLAS_WIDTH;
            float u1 = u0 + static_cast<float>(CellWidth(*letter)) / ATLAS_WIDTH;
            float v1 = static_cast<float>(CELL_HEIGHT) / ATLAS_HEIGHT;
            glTexCoord2f(u0, 0.0f);
            glVertex2f(left, cellTop);
            glTexCoord2f(u0, v1);
            glVertex2f(left, bottom);
            glTexCoord2f(u1, v1);
            glVertex2f(right, bottom);
            glTexCoord2f(u1, 0.0f);
            glVertex2f(right, cellTop);
        }
        pen += Advance(character) * unit;
    }
    glEnd();
}

std::vector<TechTextPoint> FindTechTextPoints(float centreX, float top, std::string_view text, float unit, float step)
{
    std::vector<TechTextPoint> points;
    float width = MeasureTechText(text, unit);
    float textLeft = centreX - width / 2.0f;
    float pen = textLeft;
    for (char character : text) {
        const Letter *letter = FindLetter(character);
        if (letter != nullptr) {
            float originX = pen + HALF_WIDTH * unit;
            // On one grid across the whole text, so neighbouring letters do not double up their points.
            float reach = HALF_WIDTH * unit;
            float first = textLeft + step / 2.0f + step * std::ceil((originX - reach - textLeft - step / 2.0f) / step);
            for (float y = top - reach + step / 2.0f; y < top + CAP_HEIGHT * unit + reach; y += step) {
                for (float x = first; x < originX + letter->width * unit + reach; x += step) {
                    if (StrokeDistance(*letter, (x - originX) / unit, (y - top) / unit) < HALF_WIDTH)
                        points.push_back(TechTextPoint{x, y, width > 0.0f ? (x - textLeft) / width : 0.0f});
                }
            }
        }
        pen += Advance(character) * unit;
    }
    return points;
}

}  // namespace render
