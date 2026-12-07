// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The 1993 opening's title font (title_font.cpp): ALKU's proportional serif font, made smooth at any size, with a soft
// glow around its letters. ALKU's titles and credits are written in it.

#pragma once

#include <string_view>

namespace render {

// Makes the font's textures from ALKU_FONT.BIN; false when the file is missing. FreeTitleFont frees them.
[[nodiscard]] bool LoadTitleFont();
void FreeTitleFont();

// How a line of title text is drawn. The 1993 font is 32 rows tall (its letters about 15), each row rowHeight pixels;
// its columns are 5/3 as wide as its rows are tall, as on the 1993 screen.
struct TitleStyle {
    float rowHeight = 2.25f;
    float tracking = 2.0f;  // the gap between letters, in font columns (2 in 1993)
    float red = 1.0f;
    float green = 1.0f;
    float blue = 1.0f;
    float alpha = 1.0f;
    float glow = 0.5f;  // the glow's strength, 0 for none; it takes the colour, a little bluer
};

// The width of text in screen pixels.
[[nodiscard]] float MeasureTitleText(std::string_view text, const TitleStyle &style);

// Draws text centred on centreX, its 32-row cell's top at top, in BeginScreenSpace's pixels (render/text.hpp).
void DrawTitleText(float centreX, float top, std::string_view text, const TitleStyle &style);

}  // namespace render
