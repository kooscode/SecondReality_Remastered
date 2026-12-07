// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The demo's pictures (picture.cpp), by their number in assets/art (README.md, "Pictures"): the redrawn picture when
// there is one, else the 1993 one, as a DXT-compressed, mipmapped texture.

#pragma once

#include <GL/gl.h>
#include <cstdint>
#include <vector>
#include <xodk.hpp>

namespace render {

// A picture as a GL_TEXTURE_2D whose sides are powers of two: texture coordinates 0 to 1 cover the whole picture,
// whatever its size, so it is drawn at its own shape, width / height.
struct Picture {
    GLuint texture = 0;  // 0 when neither picture could be read
    int width = 0;       // the picture's own pixels, before it was resized into the texture
    int height = 0;
    bool redrawn = false;      // from assets/art, not the 1993 picture
    bool transparent = false;  // the picture's alpha is not all opaque: a PNG's alpha marks a foreground
};

// The picture numbered number (1 to 99), loaded the first time and kept until ReleasePicture; its texture is 0 when it
// could not be read (the debug output says why). Loading reads its DXT file (1.4 MB for 2048 x 1024): a part prepares
// its pictures with PreparePicture, and finds them loaded in its Start.
[[nodiscard]] const Picture &LoadPicture(int number);

// Queues the picture's loading as preparation steps (demo/preparation.hpp): its file read on the worker, its texture
// made between two frames. LoadPicture then finds it loaded, or finishes the steps.
void PreparePicture(int number);

// Frees the picture's texture; the next LoadPicture reads it again.
void ReleasePicture(int number);

// For a part that makes its own texture out of a picture: the picture's file decoded as the build prepared it (power-of-
// two sides, so not at its own shape: LoadPicture's width and height give that); false when it cannot be read.
[[nodiscard]] bool ReadPicturePixels(int number, xodk::graphics::image::Image *pixels);

// RGBA pixels with power-of-two sides as a texture made the way pictures are: mipmapped, DXT-compressed (DXT5 when
// transparent, else DXT1), filtered trilinearly, clamped to its edges; left bound. render::CompressMipmapped and
// UploadCompressed (compressed_texture.hpp) do it in two halves, the first on any thread.
[[nodiscard]] GLuint CreateMipmappedTexture(std::vector<uint8_t> rgba, int width, int height, bool transparent);

}  // namespace render
