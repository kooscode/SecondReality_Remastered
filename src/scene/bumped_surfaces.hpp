// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Bump-mapped surfaces for the vector parts (bumped_surfaces.cpp): dot3 lighting per pixel through the register
// combiners, as XODK's gl_bump sample does it. Each corner carries texture coordinates and its frame (along s, along t,
// out), and the light's direction turned into that frame goes in as its colour, so the combiners can take the dot
// product with the normal map's direction at each pixel. Surfaces come from surface_textures.hpp.
//
// The texture units: 0 the shadow map's test (set up by the part) or a hull's fine detail, 1 the surface's colour, 2 its
// normal map, 3 a cube map of the sky by the reflection vector (set up by the part).

#pragma once

#include <GL/gl.h>
#include <cstdint>
#include <xodk.hpp>

#include "scene/surface_textures.hpp"

namespace scene {

struct BumpedVertex {
    float position[3];
    float normal[3];
    float coordinates[2];
    uint8_t light[4];  // the light's direction in the corner's frame, 0 to 255 for -1 to 1
    // The sky's light on the corner, 0 to 1: floats, as three bytes of secondary colour are no format the NV2A reads,
    // and XODK's OpenGL would copy and convert the whole array at every draw.
    float sky[3];
};

// A corner and its frame, in the space of its positions.
struct FramedCorner {
    xodk::math::Vector3 position;
    xodk::math::Vector3 normal;     // the shading normal
    xodk::math::Vector3 tangent;    // along s
    xodk::math::Vector3 bitangent;  // along t
    float coordinates[2];
};

// Frames a triangle, its texture repeating every size units: on walls s runs along the wall and t up it, on level faces
// s along x and t along y, so windows stand upright and storeys line up across a building.
void FrameTriangle(const xodk::math::Vector3 positions[3], const xodk::math::Vector3 normals[3], float size, FramedCorner corners[3]);

// The vertex of a framed corner whose positions model takes into the world: lit from toward (a unit vector toward the
// light, in the world), second its sky light (0 to 1).
[[nodiscard]] BumpedVertex LightFacadeCorner(const FramedCorner &corner, const xodk::math::Matrix4 &model, xodk::math::Vector3 toward,
                                             xodk::math::Vector3 sky);

// Arrays of bumped vertices (base a pointer, or an offset into the bound buffer object), the coordinates on units 1
// and 2.
void UseBumpedArrays(const BumpedVertex *base);
void StopBumpedArrays();

// Binds a surface's colour on unit 1 and normals on unit 2, enabled.
void BindSurface(const SurfaceTextures &surface);

// Facades: (N.L x shadow x sun + sky x N.out) x colour where the colour's alpha is 0, the colour (lit rooms, dark glass) plus
// the sky's reflection x reflection where it is 1; then the haze. Colours are RGB plus an unused alpha. reflection
// null: no reflection, and unit 3 is not read (it can be off, which saves its lookups).
void SetUpFacadeCombiners(bool shadowed, const GLfloat sun[4], const GLfloat reflection[4]);

// What unit 0 holds under a hull: nothing, the shadow map's test, or the fine detail (scene::MakeHullDetail).
enum class UnitZero : uint8_t {
    NOTHING,
    SHADOW,
    DETAIL,
};

// Hulls: (N.L x shadow x sun + ambient) x colour (x 2 x detail), plus (N.H)^8 x shadow x gloss (the colour's alpha) x
// specular, plus the sky's reflection x reflection; the haze over the first part.
void SetUpHullCombiners(UnitZero unitZero, const GLfloat sun[4], const GLfloat ambient[4], const GLfloat specular[4], const GLfloat reflection[4]);

// Leaves: (the primary colour x shadow + the secondary colour) x the colour on unit 1, hazed, its alpha the colour's
// (for the alpha test); unit 0 the shadow map's test.
void SetUpFoliageCombiners();

// Unit 3: the cube map sky (in the world's axes) by the reflection vector, turned from the eye's axes of view back
// into the world's; and off again.
void UseSkyReflection(const xodk::math::Matrix4 &view, GLuint sky);
void StopSkyReflection();

// Turns the combiners and units 1 and 2 off.
void StopBumpedSurfaces();

// --- Hulls lit on the GPU

// A hull's corner for the hull program, in its shape's own space: its frame made square to the shading normal, so it
// is drawn from a buffer object made once and lit by the program each frame.
struct HullVertex {
    float position[3];
    float normal[3];
    float coordinates[2];
    float tangent[3];
    float bitangent[3];
};

[[nodiscard]] HullVertex MakeHullVertex(const FramedCorner &corner);

// The vertex program lighting hulls: the light and the half vector toward the eye in each corner's frame as its
// colours, the sky's reflection on unit 3 in the world's axes, the surface's coordinates on units 1 and 2, and on unit 0
// nothing, the fine detail or the shadow map's test (UnitZero), the haze by the eye's distance. False when the program
// does not load (no hulls are drawn then).
[[nodiscard]] bool CreateHullPrograms();
void DestroyHullPrograms();

// Turns the program for unitZero on, for hulls in the arrays from base (a pointer, or an offset into the bound buffer
// object); then PlaceHull for each hull before it is drawn.
void UseHullProgram(UnitZero unitZero, const HullVertex *base);
// A hull drawn through model (the model-view matrix already loaded as view x model): lit from toward (unit, in the
// world) and seen from eye (in the world); detailRepeats the detail's repeats on unit 0 (UnitZero::DETAIL), or
// shadow the shadow map's matrix from the world (UnitZero::SHADOW), in the units a vertex program gives a depth
// texture: texels across and down (it is linear), and the depth buffer's units along (0 to 65535 for 16 bits).
void PlaceHull(const xodk::math::Matrix4 &model, xodk::math::Vector3 toward, xodk::math::Vector3 eye, float detailRepeats,
               const xodk::math::Matrix4 *shadow);
void StopHullProgram();

}  // namespace scene
