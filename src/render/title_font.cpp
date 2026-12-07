// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The title font (title_font.hpp). ALKU_FONT.BIN holds the 1993 font as 32 rows of 1500 columns, two bits of coverage
// a pixel (0 to 3), the glyphs side by side in the order of ALKU's fonaorder, each found by the empty columns around it
// (the 1993 ALKU/MAIN.C does the same). Each glyph is drawn into an atlas 4 times as wide and 2.4 times as tall (the
// 1993 screen's 5:3 pixels), its coverage interpolated with a Catmull-Rom spline and its edge sharpened again with a
// smoothstep, so the letters keep their shape with smooth curves at any size. A quarter-size copy, blurred, is the glow.

#include "render/title_font.hpp"

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "demo/data_files.hpp"

namespace render {

namespace {

// --- The 1993 font

constexpr int SOURCE_COLUMNS = 1500;
constexpr int SOURCE_ROWS = 32;
constexpr int SPACE_WIDTH = 16;  // the 1993 space, in columns

// The glyphs in the order they stand in the font; 0x8F twice, the second one kept (as in 1993). 0x8F and 0x99 are the
// two halves of the sound system's logo.
constexpr std::string_view GLYPH_ORDER = "ABCDEFGHIJKLMNOPQRSTUVWXabcdefghijklmnopqrstuvwxyz0123456789!?,.:\x8f\x8f()+-*='\x8f\x99";

// A glyph: its columns in the 1993 font, and its cell in the atlas (the glyph with PADDING around it).
struct Glyph {
    int sourceStart = 0;
    int sourceWidth = 0;  // 0: no glyph
    int atlasX = 0;
    int atlasY = 0;
};

std::array<Glyph, 256> glyphs;

// --- The atlas

constexpr float SCALE_ACROSS = 4.0f;  // atlas pixels a font column
constexpr float SCALE_DOWN = 2.4f;    // atlas pixels a font row
constexpr int PADDING = 24;           // around each glyph, for the glow and the mipmaps
constexpr int CELL_HEIGHT = 77 + 2 * PADDING;
constexpr int ATLAS_WIDTH = 2048;
constexpr int GLOW_REDUCTION = 4;

int atlasHeight = 0;
GLuint sharpTexture = 0;
GLuint glowTexture = 0;

int CellWidth(const Glyph &glyph)
{
    return static_cast<int>(static_cast<float>(glyph.sourceWidth) * SCALE_ACROSS) + 2 * PADDING;
}

// Finds each glyph's columns as the 1993 loader did: the next run of columns with any coverage.
void FindGlyphs(const std::vector<uint8_t> &font)
{
    auto columnUsed = [&font](int column) {
        for (int row = 0; row < SOURCE_ROWS; row++) {
            if ((font[static_cast<size_t>(row * SOURCE_COLUMNS + column)] & 3) != 0)
                return true;
        }
        return false;
    };
    glyphs = {};
    int column = 0;
    for (char character : GLYPH_ORDER) {
        while (column < SOURCE_COLUMNS && !columnUsed(column))
            column++;
        int start = column;
        while (column < SOURCE_COLUMNS && columnUsed(column))
            column++;
        Glyph &glyph = glyphs[static_cast<unsigned char>(character)];
        glyph.sourceStart = start;
        glyph.sourceWidth = column - start;
    }
}

// Places each glyph's cell in the atlas, row after row; the atlas's height is the next power of two.
void PackGlyphs()
{
    int x = 0;
    int y = 0;
    for (Glyph &glyph : glyphs) {
        if (glyph.sourceWidth == 0)
            continue;
        if (x + CellWidth(glyph) > ATLAS_WIDTH) {
            x = 0;
            y += CELL_HEIGHT;
        }
        glyph.atlasX = x;
        glyph.atlasY = y;
        x += CellWidth(glyph);
    }
    atlasHeight = 1;
    while (atlasHeight < y + CELL_HEIGHT)
        atlasHeight *= 2;
}

float CatmullRom(float before, float first, float second, float after, float share)
{
    float squared = share * share;
    return 0.5f * (2.0f * first + (second - before) * share + (2.0f * before - 5.0f * first + 4.0f * second - after) * squared +
                   (3.0f * first - before - 3.0f * second + after) * squared * share);
}

// The glyph's coverage (0 to 1) at a fractional column and row of the font, interpolated; nothing outside the glyph.
float Coverage(const std::vector<uint8_t> &font, const Glyph &glyph, float column, float row)
{
    auto at = [&font, &glyph](int x, int y) {
        if (x < glyph.sourceStart || x >= glyph.sourceStart + glyph.sourceWidth || y < 0 || y >= SOURCE_ROWS)
            return 0.0f;
        return static_cast<float>(font[static_cast<size_t>(y * SOURCE_COLUMNS + x)] & 3) / 3.0f;
    };
    int left = static_cast<int>(std::floor(column));
    int top = static_cast<int>(std::floor(row));
    float across = column - static_cast<float>(left);
    float down = row - static_cast<float>(top);
    std::array<float, 4> rows{};
    for (int line = 0; line < 4; line++) {
        int y = top - 1 + line;
        rows[static_cast<size_t>(line)] = CatmullRom(at(left - 1, y), at(left, y), at(left + 1, y), at(left + 2, y), across);
    }
    return CatmullRom(rows[0], rows[1], rows[2], rows[3], down);
}

float SmoothStep(float edge0, float edge1, float value)
{
    float share = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

std::vector<uint8_t> DrawAtlas(const std::vector<uint8_t> &font)
{
    std::vector<uint8_t> atlas(static_cast<size_t>(ATLAS_WIDTH * atlasHeight), 0);
    for (const Glyph &glyph : glyphs) {
        if (glyph.sourceWidth == 0)
            continue;
        for (int y = 0; y < CELL_HEIGHT; y++) {
            float row = (static_cast<float>(y - PADDING) + 0.5f) / SCALE_DOWN - 0.5f;
            for (int x = 0; x < CellWidth(glyph); x++) {
                float column = static_cast<float>(glyph.sourceStart) + (static_cast<float>(x - PADDING) + 0.5f) / SCALE_ACROSS - 0.5f;
                float alpha = SmoothStep(0.2f, 0.6f, Coverage(font, glyph, column, row));
                atlas[static_cast<size_t>((glyph.atlasY + y) * ATLAS_WIDTH + glyph.atlasX + x)] = static_cast<uint8_t>(alpha * 255.0f + 0.5f);
            }
        }
    }
    return atlas;
}

// One pass of a box blur, radius 2, along rows (step 1) or columns (step width).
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
            size_t index = alongRows ? static_cast<size_t>(line * width + position) : static_cast<size_t>(position * width + line);
            values[index] = sum / 5.0f;
        }
    }
}

