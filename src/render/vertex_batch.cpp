// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The vertex batch (vertex_batch.hpp): a fixed array of vertices, 20 bytes each, drawn from client arrays.

#include "render/vertex_batch.hpp"

#include <algorithm>
#include <array>

namespace render {

namespace {

struct BatchVertex {
    float position[2];
    float texture[2];
    uint8_t colour[4];
};

// The most vertices a batch holds: the troll's snow, the most drawn at once, needs about 2 500.
constexpr size_t MOST_VERTICES = 4096;

std::array<BatchVertex, MOST_VERTICES> vertices;
size_t count = 0;
std::array<uint8_t, 4> colour = {255, 255, 255, 255};

uint8_t ToByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

}  // namespace

void SetBatchColour(float red, float green, float blue, float alpha)
{
    colour = {ToByte(red), ToByte(green), ToByte(blue), ToByte(alpha)};
}

void AddBatchVertex(float x, float y, float u, float v)
{
    if (count == vertices.size())
        return;
    vertices[count++] = BatchVertex{{x, y}, {u, v}, {colour[0], colour[1], colour[2], colour[3]}};
}

void DrawBatch(GLenum mode, int textureUnits)
{
    if (count == 0)
        return;
    for (int unit = textureUnits - 1; unit >= 0; unit--) {
        glClientActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, sizeof(BatchVertex), vertices.data()->texture);
    }
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(BatchVertex), vertices.data()->position);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(BatchVertex), vertices.data()->colour);
    glDrawArrays(mode, 0, static_cast<GLsizei>(count));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    for (int unit = textureUnits - 1; unit >= 0; unit--) {
        glClientActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    count = 0;
}

}  // namespace render
