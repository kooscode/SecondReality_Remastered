// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Wet stone floors (wet_floor.hpp).

#include "scene/wet_floor.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "render/frame_statistics.hpp"
#include "render/noise.hpp"

namespace scene {

using xodk::math::Vector3;

namespace {

// How steep the stone's heights make its normals, and how far (in the reflection's 0 to 1) its slopes push the reflection.
constexpr float RELIEF = 24.0f;
constexpr float REFLECTION_RIPPLE = 0.018f;

float SmoothStep(float edge0, float edge1, float value)
{
    float share = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

uint8_t ToByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

int8_t ToSignedByte(float value)
{
    return static_cast<int8_t>(std::clamp(value, -1.0f, 1.0f) * 127.0f);
}

// A mipmapped texture of RGBA levels, each given as it is.
GLuint UploadLevels(int size, const std::vector<std::vector<uint8_t>> &levels)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    int side = size;
    for (size_t level = 0; level < levels.size(); level++) {
        glTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), GL_RGBA8, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, levels[level].data());
        side /= 2;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// A mipmapped DSDT texture of the offsets' levels, each given as it is.
GLuint UploadOffsetLevels(int size, const std::vector<std::vector<int8_t>> &levels)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    int side = size;
    for (size_t level = 0; level < levels.size(); level++) {
        glTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), GL_DSDT8_NV, side, side, 0, GL_DSDT_NV, GL_BYTE, levels[level].data());
        side /= 2;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// x to the power 10 and 24, as multiplications (powf costs far more on the console's processor).
float PowerOf10(float x)
{
    float square = x * x;
    float fourth = square * square;
    return fourth * fourth * square;
}

float PowerOf24(float x)
{
    float square = x * x;
    float fourth = square * square;
    float eighth = fourth * fourth;
    return eighth * eighth * eighth;
}

// A whole number from 0 to 1023 for a cell of the stone, for scattering its pits.
uint32_t StoneHash(int column, int row, uint32_t seed)
{
    uint32_t value = static_cast<uint32_t>(column) * 374761393u + static_cast<uint32_t>(row) * 668265263u + seed * 2246822519u;
    value = (value ^ (value >> 13)) * 1274126177u;
    return (value ^ (value >> 16)) & 1023u;
}

// The texture shader for the floor: the stone's colour, its normals, its slopes, and the reflection read where the
// slopes push it (an offset read of stage 2's DSDT texels), as XODK's neon_alley sample reads its puddles.
void BeginTextures(const WetStone &stone, GLuint reflection)
{
    glEnable(GL_TEXTURE_SHADER_NV);
    const GLenum operations[4] = {GL_TEXTURE_2D, GL_TEXTURE_2D, GL_TEXTURE_2D, GL_OFFSET_TEXTURE_2D_NV};
    const GLuint textures[4] = {stone.colour, stone.normals, stone.offsets, reflection};
    for (int unit = 0; unit < 4; unit++) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, textures[unit]);
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, operations[unit]);
    }
    glTexEnvi(GL_TEXTURE_SHADER_NV, GL_PREVIOUS_TEXTURE_INPUT_NV, GL_TEXTURE2_ARB);
    const GLfloat offsetMatrix[4] = {REFLECTION_RIPPLE, 0.0f, 0.0f, REFLECTION_RIPPLE};
    glTexEnvfv(GL_TEXTURE_SHADER_NV, GL_OFFSET_TEXTURE_MATRIX_NV, offsetMatrix);
    glActiveTexture(GL_TEXTURE0);
}

void EndTextures()
{
    for (int unit = 3; unit >= 0; unit--) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, GL_NONE);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glDisable(GL_TEXTURE_SHADER_NV);
}