// The glow: the atlas a quarter the size, blurred twice each way (about a Gaussian 6 atlas pixels wide, reaching 16, within
// a cell's padding), brightened.
std::vector<uint8_t> DrawGlow(const std::vector<uint8_t> &atlas)
{
    int width = ATLAS_WIDTH / GLOW_REDUCTION;
    int height = atlasHeight / GLOW_REDUCTION;
    std::vector<float> values(static_cast<size_t>(width * height), 0.0f);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            float sum = 0.0f;
            for (int down = 0; down < GLOW_REDUCTION; down++) {
                for (int across = 0; across < GLOW_REDUCTION; across++)
                    sum += atlas[static_cast<size_t>((y * GLOW_REDUCTION + down) * ATLAS_WIDTH + x * GLOW_REDUCTION + across)];
            }
            values[static_cast<size_t>(y * width + x)] = sum / (GLOW_REDUCTION * GLOW_REDUCTION * 255.0f);
        }
    }
    for (int pass = 0; pass < 2; pass++) {
        BoxBlur(values, width, height, true);
        BoxBlur(values, width, height, false);
    }
    std::vector<uint8_t> glow(values.size());
    for (size_t index = 0; index < values.size(); index++)
        glow[index] = static_cast<uint8_t>(std::min(1.0f, values[index] * 2.0f) * 255.0f + 0.5f);
    return glow;
}

