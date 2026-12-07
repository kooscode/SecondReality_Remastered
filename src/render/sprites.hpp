// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Point sprites (sprites.cpp): the soft round dot the particle parts draw with, and the point state that draws it.

#pragma once

#include <GL/gl.h>

namespace render {

// A white dot of size x size texels whose alpha falls smoothly from its centre to its edge; delete it with
// glDeleteTextures.
[[nodiscard]] GLuint MakeSoftDotTexture(int size);

// Draws GL_POINTS as dots textured with dot on unit 0, shrinking with eye distance: a point of size pixels at
// fullSizeDistance, larger nearer, never above the NV2A's 63 pixels. Additive blending, no depth writes.
void BeginDots(GLuint dot, float fullSizeDistance);
void EndDots();

}  // namespace render
