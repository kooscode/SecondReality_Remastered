// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The 1993 parts' own proportional fonts, redrawn smooth (vintage_font.cpp): the credits' and the end scroller's. Each
// 1993 font is one strip of glyphs side by side, columns of zeros between them, in the order a string names; here every
// glyph is enlarged with a smooth filter and its edges sharpened again, into one alpha texture with mipmaps, so the text
// stays crisp at 1280 x 720 and soft-edged when it is drawn smaller or in perspective.

#pragma once

#include <GL/gl.h>
#include <array>
#include <cstdint>
#include <string_view>

namespace render {

// Where a glyph lies in the texture with the margin around it, in texture units, and its width in the 1993 font's pixels
// (no texels: a space).
struct VintageGlyph {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
    float width = 0.0f;
};

struct VintageFont {
    GLuint texture = 0;
    float height = 0.0f;   // the glyphs' height in the 1993 font's pixels
    float spacing = 0.0f;  // the gap after each glyph, in the same pixels
    float margin = 0.0f;   // the texels around each glyph in the texture, in the same pixels
    std::array<VintageGlyph, 256> glyphs;
};

// The strip to read: width x height bytes, row after row; a texel's coverage is its value over fullLevel (values above
// count as full). order names the glyphs left to right (a later character naming a glyph again wins); the space is
// spaceWidth pixels wide, and spacing pixels follow each glyph, as the 1993 parts set them.
struct VintageStrip {
    const uint8_t *texels;
    int width;
    int height;
    int fullLevel;
    std::string_view order;
    int spaceWidth;
    int spacing;
};

// Makes the font, each glyph upscale times as large (2 or 4); false when the strip is empty.
[[nodiscard]] bool BuildVintageFont(VintageFont &font, const VintageStrip &strip, int upscale);
void DeleteVintageFont(VintageFont &font);

// The width of text at scale (screen units a 1993 pixel), spacing included.
[[nodiscard]] float MeasureVintageText(const VintageFont &font, std::string_view text, float scale);

// Draws text with its top left at x, y in the current modelview's units, y downwards, each 1993 pixel scale units, in
// the colour given; binds the font's texture on unit 0 and blends it over what is there (the caller's blend function).
void DrawVintageText(const VintageFont &font, float x, float y, float scale, std::string_view text, float red, float green, float blue,
                     float alpha);

}  // namespace render