GLuint MakeAlphaTexture(const std::vector<uint8_t> &alpha, int width, int height)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, width, height, 0, GL_ALPHA, GL_UNSIGNED_BYTE, alpha.data());
    return texture;
}

// --- Drawing

// Each glyph's cell as a quad, from the pen's start at left: the sharp letters or their glow (the same cells).
void DrawCells(float left, float top, std::string_view text, const TitleStyle &style)
{
    float scale = style.rowHeight / SCALE_DOWN;
    float column = SCALE_ACROSS * scale;
    glBegin(GL_QUADS);
    for (unsigned char character : text) {
        const Glyph &glyph = glyphs[character];
        if (glyph.sourceWidth == 0) {
            left += character == ' ' ? (SPACE_WIDTH + style.tracking) * column : 0.0f;
            continue;
        }
        float cellLeft = left - PADDING * scale;
        float cellTop = top - PADDING * scale;
        float cellRight = cellLeft + static_cast<float>(CellWidth(glyph)) * scale;
        float cellBottom = cellTop + CELL_HEIGHT * scale;
        float u0 = static_cast<float>(glyph.atlasX) / ATLAS_WIDTH;
        float u1 = static_cast<float>(glyph.atlasX + CellWidth(glyph)) / ATLAS_WIDTH;
        float v0 = static_cast<float>(glyph.atlasY) / static_cast<float>(atlasHeight);
        float v1 = static_cast<float>(glyph.atlasY + CELL_HEIGHT) / static_cast<float>(atlasHeight);
        glTexCoord2f(u0, v0);
        glVertex2f(cellLeft, cellTop);
        glTexCoord2f(u0, v1);
        glVertex2f(cellLeft, cellBottom);
        glTexCoord2f(u1, v1);
        glVertex2f(cellRight, cellBottom);
        glTexCoord2f(u1, v0);
        glVertex2f(cellRight, cellTop);
        left += (static_cast<float>(glyph.sourceWidth) + style.tracking) * column;
    }
    glEnd();
}

}  // namespace

bool LoadTitleFont()
{
    const std::vector<uint8_t> &font = demo::LoadDataFile("ALKU_FONT.BIN");
    if (font.size() < static_cast<size_t>(SOURCE_COLUMNS * SOURCE_ROWS))
        return false;
    FindGlyphs(font);
    PackGlyphs();
    std::vector<uint8_t> atlas = DrawAtlas(font);
    std::vector<uint8_t> glow = DrawGlow(atlas);
    sharpTexture = MakeAlphaTexture(atlas, ATLAS_WIDTH, atlasHeight);
    glowTexture = MakeAlphaTexture(glow, ATLAS_WIDTH / GLOW_REDUCTION, atlasHeight / GLOW_REDUCTION);
    return true;
}

void FreeTitleFont()
{
    glDeleteTextures(1, &sharpTexture);
    glDeleteTextures(1, &glowTexture);
    sharpTexture = 0;
    glowTexture = 0;
}

float MeasureTitleText(std::string_view text, const TitleStyle &style)
{
    float column = SCALE_ACROSS * style.rowHeight / SCALE_DOWN;
    float width = 0.0f;
    for (unsigned char character : text) {
        const Glyph &glyph = glyphs[character];
        if (glyph.sourceWidth != 0)
            width += (static_cast<float>(glyph.sourceWidth) + style.tracking) * column;
        else if (character == ' ')
            width += (SPACE_WIDTH + style.tracking) * column;
    }
    return width;
}

void DrawTitleText(float centreX, float top, std::string_view text, const TitleStyle &style)
{
    if (sharpTexture == 0 || style.alpha <= 0.0f)
        return;
    float left = centreX - MeasureTitleText(text, style) / 2.0f;
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    if (style.glow > 0.0f) {
        glBindTexture(GL_TEXTURE_2D, glowTexture);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glColor4f(style.red * 0.6f, style.green * 0.8f, style.blue, style.alpha * style.glow);
        DrawCells(left, top, text, style);
    }
    glBindTexture(GL_TEXTURE_2D, sharpTexture);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(style.red, style.green, style.blue, style.alpha);
    DrawCells(left, top, text, style);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace render
