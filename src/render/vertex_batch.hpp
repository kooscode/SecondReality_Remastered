// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// A batch of 2D vertices (vertex_batch.cpp) gathered on the CPU and drawn with one glDrawArrays from a client array,
// for many small quads or long strips a frame: on XODK a vertex given by glBegin's calls costs several times one in an
// array.

#pragma once

#include <GL/gl.h>
#include <cstddef>
#include <cstdint>

namespace render {

// The colour the vertices added next get, 0 to 1 a channel (clamped).
void SetBatchColour(float red, float green, float blue, float alpha);

// Adds a vertex at x, y with texture coordinates u, v in the batch colour. When the batch is full the vertex is dropped.
void AddBatchVertex(float x, float y, float u, float v);

// Draws the batch as mode (GL_QUADS, GL_TRIANGLE_STRIP, ...) with the texturing, blending and matrices set now, the
// texture coordinates given to the first textureUnits units, and empties it. Leaves unit 0 the client's active unit.
void DrawBatch(GLenum mode, int textureUnits = 1);

}  // namespace render
