// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Compresses a picture for the console at build time (tools/prepare_pictures.py runs it): RGBA pixels with power-of-two
// sides, read from standard input, with every mipmap level down to 4 x 4 (each level's 2 x 2 blocks averaged), each
// level compressed to DXT1 (opaque) or DXT5 (with alpha) by stb_dxt in its high-quality mode. The demo hands the blocks
// to OpenGL as they are (src/render/picture.cpp), so a picture loads without decoding or compressing on the console.
//
//     compress_texture OUTPUT WIDTH HEIGHT ALPHA < pixels.rgba
//
// The file (all numbers 32-bit little-endian): "DXTM", the width, the height, the format (1 for DXT1, 5 for DXT5), the
// number of levels, then each level's blocks from the largest down, rows of 4 x 4 blocks of 8 (DXT1) or 16 (DXT5) bytes.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define STB_DXT_IMPLEMENTATION
#include "../third_party/stb/stb_dxt.h"

namespace {

// The next smaller mipmap level: each 2 x 2 block averaged, rounded as the console's own mipmaps were.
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

// One level's DXT blocks, row by row.
std::vector<uint8_t> CompressLevel(const std::vector<uint8_t> &level, int width, int height, bool alpha)
{
    size_t blockBytes = alpha ? 16 : 8;
    std::vector<uint8_t> blocks(static_cast<size_t>(width / 4) * static_cast<size_t>(height / 4) * blockBytes);
    std::array<uint8_t, 64> block{};
    uint8_t *destination = blocks.data();
    for (int blockY = 0; blockY < height; blockY += 4) {
        for (int blockX = 0; blockX < width; blockX += 4) {
            for (int row = 0; row < 4; row++) {
                const uint8_t *source = &level[(static_cast<size_t>(blockY + row) * static_cast<size_t>(width) + static_cast<size_t>(blockX)) * 4];
                std::copy(source, source + 16, block.begin() + row * 16);
            }
            stb_compress_dxt_block(destination, block.data(), alpha ? 1 : 0, STB_DXT_HIGHQUAL);
            destination += blockBytes;
        }
    }
    return blocks;
}

void WriteNumber(std::FILE *file, uint32_t number)
{
    std::array<uint8_t, 4> bytes = {static_cast<uint8_t>(number), static_cast<uint8_t>(number >> 8), static_cast<uint8_t>(number >> 16),
                                    static_cast<uint8_t>(number >> 24)};
    std::fwrite(bytes.data(), 1, bytes.size(), file);
}

bool IsPowerOfTwo(int side)
{
    return side >= 4 && (side & (side - 1)) == 0;
}

}  // namespace

int main(int argumentCount, char **arguments)
{
    if (argumentCount != 5) {
        std::fprintf(stderr, "usage: compress_texture OUTPUT WIDTH HEIGHT ALPHA < pixels.rgba\n");
        return 2;
    }
    int width = std::atoi(arguments[2]);
    int height = std::atoi(arguments[3]);
    bool alpha = std::atoi(arguments[4]) != 0;
    if (!IsPowerOfTwo(width) || !IsPowerOfTwo(height)) {
        std::fprintf(stderr, "compress_texture: the sides must be powers of two, at least 4\n");
        return 1;
    }
    std::vector<uint8_t> level(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    if (std::fread(level.data(), 1, level.size(), stdin) != level.size()) {
        std::fprintf(stderr, "compress_texture: fewer pixels than %d x %d\n", width, height);
        return 1;
    }
    std::vector<std::vector<uint8_t>> levels;
    for (;;) {
        levels.push_back(CompressLevel(level, width, height, alpha));
        if (width <= 4 || height <= 4)
            break;
        level = HalveLevel(level, width, height);
        width /= 2;
        height /= 2;
    }
    std::string output = arguments[1];
    std::FILE *file = std::fopen(output.c_str(), "wb");
    if (file == nullptr) {
        std::fprintf(stderr, "compress_texture: cannot write %s\n", output.c_str());
        return 1;
    }
    std::fwrite("DXTM", 1, 4, file);
    WriteNumber(file, static_cast<uint32_t>(std::atoi(arguments[2])));
    WriteNumber(file, static_cast<uint32_t>(std::atoi(arguments[3])));
    WriteNumber(file, alpha ? 5 : 1);
    WriteNumber(file, static_cast<uint32_t>(levels.size()));
    for (const std::vector<uint8_t> &blocks : levels)
        std::fwrite(blocks.data(), 1, blocks.size(), file);
    bool written = std::fclose(file) == 0;
    return written ? 0 : 1;
}
