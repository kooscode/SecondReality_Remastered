// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The 1993 fonts redrawn smooth (vintage_font.hpp). The glyphs are found in the strip as the 1993 parts found them
// (CREDITS/MAIN.C and ENDSCRL/MAIN.C, the port's cred.cpp and endscrl.cpp): from the left, skip empty columns, then the
// glyph runs to the next empty one. Each is enlarged with Catmull-Rom (bicubic) filtering, which rounds the pixel
// steps into curves, and its edge is then narrowed back to about a texel with a smooth step, so it is sharp and
// anti-aliased at once. The glyphs are packed in rows into a power-of-two alpha texture with generated mipmaps.

#include "render/vintage_font.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace render {

namespace {

constexpr int ATLAS_WIDTH = 1024;
constexpr int PADDING = 4;  // texels around each glyph, so filtering and mipmaps never reach the next one

// A glyph found in the strip: its first column and width.
struct StripGlyph {
    int start = 0;
    int width = 0;
};

bool ColumnIsEmpty(const VintageStrip &strip, int column)
{
    for (int row = 0; row < strip.height; row++) {
        if (strip.texels[static_cast<size_t>(row * strip.width + column)] != 0)
            return false;
    }
    return true;
}

std::array<StripGlyph, 256> FindGlyphs(const VintageStrip &strip)
{
    std::array<StripGlyph, 256> found{};
    int column = 0;
    for (char character : strip.order) {
        while (column < strip.width && ColumnIsEmpty(strip, column))
            column++;
        int start = column;
        while (column < strip.width && !ColumnIsEmpty(strip, column))
            column++;
        found[static_cast<unsigned char>(character)] = StripGlyph{start, column - start};
    }
    return found;
}

// The coverage of the strip's texel at column, row (0 outside the glyph's columns first to last).
float Coverage(const VintageStrip &strip, int column, int row, int first, int last)
{
    if (column < first || column > last || row < 0 || row >= strip.height)
        return 0.0f;
    float level = strip.texels[static_cast<size_t>(row * strip.width + column)];
    return std::min(level / static_cast<float>(strip.fullLevel), 1.0f);
}

// The Catmull-Rom weights of the four texels around a sample share of the way from the second to the third.
void CubicWeights(float share, float *weights)
{
    float square = share * share;
    float cube = square * share;
    weights[0] = 0.5f * (-cube + 2.0f * square - share);
    weights[1] = 0.5f * (3.0f * cube - 5.0f * square + 2.0f);
    weights[2] = 0.5f * (-3.0f * cube + 4.0f * square + share);
    weights[3] = 0.5f * (cube - square);
}

// The glyph's coverage at (x, y) in strip texels (texel centres at whole numbers plus a half), filtered bicubically.
float SampleBicubic(const VintageStrip &strip, const StripGlyph &glyph, float x, float y)
{
    float sourceX = x - 0.5f;
    float sourceY = y - 0.5f;
    float floorX = std::floor(sourceX);
    float floorY = std::floor(sourceY);
    float weightsX[4];
    float weightsY[4];
    CubicWeights(sourceX - floorX, weightsX);
    CubicWeights(sourceY - floorY, weightsY);
    int baseX = static_cast<int>(floorX) - 1;
    int baseY = static_cast<int>(floorY) - 1;
    float sum = 0.0f;
    for (int row = 0; row < 4; row++) {
        float across = 0.0f;
        for (int column = 0; column < 4; column++)
            across += weightsX[column] * Coverage(strip, baseX + column, baseY + row, glyph.start, glyph.start + glyph.width - 1);
        sum += weightsY[row] * across;
    }
    return sum;
}

// Narrows a filtered edge back to about one texel of the enlarged glyph.
float Sharpen(float coverage)
{
    float share = std::clamp((coverage - 0.3f) / 0.4f, 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

int NextPowerOfTwo(int value)
{
    int power = 1;
    while (power < value)
        power *= 2;
    return power;
}

}  // namespace

bool BuildVintageFont(VintageFont &font, const VintageStrip &strip, int upscale)
{
    if (strip.texels == nullptr || strip.width <= 0 || strip.height <= 0)
        return false;
    std::array<StripGlyph, 256> found = FindGlyphs(strip);
    int cellHeight = strip.height * upscale + 2 * PADDING;
    // Where each glyph goes: along rows of the atlas, a new row when one is full.
    std::array<int, 256> cellX{};
    std::array<int, 256> cellY{};
    int penX = 0;
    int penY = 0;
    for (int character = 0; character < 256; character++) {
        int cellWidth = found[static_cast<size_t>(character)].width * upscale + 2 * PADDING;
        if (found[static_cast<size_t>(character)].width == 0)
            continue;
        if (penX + cellWidth > ATLAS_WIDTH) {
            penX = 0;
            penY += cellHeight;
        }
        cellX[static_cast<size_t>(character)] = penX;
        cellY[static_cast<size_t>(character)] = penY;
        penX += cellWidth;
    }
    int atlasHeight = NextPowerOfTwo(penY + cellHeight);
    std::vector<uint8_t> alpha(static_cast<size_t>(ATLAS_WIDTH * atlasHeight), 0);
    float step = 1.0f / static_cast<float>(upscale);
    for (int character = 0; character < 256; character++) {
        const StripGlyph &glyph = found[static_cast<size_t>(character)];
        VintageGlyph &placed = font.glyphs[static_cast<size_t>(character)];
        placed = VintageGlyph{};
        if (glyph.width == 0)
            continue;
        int left = cellX[static_cast<size_t>(character)] + PADDING;
        int top = cellY[static_cast<size_t>(character)] + PADDING;
        for (int y = -PADDING; y < strip.height * upscale + PADDING; y++) {
            for (int x = -PADDING; x < glyph.width * upscale + PADDING; x++) {
                float sourceX = static_cast<float>(glyph.start) + (static_cast<float>(x) + 0.5f) * step;
                float sourceY = (static_cast<float>(y) + 0.5f) * step;
                float coverage = Sharpen(SampleBicubic(strip, glyph, sourceX, sourceY));
                alpha[static_cast<size_t>((top + y) * ATLAS_WIDTH + left + x)] = static_cast<uint8_t>(coverage * 255.0f + 0.5f);
            }
        }
        placed.left = static_cast<float>(left - PADDING) / ATLAS_WIDTH;
        placed.right = static_cast<float>(left + glyph.width * upscale + PADDING) / ATLAS_WIDTH;
        placed.top = static_cast<float>(top - PADDING) / static_cast<float>(atlasHeight);
        placed.bottom = static_cast<float>(top + strip.height * upscale + PADDING) / static_cast<float>(atlasHeight);
        placed.width = static_cast<float>(glyph.width);
    }
    font.glyphs[' '] = VintageGlyph{0.0f, 0.0f, 0.0f, 0.0f, static_cast<float>(strip.spaceWidth)};
    font.height = static_cast<float>(strip.height);
    font.spacing = static_cast<float>(strip.spacing);
    font.margin = static_cast<float>(PADDING) * step;
    glGenTextures(1, &font.texture);
    glBindTexture(GL_TEXTURE_2D, font.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA8, ATLAS_WIDTH, atlasHeight, 0, GL_ALPHA, GL_UNSIGNED_BYTE, alpha.data());
    return true;
}

void DeleteVintageFont(VintageFont &font)
{
    glDeleteTextures(1, &font.texture);
    font.texture = 0;
}

float MeasureVintageText(const VintageFont &font, std::string_view text, float scale)
{
    float width = 0.0f;
    for (unsigned char character : text)
        width += font.glyphs[character].width + font.spacing;
    return width * scale;
}

void DrawVintageText(const VintageFont &font, float x, float y, float scale, std::string_view text, float red, float green, float blue,
                     float alpha)
{
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, font.texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(red, green, blue, alpha);
    float margin = font.margin * scale;
    float top = y - margin;
    float bottom = y + font.height * scale + margin;
    glBegin(GL_QUADS);
    for (unsigned char character : text) {
        const VintageGlyph &glyph = font.glyphs[character];
        float width = glyph.width * scale;
        if (glyph.right > glyph.left) {
            glTexCoord2f(glyph.left, glyph.top);
            glVertex2f(x - margin, top);
            glTexCoord2f(glyph.left, glyph.bottom);
            glVertex2f(x - margin, bottom);
            glTexCoord2f(glyph.right, glyph.bottom);
            glVertex2f(x + width + margin, bottom);
            glTexCoord2f(glyph.right, glyph.top);
            glVertex2f(x + width + margin, top);
        }
        x += width + font.spacing * scale;
    }
    glEnd();
}

}  // namespace render
