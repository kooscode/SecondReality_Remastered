// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Mipmapped DXT textures made in two halves (compressed_texture.cpp): the processor's work (every mipmap level made
// and compressed, by stb_dxt) on any thread, a part's preparation's worker included, and the texture itself made from
// the blocks on the main thread, which is quick: OpenGL keeps DXT blocks as they are (XODK's docs/opengl.md, "S3TC").

#pragma once

#include <GL/gl.h>
#include <cstdint>
#include <vector>

namespace render {

// A texture's DXT blocks, every level from the largest down (to 4 texels on its shorter side, as CompressMipmapped makes them).
struct CompressedTexels {
    int width = 0;  // the largest level's
    int height = 0;
    bool transparent = false;               // DXT5, with alpha; else DXT1
    std::vector<std::vector<uint8_t>> levels;  // each level's blocks, row by row
};

// The next smaller mipmap level of RGBA pixels: each 2 x 2 block averaged. Any thread.
[[nodiscard]] std::vector<uint8_t> HalveLevel(const std::vector<uint8_t> &level, int width, int height);

// RGBA pixels with power-of-two sides (at least 4) mipmapped (each level's 2 x 2 blocks averaged; only the first level
// when not mipmapped) and compressed: DXT5 when transparent, else DXT1. Any thread.
[[nodiscard]] CompressedTexels CompressMipmapped(std::vector<uint8_t> rgba, int width, int height, bool transparent, bool mipmapped = true);

// Mipmap levels made by the caller (RGBA, each half the last, width x height the first) compressed as they are. Any
// thread.
[[nodiscard]] CompressedTexels CompressLevels(const std::vector<std::vector<uint8_t>> &levels, int width, int height, bool transparent);

// The blocks as a GL_TEXTURE_2D, filtered trilinearly (linearly when it has one level) and clamped to its edges, left bound to the active unit; 0 when
// there are none. Main thread.
[[nodiscard]] GLuint UploadCompressed(const CompressedTexels &texels);

}  // namespace render
