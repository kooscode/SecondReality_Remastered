// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The VGA font as a texture (text.hpp): 256 glyphs of 8 x 16 pixels, one bit a pixel (FONT8X16.BIN, 16 bytes a
// glyph), laid out 16 by 16 in a 128 x 256 alpha texture.

#include "render/text.hpp"

#include <GL/gl.h>
#include <vector>

#include "demo/data_files.hpp"

namespace render {

namespace {

constexpr int GLYPH_WIDTH = 8;
constexpr int GLYPH_HEIGHT = 16;
constexpr int TEXTURE_WIDTH = 16 * GLYPH_WIDTH;
constexpr int TEXTURE_HEIGHT = 16 * GLYPH_HEIGHT;

GLuint fontTexture = 0;

}  // namespace

bool LoadFont()
{
    const std::vector<uint8_t> &font = demo::LoadDataFile("FONT8X16.BIN");
    if (font.size() < 256 * GLYPH_HEIGHT)
        return false;
    std::vector<uint8_t> alpha(TEXTURE_WIDTH * TEXTURE_HEIGHT, 0);
    for (int glyph = 0; glyph < 256; glyph++) {
        int left = (glyph % 16) * GLYPH_WIDTH;
        int top = (glyph / 16) * GLYPH_HEIGHT;
        for (int row = 0; row < GLYPH_HEIGHT; row++) {
            uint8_t bits = font[static_cast<size_t>(glyph * GLYPH_HEIGHT + row)];
            for (int column = 0; column < GLYPH_WIDTH; column++) {
                if ((bits & (0x80 >> column)) != 0)
                    alpha[static_cast<size_t>((top + row) * TEXTURE_WIDTH + left + column)] = 255;
            }
        }
    }
    glGenTextures(1, &fontTexture);
    glBindTexture(GL_TEXTURE_2D, fontTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, TEXTURE_WIDTH, TEXTURE_HEIGHT, 0, GL_ALPHA, GL_UNSIGNED_BYTE, alpha.data());
    return true;
}

float MeasureText(std::string_view text, float scale)
{
    return static_cast<float>(text.size()) * GLYPH_WIDTH * scale;
}

void BeginScreenSpace()
{
    glViewport(0, 0, 1280, 720);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1280.0, 720.0, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

void DrawText(float x, float y, float scale, std::string_view text, float red, float green, float blue, float alpha)
{
    if (fontTexture == 0)
        return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, fontTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(red, green, blue, alpha);
    float width = GLYPH_WIDTH * scale;
    float height = GLYPH_HEIGHT * scale;
    glBegin(GL_QUADS);
    for (unsigned char character : text) {
        float left = static_cast<float>((character % 16) * GLYPH_WIDTH) / TEXTURE_WIDTH;
        float top = static_cast<float>((character / 16) * GLYPH_HEIGHT) / TEXTURE_HEIGHT;
        float right = left + static_cast<float>(GLYPH_WIDTH) / TEXTURE_WIDTH;
        float bottom = top + static_cast<float>(GLYPH_HEIGHT) / TEXTURE_HEIGHT;
        glTexCoord2f(left, top);
        glVertex2f(x, y);
        glTexCoord2f(left, bottom);
        glVertex2f(x, y + height);
        glTexCoord2f(right, bottom);
        glVertex2f(x + width, y + height);
        glTexCoord2f(right, top);
        glVertex2f(x + width, y);
        x += width;
    }
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace render
