// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Pictures (picture.hpp). The build has already resized each into a file with power-of-two sides (NN.jpg, or NN.png
// with alpha), compressed that with its mipmaps into DXT blocks (NN.dxt, tools/compress_texture.cpp) and listed both in
// D:\data\art\pictures.txt with the picture's own size and source (tools/prepare_pictures.py). Here the blocks are handed
// to OpenGL as they are (XODK's docs/opengl.md, "S3TC"): a 2048 x 1024 picture takes 1.4 MB with its mipmaps instead of
// 11 MB, and loads in a moment, where decoding the JPEG and compressing it on the console took almost two seconds. A
// picture without its DXT file is decoded and compressed the slow way.

#include "render/picture.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <xodk.hpp>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "render/compressed_texture.hpp"

namespace render {

namespace {

namespace image = xodk::graphics::image;

// --- The list of pictures

// A picture as pictures.txt lists it: "NN file width height source compressed", one a line.
struct Listing {
    std::string file;
    std::string compressed;  // empty when the build made no DXT file
    int width = 0;
    int height = 0;
    bool redrawn = false;
};

bool FindListing(int number, Listing *listing)
{
    const std::vector<uint8_t> &text = demo::LoadDataFile("art\\pictures.txt");
    std::string_view rest(reinterpret_cast<const char *>(text.data()), text.size());
    while (!rest.empty()) {
        size_t end = rest.find('\n');
        std::string line(rest.substr(0, end));
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        int listed = 0;
        char file[32] = {};
        char source[16] = {};
        char compressed[32] = {};
        int fields = std::sscanf(line.c_str(), "%d %31s %d %d %15s %31s", &listed, file, &listing->width, &listing->height, source, compressed);
        if (fields < 5 || listed != number)
            continue;
        listing->file = file;
        listing->compressed = compressed;
        listing->redrawn = std::string_view(source) == "redrawn";
        return true;
    }
    return false;
}

bool IsPowerOfTwo(uint32_t side)
{
    return side != 0 && (side & (side - 1)) == 0;
}

// --- Reading a picture's texels

// NN.dxt (tools/compress_texture.cpp): "DXTM", width, height, format (1 or 5), levels, as 32-bit little-endian numbers,
// then each level's blocks from the largest down.
constexpr size_t COMPRESSED_HEADER_BYTES = 20;

uint32_t ReadNumber(const uint8_t *bytes)
{
    return static_cast<uint32_t>(bytes[0]) | static_cast<uint32_t>(bytes[1]) << 8 | static_cast<uint32_t>(bytes[2]) << 16 |
           static_cast<uint32_t>(bytes[3]) << 24;
}

// The DXT file's blocks; no levels when the file is not whole.
CompressedTexels ParseCompressed(const std::vector<uint8_t> &file)
{
    CompressedTexels texels;
    if (file.size() < COMPRESSED_HEADER_BYTES || std::string_view(reinterpret_cast<const char *>(file.data()), 4) != "DXTM")
        return texels;
    int width = static_cast<int>(ReadNumber(&file[4]));
    int height = static_cast<int>(ReadNumber(&file[8]));
    bool transparent = ReadNumber(&file[12]) == 5;
    uint32_t levels = ReadNumber(&file[16]);
    size_t blockBytes = transparent ? 16 : 8;
    size_t offset = COMPRESSED_HEADER_BYTES;
    int levelWidth = width;
    int levelHeight = height;
    for (uint32_t level = 0; level < levels; level++) {
        size_t bytes = static_cast<size_t>(levelWidth / 4) * static_cast<size_t>(levelHeight / 4) * blockBytes;
        if (bytes == 0 || offset + bytes > file.size())
            return CompressedTexels{};
        texels.levels.emplace_back(file.begin() + static_cast<std::ptrdiff_t>(offset), file.begin() + static_cast<std::ptrdiff_t>(offset + bytes));
        offset += bytes;
        levelWidth /= 2;
        levelHeight /= 2;
    }
    texels.width = width;
    texels.height = height;
    texels.transparent = transparent;
    return texels;
}

// The decoded pixels (0xAARRGGBB) as the RGBA bytes OpenGL takes.
std::vector<uint8_t> ToRGBA(const image::Image &decoded)
{
    std::vector<uint8_t> bytes(decoded.pixels.size() * 4);
    for (size_t index = 0; index < decoded.pixels.size(); index++) {
        uint32_t pixel = decoded.pixels[index];
        bytes[index * 4 + 0] = static_cast<uint8_t>(pixel >> 16);
        bytes[index * 4 + 1] = static_cast<uint8_t>(pixel >> 8);
        bytes[index * 4 + 2] = static_cast<uint8_t>(pixel);
        bytes[index * 4 + 3] = static_cast<uint8_t>(pixel >> 24);
    }
    return bytes;
}

bool HasTransparency(const image::Image &decoded)
{
    for (uint32_t pixel : decoded.pixels) {
        if ((pixel >> 24) != 0xFF)
            return true;
    }
    return false;
}

// A picture read, ready to be made a texture: its listing and its blocks.
struct PictureTexels {
    bool listed = false;
    Listing listing;
    CompressedTexels texels;
};

// Reads the picture's DXT file, or decodes and compresses its picture when it has none. Any thread.
PictureTexels ReadPictureTexels(int number)
{
    PictureTexels read;
    read.listed = FindListing(number, &read.listing);
    if (!read.listed) {
        xodk::debug::output::Print("picture %02d: not in art\\pictures.txt\n", number);
        return read;
    }
    if (!read.listing.compressed.empty())
        read.texels = ParseCompressed(demo::ReadDataFile("art\\" + read.listing.compressed));
    if (!read.texels.levels.empty())
        return read;
    image::Image decoded;
    if (!ReadPicturePixels(number, &decoded))
        return read;
    bool transparent = HasTransparency(decoded);
    auto width = static_cast<int>(decoded.width);
    auto height = static_cast<int>(decoded.height);
    std::vector<uint8_t> rgba = ToRGBA(decoded);
    decoded.pixels = std::vector<uint32_t>();
    read.texels = CompressMipmapped(std::move(rgba), width, height, transparent);
    return read;
}

// --- The pictures

// The pictures loaded, by number, and the preparation step that makes each one's texture while it is being prepared
// (0 when it is not).
std::array<Picture, 100> pictures;
std::array<demo::preparation::Ticket, 100> preparing{};

size_t Slot(int number)
{
    return static_cast<size_t>(std::clamp(number, 0, 99));
}

// The picture read as its texture. Main thread.
void MakePicture(int number, const PictureTexels &read)
{
    Picture &picture = pictures[Slot(number)];
    if (!read.listed)
        return;
    picture.width = read.listing.width;
    picture.height = read.listing.height;
    picture.redrawn = read.listing.redrawn;
    picture.transparent = read.texels.transparent;
    picture.texture = UploadCompressed(read.texels);
    xodk::debug::output::Print("picture %02d: %s, %d x %d, %u KB free\n", number, picture.redrawn ? "redrawn" : "1993", picture.width, picture.height,
                               static_cast<unsigned>(xodk::runtime::memory::GetAvailableMemoryBytes() / 1024));
}

}  // namespace

bool ReadPicturePixels(int number, image::Image *pixels)
{
    Listing listing;
    if (!FindListing(number, &listing)) {
        xodk::debug::output::Print("picture %02d: not in art\\pictures.txt\n", number);
        return false;
    }
    std::string path = "D:\\data\\art\\" + listing.file;
    image::LoadResult result = image::Load(path.c_str(), pixels);
    if (result != image::LoadResult::SUCCESS || !IsPowerOfTwo(pixels->width) || !IsPowerOfTwo(pixels->height)) {
        xodk::debug::output::Print("picture %02d: %s: %s\n", number, path.c_str(),
                                   result != image::LoadResult::SUCCESS ? image::DescribeLoadResult(result) : "sides not powers of two");
        return false;
    }
    return true;
}

GLuint CreateMipmappedTexture(std::vector<uint8_t> rgba, int width, int height, bool transparent)
{
    return UploadCompressed(CompressMipmapped(std::move(rgba), width, height, transparent));
}

void PreparePicture(int number)
{
    size_t slot = Slot(number);
    if (pictures[slot].texture != 0 || preparing[slot] != 0)
        return;
    auto read = std::make_shared<PictureTexels>();
    demo::preparation::RunInBackground([number, read] {
        *read = ReadPictureTexels(number);
    });
    preparing[slot] = demo::preparation::RunBetweenFrames([number, read] {
        MakePicture(number, *read);
        preparing[Slot(number)] = 0;
    });
}

const Picture &LoadPicture(int number)
{
    size_t slot = Slot(number);
    if (preparing[slot] != 0)
        demo::preparation::Finish(preparing[slot]);
    if (pictures[slot].texture == 0)
        MakePicture(number, ReadPictureTexels(number));
    return pictures[slot];
}

void ReleasePicture(int number)
{
    size_t slot = Slot(number);
    if (preparing[slot] != 0)
        demo::preparation::Finish(preparing[slot]);
    glDeleteTextures(1, &pictures[slot].texture);
    pictures[slot] = Picture{};
}

}  // namespace render
