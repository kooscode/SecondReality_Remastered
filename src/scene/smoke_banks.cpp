// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Smoke banks (smoke_banks.hpp).

#include "scene/smoke_banks.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "render/frame_statistics.hpp"
#include "render/noise.hpp"

namespace scene {

using xodk::math::Vector3;

namespace {

constexpr int SMOKE_SIZE = 128;
constexpr int SMOKE_PUFFS_A_SIDE = 3;

float SmoothStep(float edge0, float edge1, float value)
{
    float share = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

struct SmokeVertex {
    float position[3];
    float texture[2];
    float colour[4];
};

std::vector<SmokeVertex> smokeVertices;

}  // namespace

// A soft cloud: value noise, its thin parts cut away, fading to nothing toward its round edge; white, alpha its
// density; mipmapped.
GLuint MakeSmokeTexture()
{
    std::vector<uint8_t> texels(SMOKE_SIZE * SMOKE_SIZE * 2);
    for (int y = 0; y < SMOKE_SIZE; y++) {
        for (int x = 0; x < SMOKE_SIZE; x++) {
            float cloud = render::TiledNoise(x, y, SMOKE_SIZE, 79);
            float dx = (static_cast<float>(x) + 0.5f) / (SMOKE_SIZE / 2) - 1.0f;
            float dy = (static_cast<float>(y) + 0.5f) / (SMOKE_SIZE / 2) - 1.0f;
            float edge = 1.0f - SmoothStep(0.35f, 1.0f, std::sqrt(dx * dx + dy * dy));
            float density = SmoothStep(0.3f, 0.75f, cloud) * edge;
            auto texel = static_cast<size_t>(y * SMOKE_SIZE + x) * 2;
            texels[texel] = 255;
            texels[texel + 1] = static_cast<uint8_t>(std::clamp(density, 0.0f, 1.0f) * 255.0f);
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, SMOKE_SIZE, SMOKE_SIZE, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

void DrawSmokeBanks(GLuint texture, const SmokeLayout &layout, float floorY, float rolledIn, float density, float seconds, Vector3 leftColour,
                    Vector3 rightColour)
{
    if (density <= 0.0f || texture == 0)
        return;
    smokeVertices.clear();
    for (int side = -1; side <= 1; side += 2) {
        for (int puff = 0; puff < SMOKE_PUFFS_A_SIDE; puff++) {
            auto index = static_cast<float>(puff);
            float sway = std::sin(seconds * 0.23f + index * 2.1f + static_cast<float>(side));
            // From well outside the view to its own place by the side, as the smoke rolls in.
            float x = static_cast<float>(side) * layout.scale * (3800.0f + 2400.0f * index + 600.0f * sway + 9000.0f * (1.0f - rolledIn));
            float z = layout.nearDepth + layout.depthStep * index;
            // Each swells and settles slowly, so the banks billow.
            float swell = 1.0f + 0.18f * std::sin(seconds * 0.37f + index * 1.3f + static_cast<float>(side) * 0.8f);
            float width = layout.scale * (7000.0f + 2500.0f * index) * swell;
            float height = layout.scale * (3600.0f + 900.0f * index) * (2.0f - swell);
            float puffDensity = density * (0.55f - 0.1f * index);
            Vector3 lit = side < 0 ? leftColour : rightColour;
            // Each puff shows its own turning piece of the cloud, so it seems to roll and curl.
            float turn = seconds * (0.05f + 0.02f * index) * static_cast<float>(side) + index * 1.7f;
            float cosTurn = 0.42f * std::cos(turn);
            float sinTurn = 0.42f * std::sin(turn);
            float centreU = 0.5f + 0.04f * std::sin(seconds * 0.11f + index);
            float centreV = 0.5f + 0.04f * std::cos(seconds * 0.13f + index);
            const float corners[4][2] = {{-0.5f, 0.0f}, {0.5f, 0.0f}, {0.5f, 1.0f}, {-0.5f, 1.0f}};
            for (const float *corner : corners) {
                float across = corner[0];
                float up = corner[1];
                // Thin at the floor, thickest a third of the way up.
                float fade = SmoothStep(0.0f, 0.35f, up);
                Vector3 colour = puffDensity * fade * lit;
                SmokeVertex vertex{};
                vertex.position[0] = x + across * width;
                vertex.position[1] = floorY - up * height;
                vertex.position[2] = z;
                vertex.texture[0] = centreU + across * 2.0f * cosTurn - (up - 0.5f) * 2.0f * sinTurn;
                vertex.texture[1] = centreV + across * 2.0f * sinTurn + (up - 0.5f) * 2.0f * cosTurn;
                vertex.colour[0] = colour.x;
                vertex.colour[1] = colour.y;
                vertex.colour[2] = colour.z;
                vertex.colour[3] = 1.0f;
                smokeVertices.push_back(vertex);
            }
        }
    }
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    // The colour times the texture's density, added: smoke glowing in its light.
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(SmokeVertex), smokeVertices.data()->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(SmokeVertex), smokeVertices.data()->texture);
    glColorPointer(4, GL_FLOAT, sizeof(SmokeVertex), smokeVertices.data()->colour);
    glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(smokeVertices.size()));
    render::CountDraw(static_cast<int>(smokeVertices.size() / 2));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
}

void BeginSmallSmoke(const render::RenderTarget &target)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void AddSmallSmoke(const render::RenderTarget &target, int screenWidth, int screenHeight)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, screenWidth, screenHeight);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    // The target's rows run from the bottom of the view up, as the screen's do in this projection.
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    render::DrawTexturedQuad(0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace scene