// The floor's lighting in one pass through seven general combiners, per pixel:
//   lit = stone x (N.L + ambient) x light x 2, N from the normal map, L a fixed direction from above;
//   colour = lit x (1 - mirror) + reflection x mirror + (N.H)^32 x the lamp's shine, mirror = Fresnel x the stone's gloss;
// and the final combiner mixes in the fog by its factor.
void BeginCombiners(const WetFloorLight &light)
{
    constexpr GLenum RGB = GL_RGB;
    constexpr GLenum ALPHA = GL_ALPHA;
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 7);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);

    // 0: N.H into spare 1 and N.L into spare 0; the mirror's share into spare 0's alpha.
    static const GLfloat DIFFUSE_DIRECTION[4] = {0.5f - 0.5f * 0.3f, 0.5f + 0.5f * 0.35f, 0.5f + 0.5f * 0.89f, 1.0f};
    glCombinerStageParameterfvNV(GL_COMBINER0_NV, GL_CONSTANT_COLOR0_NV, DIFFUSE_DIRECTION);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_EXPAND_NORMAL_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_B_NV, GL_SECONDARY_COLOR_NV, GL_EXPAND_NORMAL_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_EXPAND_NORMAL_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_EXPAND_NORMAL_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, RGB, GL_SPARE1_NV, GL_SPARE0_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_TRUE, GL_TRUE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER0_NV, ALPHA, GL_VARIABLE_A_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER0_NV, ALPHA, GL_VARIABLE_B_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 1: marble x N.L + marble x ambient; (N.H)^2.
    static const GLfloat AMBIENT[4] = {0.18f, 0.18f, 0.18f, 1.0f};
    glCombinerStageParameterfvNV(GL_COMBINER1_NV, GL_CONSTANT_COLOR0_NV, AMBIENT);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_B_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_C_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, RGB, GL_VARIABLE_D_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER1_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_BLUE);
    glCombinerInputNV(GL_COMBINER1_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_BLUE);
    glCombinerOutputNV(GL_COMBINER1_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 2: x the spotlight (halved in the vertices), twice; (N.H)^4.
    glCombinerInputNV(GL_COMBINER2_NV, RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER2_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER2_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER2_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 3: the reflection x the mirror's share into spare 1; (N.H)^8.
    glCombinerInputNV(GL_COMBINER3_NV, RGB, GL_VARIABLE_A_NV, GL_TEXTURE3_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER3_NV, RGB, GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER3_NV, RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER3_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER3_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER3_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 4: lit x (1 - the mirror's share) + the reflection; (N.H)^16.
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_C_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER4_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER4_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER4_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER4_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 5: (N.H)^32, sharp as on wet stone.
    glCombinerOutputNV(GL_COMBINER5_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER5_NV, ALPHA, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER5_NV, ALPHA, GL_VARIABLE_B_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER5_NV, ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // 6: + the highlights x the lamp's shine.
    const GLfloat shine[4] = {light.shine.x, light.shine.y, light.shine.z, 1.0f};
    glCombinerStageParameterfvNV(GL_COMBINER6_NV, GL_CONSTANT_COLOR0_NV, shine);
    glCombinerInputNV(GL_COMBINER6_NV, RGB, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER6_NV, RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER6_NV, RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER6_NV, RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER6_NV, RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER6_NV, ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);

    // Final: fog x colour + (1 - fog) x the haze's colour.
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_FOG, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_FOG, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

}  // namespace

// The stone: squares clouded, veined (each square's veins at its own angle), grained, pitted and unevenly worn, set in
// dark grout with bevelled edges, and wet: darker and glossier all over, with puddles where water stands flat and
// mirrors sharply. Its height (for the normals and offsets) is the bevel, the veins a little sunk, the grain, the pits
// and the wear's roughness, flattened under the puddles; alpha is how much the stone mirrors.
WetStoneTexels MakeWetStoneTexels(const StoneColours &colours, int size)
{
    const int square = size / 2;
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 4));
    std::vector<float> heights(static_cast<size_t>(size * size));
    constexpr float VEIN_ANGLES[4] = {0.5f, 2.1f, 1.2f, 2.7f};
    constexpr int PIT_CELL = 7;
    std::array<float, 4> veinCosines{};
    std::array<float, 4> veinSines{};
    for (size_t index = 0; index < veinCosines.size(); index++) {
        veinCosines[index] = std::cos(VEIN_ANGLES[index]);
        veinSines[index] = std::sin(VEIN_ANGLES[index]);
    }
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int squareX = x / square;
            int squareY = y / square;
            bool lightSquare = (squareX + squareY) % 2 == 0;
            float clouds = render::TiledNoise(x, y, size, 11);
            float turbulence = render::TiledNoise(x * 2 % size, y * 2 % size, size, 23);
            float grain = render::TiledNoise(x * 8 % size, y * 8 % size, size, 37);
            float wear = SmoothStep(0.45f, 0.75f, render::TiledNoise(x, y, size, 41));
            float puddle = SmoothStep(0.6f, 0.68f, render::TiledNoise(x, y, size, 53));
            size_t square4 = static_cast<size_t>(squareY * 2 + squareX);
            float along = (static_cast<float>(x) * veinCosines[square4] + static_cast<float>(y) * veinSines[square4]) / square;
            float vein = PowerOf10(1.0f - std::fabs(std::sin(along * 7.0f + turbulence * 9.0f + clouds * 4.0f)));
            float fineVein = PowerOf24(1.0f - std::fabs(std::sin(along * 19.0f + turbulence * 14.0f)));
            // A pit in some cells of a small grid, round, at a random place in its cell.
            int pitColumn = x / PIT_CELL;
            int pitRow = y / PIT_CELL;
            float pit = 0.0f;
            if (StoneHash(pitColumn, pitRow, 1u) < 110u) {
                float pitX = static_cast<float>(pitColumn * PIT_CELL) + 1.5f + static_cast<float>(StoneHash(pitColumn, pitRow, 2u) % 4u);
                float pitY = static_cast<float>(pitRow * PIT_CELL) + 1.5f + static_cast<float>(StoneHash(pitColumn, pitRow, 3u) % 4u);
                float distance = std::hypot(static_cast<float>(x) - pitX, static_cast<float>(y) - pitY);
                pit = 1.0f - SmoothStep(0.6f, 1.8f, distance);
            }
            Vector3 stone = lightSquare ? colours.lightStone : colours.darkStone;
            Vector3 veinColour = lightSquare ? colours.lightVein : colours.darkVein;
            Vector3 colour = stone * (0.84f + 0.26f * clouds) * (0.92f + 0.16f * grain);
            float veining = std::min(vein * 0.85f + fineVein * 0.5f, 1.0f);
            colour = colour + veining * (veinColour - colour);
            // Worn stone is duller and paler; pits are dark; wet stone is darker, more under standing water.
            colour = colour + wear * 0.12f * (Vector3{0.5f, 0.45f, 0.55f} - colour);
            colour = colour * (1.0f - 0.6f * pit) * (0.9f - 0.12f * puddle);
            int inX = x % square;
            int inY = y % square;
            int toEdge = std::min(std::min(inX, square - 1 - inX), std::min(inY, square - 1 - inY));
            float bevel = SmoothStep(2.0f, 9.0f, static_cast<float>(toEdge));
            colour = colours.grout + bevel * (colour - colours.grout);
            float gloss = (lightSquare ? colours.lightGloss : colours.darkGloss) - 0.15f * veining - 0.35f * wear;
            gloss = gloss + puddle * (1.0f - gloss);
            gloss = 0.3f + bevel * (gloss - 0.3f);
            float height = 0.25f + 0.75f * bevel - 0.02f * veining + 0.012f * turbulence + (0.008f + 0.02f * wear) * grain - 0.06f * pit;
            // Standing water fills the stone to a flat level.
            float water = 0.25f + 0.75f * bevel + 0.01f;
            height = height + puddle * (std::max(height, water) - height);
            heights[static_cast<size_t>(y * size + x)] = height;
            uint8_t *texel = &texels[static_cast<size_t>((y * size + x) * 4)];
            texel[0] = ToByte(colour.x);
            texel[1] = ToByte(colour.y);
            texel[2] = ToByte(colour.z);
            texel[3] = ToByte(gloss);
        }
    }
    std::vector<uint8_t> normals(static_cast<size_t>(size * size * 4));
    std::vector<int8_t> offsets(static_cast<size_t>(size * size * 2));
    auto heightAt = [&heights, size](int x, int y) {
        return heights[static_cast<size_t>(((y + size) % size) * size + (x + size) % size)];
    };
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float slopeX = (heightAt(x + 1, y) - heightAt(x - 1, y)) * 0.5f * RELIEF;
            float slopeY = (heightAt(x, y + 1) - heightAt(x, y - 1)) * 0.5f * RELIEF;
            Vector3 normal = xodk::math::Normalize(Vector3{-slopeX, -slopeY, 1.0f});
            auto texel = static_cast<size_t>(y * size + x);
            normals[texel * 4 + 0] = ToByte(0.5f + 0.5f * normal.x);
            normals[texel * 4 + 1] = ToByte(0.5f + 0.5f * normal.y);
            normals[texel * 4 + 2] = ToByte(0.5f + 0.5f * normal.z);
            normals[texel * 4 + 3] = 255;
            offsets[texel * 2 + 0] = ToSignedByte(normal.x);
            offsets[texel * 2 + 1] = ToSignedByte(normal.y);
        }
    }
    WetStoneTexels made;
    made.size = size;
    made.colour = render::CompressMipmapped(std::move(texels), size, size, true);
    made.normalLevels.push_back(std::move(normals));
    for (int side = size; side > 1; side /= 2)
        made.normalLevels.push_back(render::HalveLevel(made.normalLevels.back(), side, side));
    made.offsetLevels.push_back(std::move(offsets));
    for (int side = size; side > 1; side /= 2) {
        const std::vector<int8_t> &above = made.offsetLevels.back();
        int half = side / 2;
        std::vector<int8_t> level(static_cast<size_t>(half * half * 2));
        for (int y = 0; y < half; y++) {
            for (int x = 0; x < half; x++) {
                for (int channel = 0; channel < 2; channel++) {
                    auto at = [&above, side, channel](int column, int row) {
                        return static_cast<int>(above[static_cast<size_t>((row * side + column) * 2 + channel)]);
                    };
                    int sum = at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1);
                    level[static_cast<size_t>((y * half + x) * 2 + channel)] = static_cast<int8_t>(sum / 4);
                }
            }
        }
        made.offsetLevels.push_back(std::move(level));
    }
    return made;
}

