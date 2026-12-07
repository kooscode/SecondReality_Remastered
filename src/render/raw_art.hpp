// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The closing parts' new artwork (raw_art.cpp), as tools/closing_art.py leaves it in the data folder: raw texels of a
// known size, read straight into a texture and not kept in memory.

#pragma once

#include <GL/gl.h>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "render/compressed_texture.hpp"

namespace render {

// A texture of the data file name: width x height texels of channels bytes (3: RGB, 4: RGBA), rows from the top, stored
// as internalFormat, filtered linearly with mipmaps, clamped. 0 when the file is missing or short (the debug output
// says so).
[[nodiscard]] GLuint LoadRawArt(std::string_view name, int width, int height, int channels, GLenum internalFormat);

// The two halves of LoadRawArt, for a part that reads its art on a thread of its own and makes the textures later:
// the size bytes of the data file name (empty when it is missing or short, the debug output says so), and a texture of
// texels as LoadRawArt makes it, with mipmaps only when mipmapped (linear filtering either way).
[[nodiscard]] std::vector<uint8_t> ReadRawArt(std::string_view name, size_t size);
[[nodiscard]] GLuint MakeRawArtTexture(const std::vector<uint8_t> &texels, int width, int height, int channels, GLenum internalFormat, bool mipmapped);

// Raw art read and, for a DXT internal format, compressed (with its mipmaps when mipmapped), ready to be made a texture:
// any thread, for a part's preparation (demo/preparation.hpp). MakeRawArtTexture of it is quick then.
struct RawArtTexels {
    std::vector<uint8_t> texels;  // as read, when not compressed; empty when the file is missing or short
    CompressedTexels compressed;  // for a DXT format
    int width = 0;
    int height = 0;
    int channels = 0;
    GLenum internalFormat = 0;
    bool mipmapped = true;
};

[[nodiscard]] RawArtTexels PrepareRawArt(std::string_view name, int width, int height, int channels, GLenum internalFormat, bool mipmapped = true);

// The same of texels already read (ReadRawArt's), for a caller that looks at them first.
[[nodiscard]] RawArtTexels PrepareRawArt(std::vector<uint8_t> texels, int width, int height, int channels, GLenum internalFormat, bool mipmapped = true);
[[nodiscard]] GLuint MakeRawArtTexture(const RawArtTexels &art);

// The bytes of the data file name, read whole and not kept; empty when it is missing (the debug output says so).
[[nodiscard]] std::vector<uint8_t> ReadArtFile(std::string_view name);

}  // namespace render
