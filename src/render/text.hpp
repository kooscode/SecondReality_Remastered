// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Text in the 8 x 16 VGA font (text.cpp), for the placeholders and the development overlays.

#pragma once

#include <string_view>

namespace render {

// Makes the font's texture from FONT8X16.BIN; false when the file is missing.
[[nodiscard]] bool LoadFont();

// Draws text with its top left at x, y in screen pixels (1280 x 720, y down), each glyph 8 x 16 times scale, in the
// colour given, blended over what is there.
void DrawText(float x, float y, float scale, std::string_view text, float red, float green, float blue, float alpha = 1.0f);

// The width text takes at scale.
[[nodiscard]] float MeasureText(std::string_view text, float scale);

// Sets the 1280 x 720 pixel projection DrawText and screen-space quads draw in.
void BeginScreenSpace();

}  // namespace render