WetStone UploadWetStone(const WetStoneTexels &texels)
{
    WetStone stone;
    stone.colour = render::UploadCompressed(texels.colour);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    stone.normals = UploadLevels(texels.size, texels.normalLevels);
    stone.offsets = UploadOffsetLevels(texels.size, texels.offsetLevels);
    return stone;
}

WetStone MakeWetStone(const StoneColours &colours, int size)
{
    return UploadWetStone(MakeWetStoneTexels(colours, size));
}

void DeleteWetStone(WetStone &stone)
{
    glDeleteTextures(1, &stone.colour);
    glDeleteTextures(1, &stone.normals);
    glDeleteTextures(1, &stone.offsets);
    stone = WetStone{};
}

void SetHalfway(WetFloorVertex &vertex, Vector3 halfway)
{
    // The stone's frame: x along s (the world's x), y along t (the world's z), z up (the world's -y).
    vertex.halfway[0] = 0.5f + 0.5f * halfway.x;
    vertex.halfway[1] = 0.5f + 0.5f * halfway.z;
    vertex.halfway[2] = 0.5f - 0.5f * halfway.y;
}

void DrawWetFloor(const WetStone &stone, GLuint reflection, GLuint vertexBuffer, GLuint vertexCount, std::span<const uint16_t> indices,
                  const WetFloorLight &light)
{
    const GLfloat haze[4] = {light.haze.x, light.haze.y, light.haze.z, 1.0f};
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, light.hazeStart);
    glFogf(GL_FOG_END, light.hazeEnd);
    glFogfv(GL_FOG_COLOR, haze);
    BeginTextures(stone, reflection);
    BeginCombiners(light);
    glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(WetFloorVertex), reinterpret_cast<const void *>(offsetof(WetFloorVertex, position)));
    glColorPointer(4, GL_FLOAT, sizeof(WetFloorVertex), reinterpret_cast<const void *>(offsetof(WetFloorVertex, light)));
    glSecondaryColorPointer(3, GL_FLOAT, sizeof(WetFloorVertex), reinterpret_cast<const void *>(offsetof(WetFloorVertex, halfway)));
    for (int unit = 0; unit < 4; unit++) {
        glClientActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        size_t offset = unit == 3 ? offsetof(WetFloorVertex, screen) : offsetof(WetFloorVertex, stone);
        glTexCoordPointer(2, GL_FLOAT, sizeof(WetFloorVertex), reinterpret_cast<const void *>(offset));
    }
    glDrawRangeElements(GL_TRIANGLES, 0, vertexCount - 1, static_cast<GLsizei>(indices.size()), GL_UNSIGNED_SHORT, indices.data());
    render::CountDraw(static_cast<int>(indices.size() / 3));
    for (int unit = 3; unit >= 0; unit--) {
        glClientActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    EndTextures();
    glDisable(GL_FOG);
}

}  // namespace scene
