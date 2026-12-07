// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// A geometric, chamfered capital font made in code (tech_font.cpp), for high-tech titles: each letter is a few straight
// strokes on a 10-unit-tall grid, drawn into an atlas with a bright thin line along each stroke's edge. Only the
// capitals its titles use are there (A B D E H I K L M O R S T W X Y, and the space).

#pragma once

#include <GL/gl.h>
#include <string_view>
#include <vector>

namespace render {

// Makes the font's two textures: the letters (luminance: their edge line; alpha: their coverage) and their glow
// (alpha, blurred). FreeTechFont frees them.
void MakeTechFont();
void FreeTechFont();

// The letters' texture, or their glow's; 0 before MakeTechFont.
[[nodiscard]] GLuint GetTechFontTexture(bool glow);

// The letters' height (capitals only) for a grid unit of unit screen pixels.
[[nodiscard]] float TechCapHeight(float unit);

// The width of text in screen pixels, with unit screen pixels a grid unit.
[[nodiscard]] float MeasureTechText(std::string_view text, float unit);

// Sends text's letters as quads, centred on centreX, their tops at top, with texture coordinates for unit 0 into either
// texture; binds, enables and blends nothing.
void SendTechTextQuads(float centreX, float top, std::string_view text, float unit);

// A point of the letters: where it is on the screen, and how far along the text (0 at its left, 1 at its right).
struct TechTextPoint {
    float x;
    float y;
    float along;
};

// The points of a grid step screen pixels wide that fall inside text's strokes, as SendTechTextQuads places them.
[[nodiscard]] std::vector<TechTextPoint> FindTechTextPoints(float centreX, float top, std::string_view text, float unit, float step);

}  // namespace render
