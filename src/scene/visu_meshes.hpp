// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The 1993 objects' triangles in buffer objects (visu_meshes.cpp): positions, normals and a colour per corner, which each
// part chooses from the 1993 polygon's palette ramp, drawn with the fixed-function lighting or the combiners.

#pragma once

#include <GL/gl.h>
#include <cstdint>
#include <span>

namespace scene {

struct LitVertex {
    float position[3];
    float normal[3];
    uint8_t colour[4];
};

// A buffer object of whole triangles.
struct MeshBuffer {
    GLuint buffer = 0;
    GLsizei count = 0;
};

[[nodiscard]] MeshBuffer UploadMesh(std::span<const LitVertex> vertices);
void DeleteMesh(MeshBuffer &mesh);

// Draws the triangles with their positions, normals and colours (the colour array as the material's ambient and
// diffuse colour when lighting is on with GL_COLOR_MATERIAL).
void DrawMesh(const MeshBuffer &mesh);

// Loads GL_PROJECTION with a perspective for the 1280 x 720 screen whose horizontal half angle has the tangent given
// (the 1993 parts' field of view), and leaves GL_MODELVIEW current.
void LoadScreenProjection(float horizontalTangent, float nearDistance, float farDistance);

}  // namespace scene
