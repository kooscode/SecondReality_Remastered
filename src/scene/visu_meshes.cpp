// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Buffer objects of lit triangles (visu_meshes.hpp). The NV2A reads float positions and normals and four bytes of colour
// from a buffer where they are, without copying them each draw.

#include "scene/visu_meshes.hpp"

#include <GL/glext.h>
#include <cstddef>

namespace scene {

MeshBuffer UploadMesh(std::span<const LitVertex> vertices)
{
    MeshBuffer mesh;
    if (vertices.empty())
        return mesh;
    glGenBuffers(1, &mesh.buffer);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.buffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size_bytes()), vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    mesh.count = static_cast<GLsizei>(vertices.size());
    return mesh;
}

void DeleteMesh(MeshBuffer &mesh)
{
    if (mesh.buffer != 0)
        glDeleteBuffers(1, &mesh.buffer);
    mesh.buffer = 0;
    mesh.count = 0;
}

void DrawMesh(const MeshBuffer &mesh)
{
    if (mesh.count == 0)
        return;
    glBindBuffer(GL_ARRAY_BUFFER, mesh.buffer);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(LitVertex), reinterpret_cast<const void *>(offsetof(LitVertex, position)));
    glNormalPointer(GL_FLOAT, sizeof(LitVertex), reinterpret_cast<const void *>(offsetof(LitVertex, normal)));
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(LitVertex), reinterpret_cast<const void *>(offsetof(LitVertex, colour)));
    glDrawArrays(GL_TRIANGLES, 0, mesh.count);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void LoadScreenProjection(float horizontalTangent, float nearDistance, float farDistance)
{
    double right = nearDistance * horizontalTangent;
    double top = right * 720.0 / 1280.0;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-right, right, -top, top, nearDistance, farDistance);
    glMatrixMode(GL_MODELVIEW);
}

}  // namespace scene
