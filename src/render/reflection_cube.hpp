// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Chrome (reflection_cube.cpp): cube maps of a scene's surroundings, made at start-up from a function of the direction,
// and the texture state that makes what is drawn next reflect one.

#pragma once

#include <GL/gl.h>
#include <functional>
#include <vector>
#include <xodk.hpp>

namespace render {

// A cube map of size x size texels a face (a power of two), each texel the colour colourOf gives (0 to 1 a channel) for
// its world direction (x right, y up, z towards the viewer of an unturned camera); delete it with glDeleteTextures.
[[nodiscard]] GLuint MakeReflectionCube(int size, const std::function<xodk::math::Vector3(xodk::math::Vector3)> &colourOf);

// Its two halves: the six faces' RGBA texels one after another (any thread, for a part's preparation), and the cube
// map made of them (main thread).
[[nodiscard]] std::vector<uint8_t> MakeReflectionCubeTexels(int size, const std::function<xodk::math::Vector3(xodk::math::Vector3)> &colourOf);
[[nodiscard]] GLuint UploadReflectionCube(int size, const std::vector<uint8_t> &texels);

// Makes what is drawn next on unit 0 reflect cube: GL_REFLECTION_MAP coordinates from the vertices' normals, turned from
// the eye's directions back into the world's by the inverse of view's rotation (view: the camera's world-to-eye matrix).
// The texture modulates the colour; EndReflection turns it off again.
void BeginReflection(GLuint cube, const xodk::math::Matrix4 &view);
void EndReflection();

}  // namespace render
