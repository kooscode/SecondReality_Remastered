// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Chrome (reflection_cube.hpp) through ARB_texture_cube_map and the fixed function's GL_REFLECTION_MAP texture
// coordinates, as XODK's gl_envmap sample draws its chrome torus.

#include "render/reflection_cube.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <cstdint>
#include <vector>

namespace render {

namespace {

using xodk::math::Vector3;

// The direction of texel (u, v) (-1 to 1 across the face) of each cube face, in the order and orientation the GL lays
// the faces out (the ARB_texture_cube_map specification's table of major axes).
Vector3 FaceDirection(int face, float u, float v)
{
    switch (face) {
    case 0:
        return Vector3{1.0f, -v, -u};
    case 1:
        return Vector3{-1.0f, -v, u};
    case 2:
        return Vector3{u, 1.0f, v};
    case 3:
        return Vector3{u, -1.0f, -v};
    case 4:
        return Vector3{u, -v, 1.0f};
    default:
        return Vector3{-u, -v, -1.0f};
    }
}

uint8_t ToByte(float channel)
{
    return static_cast<uint8_t>(std::clamp(channel, 0.0f, 1.0f) * 255.0f + 0.5f);
}

}  // namespace

std::vector<uint8_t> MakeReflectionCubeTexels(int size, const std::function<Vector3(Vector3)> &colourOf)
{
    auto faceBytes = static_cast<size_t>(size * size * 4);
    std::vector<uint8_t> texels(faceBytes * 6);
    for (int face = 0; face < 6; face++) {
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
                float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
                Vector3 colour = colourOf(xodk::math::Normalize(FaceDirection(face, u, v)));
                uint8_t *texel = &texels[static_cast<size_t>(face) * faceBytes + static_cast<size_t>((y * size + x) * 4)];
                texel[0] = ToByte(colour.x);
                texel[1] = ToByte(colour.y);
                texel[2] = ToByte(colour.z);
                texel[3] = 255;
            }
        }
    }
    return texels;
}

GLuint UploadReflectionCube(int size, const std::vector<uint8_t> &texels)
{
    auto faceBytes = static_cast<size_t>(size * size * 4);
    if (texels.size() != faceBytes * 6)
        return 0;
    GLuint cube = 0;
    glGenTextures(1, &cube);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
    for (int face = 0; face < 6; face++) {
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     &texels[static_cast<size_t>(face) * faceBytes]);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return cube;
}

GLuint MakeReflectionCube(int size, const std::function<Vector3(Vector3)> &colourOf)
{
    return UploadReflectionCube(size, MakeReflectionCubeTexels(size, colourOf));
}

void BeginReflection(GLuint cube, const xodk::math::Matrix4 &view)
{
    // The view's rotation is orthonormal: its inverse is its transpose, which turns eye directions into world ones.
    xodk::math::Matrix4 turnBack = xodk::math::MakeIdentity();
    for (int column = 0; column < 3; column++) {
        turnBack.columns[column].x = (&view.columns[0].x)[column];
        turnBack.columns[column].y = (&view.columns[1].x)[column];
        turnBack.columns[column].z = (&view.columns[2].x)[column];
    }
    glActiveTexture(GL_TEXTURE0);
    glMatrixMode(GL_TEXTURE);
    glLoadMatrixf(turnBack.Data());
    glMatrixMode(GL_MODELVIEW);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
    glEnable(GL_TEXTURE_CUBE_MAP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glTexGeni(GL_R, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glEnable(GL_TEXTURE_GEN_R);
}

void EndReflection()
{
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glDisable(GL_TEXTURE_CUBE_MAP);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
}

}  // namespace render
