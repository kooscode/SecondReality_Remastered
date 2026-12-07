// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The night round U2A's and PAM's ships as their plating mirrors it (night_reflections.cpp): a cube map of a dark sky
// with a few stars, the red-violet glow at the horizon, and the moonlit land below, matching ALKU's painted backdrop.

#pragma once

#include <GL/gl.h>

namespace scene {

// Makes the cube map, in the world's axes (z up); delete it with glDeleteTextures.
[[nodiscard]] GLuint MakeNightReflections();

}  // namespace scene
