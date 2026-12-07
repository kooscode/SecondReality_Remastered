// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Camera-facing glows (glow_billboards.hpp): each glow's centre is taken into eye space on the CPU and its quad laid
// out there, square to the view, then drawn with an identity model-view.

#include "scene/glow_billboards.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace scene {

namespace {

struct GlowVertex {
    float position[3];
    float coordinates[2];
    float colour[4];
};

// The quads' corners of the frame, kept between frames.
std::vector<GlowVertex> glowVertices;

// Drawing into a layer (BlendIntoLayer).
bool intoLayer = false;

GLuint UploadAlphaTexture(int size, const std::vector<uint8_t> &texels)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, size, size, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

uint32_t Scramble(uint32_t value)
{
    value = (value ^ 61u) ^ (value >> 16);
    value *= 9u;
    value ^= value >> 4;
    value *= 0x27d4eb2du;
    return value ^ (value >> 15);
}

}  // namespace

GLuint MakeGlowTexture(int size)
{
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 2));
    float half = static_cast<float>(size) / 2.0f;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (static_cast<float>(x) + 0.5f - half) / half;
            float dy = (static_cast<float>(y) + 0.5f - half) / half;
            float distance = std::sqrt(dx * dx + dy * dy);
            // A hot core and a wide soft halo, reaching nothing at the edge.
            float edge = std::clamp(1.0f - distance, 0.0f, 1.0f);
            float light = 0.65f * std::exp(-distance * distance * 28.0f) + 0.35f * edge * edge * edge;
            uint8_t *texel = &texels[static_cast<size_t>((y * size + x) * 2)];
            texel[0] = 255;
            texel[1] = static_cast<uint8_t>(std::clamp(light, 0.0f, 1.0f) * 255.0f);
        }
    }
    return UploadAlphaTexture(size, texels);
}

GLuint MakeSmokeTexture(int size)
{
    std::vector<uint8_t> texels(static_cast<size_t>(size * size * 2));
    float half = static_cast<float>(size) / 2.0f;
    // A few lumps of different sizes inside a round puff.
    constexpr int LUMPS = 9;
    float lumpX[LUMPS];
    float lumpY[LUMPS];
    float lumpSize[LUMPS];
    for (int lump = 0; lump < LUMPS; lump++) {
        lumpX[lump] = (static_cast<float>(Scramble(static_cast<uint32_t>(lump * 3 + 1)) % 1000) / 1000.0f - 0.5f) * 0.9f;
        lumpY[lump] = (static_cast<float>(Scramble(static_cast<uint32_t>(lump * 3 + 2)) % 1000) / 1000.0f - 0.5f) * 0.9f;
        lumpSize[lump] = 0.18f + static_cast<float>(Scramble(static_cast<uint32_t>(lump * 3 + 3)) % 1000) / 1000.0f * 0.25f;
    }
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (static_cast<float>(x) + 0.5f - half) / half;
            float dy = (static_cast<float>(y) + 0.5f - half) / half;
            float density = 0.0f;
            for (int lump = 0; lump < LUMPS; lump++) {
                float ox = (dx - lumpX[lump]) / lumpSize[lump];
                float oy = (dy - lumpY[lump]) / lumpSize[lump];
                density += std::exp(-(ox * ox + oy * oy) * 1.6f);
            }
            float grain = static_cast<float>(Scramble(static_cast<uint32_t>(y * size + x + 7777)) % 1000) / 1000.0f;
            float edge = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
            density = std::min(density * 0.55f, 1.0f) * edge * (0.85f + 0.15f * grain);
            uint8_t *texel = &texels[static_cast<size_t>((y * size + x) * 2)];
            texel[0] = static_cast<uint8_t>(200.0f + 55.0f * density);
            texel[1] = static_cast<uint8_t>(std::clamp(density, 0.0f, 1.0f) * 255.0f);
        }
    }
    return UploadAlphaTexture(size, texels);
}

void DrawGlows(std::span<const Glow> glows, const xodk::math::Matrix4 &view, GLuint texture, bool additive, float pull)
{
    if (glows.empty())
        return;
    glowVertices.clear();
    for (const Glow &glow : glows) {
        if (glow.alpha <= 0.0f || glow.size <= 0.0f)
            continue;
        xodk::math::Vector3 centre = xodk::math::TransformPoint(view, glow.position);
        // Toward the camera (at the eye's origin) by pull sizes, not past the near side.
        float distance = xodk::math::Length(centre);
        if (distance > 0.0f)
            centre = centre * std::max(1.0f - pull * glow.size / distance, 0.05f);
        float across = glow.size * std::cos(glow.spin);
        float up = glow.size * std::sin(glow.spin);
        const float corners[4][4] = {
            {-across + up, -up - across, 0.0f, 0.0f},
            {across + up, up - across, 1.0f, 0.0f},
            {across - up, up + across, 1.0f, 1.0f},
            {-across - up, -up + across, 0.0f, 1.0f},
        };
        for (const auto &corner : corners) {
            GlowVertex vertex{{centre.x + corner[0], centre.y + corner[1], centre.z}, {corner[2], corner[3]}, {glow.red, glow.green, glow.blue, glow.alpha}};
            glowVertices.push_back(vertex);
        }
    }
    if (glowVertices.empty())
        return;
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    BlendGlows(additive);
    glDepthMask(GL_FALSE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(GlowVertex), glowVertices.data()->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(GlowVertex), glowVertices.data()->coordinates);
    glColorPointer(4, GL_FLOAT, sizeof(GlowVertex), glowVertices.data()->colour);
    glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(glowVertices.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glPopMatrix();
}

void BlendGlows(bool additive)
{
    if (!intoLayer) {
        glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        return;
    }
    // Light added leaves what shows through as it is; what is drawn over hides its alpha's share of it.
    if (additive)
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
    else
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
}

void BlendIntoLayer(bool into)
{
    intoLayer = into;
}

}  // namespace scene
