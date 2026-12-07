// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Compressed textures (compressed_texture.hpp). stb_dxt (third_party/stb, public domain) compresses each 4 x 4 block,
// as XODK's OpenGL does when given RGBA for a DXT texture; doing it here lets it run on a worker thread.

#include "render/compressed_texture.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <utility>
#include <xodk.hpp>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "stb/stb_dxt.h"
#pragma clang diagnostic pop

namespace render {

namespace {

size_t BlocksAcross(int side)
{
    return static_cast<size_t>(std::max(1, (side + 3) / 4));
}

// A level's blocks; a level smaller than a block has its texels repeated to fill one.
std::vector<uint8_t> CompressLevel(const std::vector<uint8_t> &level, int width, int height, bool transparent)
{
    size_t blockBytes = transparent ? 16 : 8;
    std::vector<uint8_t> blocks(BlocksAcross(width) * BlocksAcross(height) * blockBytes);
    std::array<uint8_t, 64> block{};
    uint8_t *destination = blocks.data();
    for (int blockY = 0; blockY < height; blockY += 4) {
        for (int blockX = 0; blockX < width; blockX += 4) {
            for (int row = 0; row < 4; row++) {
                for (int column = 0; column < 4; column++) {
                    auto x = static_cast<size_t>(std::min(blockX + column, width - 1));
                    auto y = static_cast<size_t>(std::min(blockY + row, height - 1));
                    const uint8_t *source = &level[(y * static_cast<size_t>(width) + x) * 4];
                    std::copy(source, source + 4, block.begin() + (row * 4 + column) * 4);
                }
            }
            stb_compress_dxt_block(destination, block.data(), transparent ? 1 : 0, STB_DXT_NORMAL);
            destination += blockBytes;
        }
    }
    return blocks;
}

}  // namespace

std::vector<uint8_t> HalveLevel(const std::vector<uint8_t> &level, int width, int height)
{
    int halfWidth = width / 2;
    int halfHeight = height / 2;
    std::vector<uint8_t> half(static_cast<size_t>(halfWidth) * static_cast<size_t>(halfHeight) * 4);
    for (int y = 0; y < halfHeight; y++) {
        const uint8_t *upper = &level[static_cast<size_t>(2 * y) * static_cast<size_t>(width) * 4];
        const uint8_t *lower = upper + static_cast<size_t>(width) * 4;
        uint8_t *destination = &half[static_cast<size_t>(y) * static_cast<size_t>(halfWidth) * 4];
        for (int x = 0; x < halfWidth * 4; x++) {
            int left = (x / 4) * 8 + x % 4;
            destination[x] = static_cast<uint8_t>((upper[left] + upper[left + 4] + lower[left] + lower[left + 4] + 2) / 4);
        }
    }
    return half;
}

CompressedTexels CompressMipmapped(std::vector<uint8_t> rgba, int width, int height, bool transparent, bool mipmapped)
{
    CompressedTexels texels;
    if (width < 4 || height < 4 || rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4)
        return texels;
    texels.width = width;
    texels.height = height;
    texels.transparent = transparent;
    for (;;) {
        texels.levels.push_back(CompressLevel(rgba, width, height, transparent));
        if (!mipmapped || width <= 4 || height <= 4)
            break;
        rgba = HalveLevel(rgba, width, height);
        width /= 2;
        height /= 2;
    }
    return texels;
}

CompressedTexels CompressLevels(const std::vector<std::vector<uint8_t>> &levels, int width, int height, bool transparent)
{
    CompressedTexels texels;
    texels.width = width;
    texels.height = height;
    texels.transparent = transparent;
    for (const std::vector<uint8_t> &level : levels) {
        texels.levels.push_back(CompressLevel(level, std::max(width, 1), std::max(height, 1), transparent));
        width /= 2;
        height /= 2;
    }
    return texels;
}

GLuint UploadCompressed(const CompressedTexels &texels)
{
    if (texels.levels.empty())
        return 0;
    GLenum format = texels.transparent ? GL_COMPRESSED_RGBA_S3TC_DXT5_EXT : GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
    while (glGetError() != GL_NO_ERROR) {
        // Earlier errors are not this upload's.
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, texels.levels.size() > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    int width = texels.width;
    int height = texels.height;
    for (size_t level = 0; level < texels.levels.size(); level++) {
        const std::vector<uint8_t> &blocks = texels.levels[level];
        glCompressedTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), format, std::max(width, 1), std::max(height, 1), 0,
                               static_cast<GLsizei>(blocks.size()), blocks.data());
        width /= 2;
        height /= 2;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(texels.levels.size()) - 1);
    if (glGetError() == GL_OUT_OF_MEMORY)
        xodk::debug::output::Print("texture: no memory for a %d x %d texture\n", texels.width, texels.height);
    return texture;
}

}  // namespace render
