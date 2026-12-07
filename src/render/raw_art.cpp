// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The new artwork's raw texels into textures (raw_art.hpp).

#include "render/raw_art.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>
#include <xodk.hpp>

namespace render {

std::vector<uint8_t> ReadRawArt(std::string_view name, size_t size)
{
    std::string path = "D:\\data\\" + std::string(name);
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        xodk::debug::output::Print("art: %s is missing\n", path.c_str());
        return {};
    }
    // A piece at a time: one read of megabytes holds the disk, and the frame waiting on it, for a fifth of a second.
    constexpr size_t PIECE = 128 * 1024;
    std::vector<uint8_t> texels(size);
    size_t read = 0;
    while (read < texels.size()) {
        size_t piece = std::fread(texels.data() + read, 1, std::min(PIECE, texels.size() - read), file);
        if (piece == 0)
            break;
        read += piece;
    }
    std::fclose(file);
    if (read != texels.size()) {
        xodk::debug::output::Print("art: %s is short\n", path.c_str());
        return {};
    }
    return texels;
}

GLuint MakeRawArtTexture(const std::vector<uint8_t> &texels, int width, int height, int channels, GLenum internalFormat, bool mipmapped)
{
    if (texels.size() != static_cast<size_t>(width * height * channels))
        return 0;
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmapped ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, mipmapped ? GL_TRUE : GL_FALSE);
    GLenum format = channels == 4 ? GL_RGBA : GL_RGB;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), width, height, 0, format, GL_UNSIGNED_BYTE, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return texture;
}

std::vector<uint8_t> ReadArtFile(std::string_view name)
{
    std::string path = "D:\\data\\" + std::string(name);
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        xodk::debug::output::Print("art: %s is missing\n", path.c_str());
        return {};
    }
    std::fseek(file, 0, SEEK_END);
    long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    std::vector<uint8_t> bytes(static_cast<size_t>(std::max(size, 0L)));
    size_t read = std::fread(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
    if (read != bytes.size())
        bytes.clear();
    return bytes;
}

namespace {

bool IsCompressedFormat(GLenum internalFormat)
{
    return internalFormat == GL_COMPRESSED_RGB_S3TC_DXT1_EXT || internalFormat == GL_COMPRESSED_RGBA_S3TC_DXT1_EXT ||
           internalFormat == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
}

}  // namespace

RawArtTexels PrepareRawArt(std::string_view name, int width, int height, int channels, GLenum internalFormat, bool mipmapped)
{
    return PrepareRawArt(ReadRawArt(name, static_cast<size_t>(width * height * channels)), width, height, channels, internalFormat, mipmapped);
}

RawArtTexels PrepareRawArt(std::vector<uint8_t> texels, int width, int height, int channels, GLenum internalFormat, bool mipmapped)
{
    RawArtTexels art;
    art.width = width;
    art.height = height;
    art.channels = channels;
    art.internalFormat = internalFormat;
    art.mipmapped = mipmapped;
    art.texels = std::move(texels);
    if (art.texels.empty() || !IsCompressedFormat(internalFormat))
        return art;
    std::vector<uint8_t> rgba;
    if (channels == 4) {
        rgba = std::move(art.texels);
    } else {
        rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        for (size_t texel = 0; texel < rgba.size() / 4; texel++) {
            rgba[texel * 4 + 0] = art.texels[texel * 3 + 0];
            rgba[texel * 4 + 1] = art.texels[texel * 3 + 1];
            rgba[texel * 4 + 2] = art.texels[texel * 3 + 2];
            rgba[texel * 4 + 3] = 255;
        }
    }
    art.texels = std::vector<uint8_t>();
    art.compressed = CompressMipmapped(std::move(rgba), width, height, internalFormat == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, mipmapped);
    return art;
}

GLuint MakeRawArtTexture(const RawArtTexels &art)
{
    if (!art.compressed.levels.empty())
        return UploadCompressed(art.compressed);
    if (art.texels.empty())
        return 0;
    return MakeRawArtTexture(art.texels, art.width, art.height, art.channels, art.internalFormat, art.mipmapped);
}

GLuint LoadRawArt(std::string_view name, int width, int height, int channels, GLenum internalFormat)
{
    return MakeRawArtTexture(PrepareRawArt(name, width, height, channels, internalFormat));
}

}  // namespace render
