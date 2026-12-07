// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Bump-mapped surfaces (bumped_surfaces.hpp). For facades the frame of each corner is turned into the world with the
// model's matrix on the processor, for hulls by the hull program on the GPU, and the light (and for hulls the half
// vector) projected on it and packed into the vertex's colours; the combiners expand them back to -1 to 1. Faces are
// flat or gently curved, so the colours' interpolation keeps the directions close to unit length.

#include "scene/bumped_surfaces.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>

namespace scene {

namespace {

using xodk::math::Vector3;

uint8_t Pack(float value)
{
    return static_cast<uint8_t>(std::clamp(value * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
}

Vector3 TurnDirection(const xodk::math::Matrix4 &model, Vector3 direction)
{
    xodk::math::Vector4 turned = xodk::math::Transform(model, xodk::math::Vector4{direction.x, direction.y, direction.z, 0.0f});
    return xodk::math::Normalize(Vector3{turned.x, turned.y, turned.z});
}

// The corner's frame in the world: tangent and bitangent made square to the shading normal.
struct WorldFrame {
    Vector3 tangent;
    Vector3 bitangent;
    Vector3 normal;
};

WorldFrame FrameInWorld(const FramedCorner &corner, const xodk::math::Matrix4 &model)
{
    WorldFrame frame;
    frame.normal = TurnDirection(model, corner.normal);
    Vector3 tangent = TurnDirection(model, corner.tangent);
    frame.tangent = xodk::math::Normalize(tangent - frame.normal * xodk::math::Dot(frame.normal, tangent));
    Vector3 bitangent = TurnDirection(model, corner.bitangent);
    // Keep the bitangent's side (a mirrored model turns it over).
    Vector3 square = xodk::math::Cross(frame.normal, frame.tangent);
    frame.bitangent = xodk::math::Dot(square, bitangent) < 0.0f ? -square : square;
    return frame;
}

BumpedVertex StartVertex(const FramedCorner &corner)
{
    BumpedVertex vertex;
    vertex.position[0] = corner.position.x;
    vertex.position[1] = corner.position.y;
    vertex.position[2] = corner.position.z;
    vertex.normal[0] = corner.normal.x;
    vertex.normal[1] = corner.normal.y;
    vertex.normal[2] = corner.normal.z;
    vertex.coordinates[0] = corner.coordinates[0];
    vertex.coordinates[1] = corner.coordinates[1];
    return vertex;
}

void PackDirection(const WorldFrame &frame, Vector3 direction, uint8_t *packed)
{
    packed[0] = Pack(xodk::math::Dot(direction, frame.tangent));
    packed[1] = Pack(xodk::math::Dot(direction, frame.bitangent));
    packed[2] = Pack(xodk::math::Dot(direction, frame.normal));
    packed[3] = 255;
}

// --- Combiner stages

struct Input {
    GLenum source;
    GLenum mapping;
    GLenum component;
};

constexpr Input ONE{GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB};
constexpr Input ZERO{GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB};

constexpr Input Colour(GLenum source)
{
    return Input{source, GL_UNSIGNED_IDENTITY_NV, GL_RGB};
}

constexpr Input Expanded(GLenum source)
{
    return Input{source, GL_EXPAND_NORMAL_NV, GL_RGB};
}

constexpr Input AlphaOf(GLenum source)
{
    return Input{source, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA};
}

constexpr Input InvertedAlphaOf(GLenum source)
{
    return Input{source, GL_UNSIGNED_INVERT_NV, GL_ALPHA};
}

// What a stage writes: A x B (or A . B), C x D (or C . D), or their sum, each times scale (GL_NONE: once).
struct Outputs {
    GLenum product;
    GLenum secondProduct;
    GLenum sum;
    bool dots;
    GLenum scale = GL_NONE;
};

constexpr Outputs ProductTo(GLenum target)
{
    return Outputs{target, GL_DISCARD_NV, GL_DISCARD_NV, false};
}

constexpr Outputs SumTo(GLenum target)
{
    return Outputs{GL_DISCARD_NV, GL_DISCARD_NV, target, false};
}

void SetStage(int stage, Input a, Input b, Input c, Input d, Outputs outputs, const GLfloat *constant0, const GLfloat *constant1)
{
    auto combiner = static_cast<GLenum>(GL_COMBINER0_NV + stage);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_A_NV, a.source, a.mapping, a.component);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_B_NV, b.source, b.mapping, b.component);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_C_NV, c.source, c.mapping, c.component);
    glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_D_NV, d.source, d.mapping, d.component);
    GLboolean dots = outputs.dots ? GL_TRUE : GL_FALSE;
    glCombinerOutputNV(combiner, GL_RGB, outputs.product, outputs.secondProduct, outputs.sum, outputs.scale, GL_NONE, dots, dots, GL_FALSE);
    glCombinerOutputNV(combiner, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    if (constant0 != nullptr)
        glCombinerStageParameterfvNV(combiner, GL_CONSTANT_COLOR0_NV, constant0);
    if (constant1 != nullptr)
        glCombinerStageParameterfvNV(combiner, GL_CONSTANT_COLOR1_NV, constant1);
}

// The final combiner: fog x B + (1 - fog) x fog colour + D, its alpha alpha's (GL_ZERO: opaque).
void SetFinal(GLenum lit, GLenum added, GLenum alpha)
{
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_FOG, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, lit, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_FOG, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, added, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    if (alpha == GL_ZERO)
        glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    else
        glFinalCombinerInputNV(GL_VARIABLE_G_NV, alpha, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
}

}  // namespace

// --- Frames and vertices

void FrameTriangle(const Vector3 positions[3], const Vector3 normals[3], float size, FramedCorner corners[3])
{
    Vector3 face = xodk::math::Cross(positions[1] - positions[0], positions[2] - positions[0]);
    float length = xodk::math::Length(face);
    face = length > 0.0f ? face / length : normals[0];
    Vector3 tangent;
    if (std::fabs(face.z) > 0.7f)
        tangent = Vector3{1.0f, 0.0f, 0.0f};
    else
        tangent = xodk::math::Normalize(Vector3{-face.y, face.x, 0.0f});
    Vector3 bitangent = xodk::math::Cross(face, tangent);
    for (int index = 0; index < 3; index++) {
        FramedCorner &corner = corners[index];
        corner.position = positions[index];
        corner.normal = normals[index];
        corner.tangent = tangent;
        corner.bitangent = bitangent;
        corner.coordinates[0] = xodk::math::Dot(positions[index], tangent) / size;
        corner.coordinates[1] = xodk::math::Dot(positions[index], bitangent) / size;
    }
}

BumpedVertex LightFacadeCorner(const FramedCorner &corner, const xodk::math::Matrix4 &model, Vector3 toward, Vector3 sky)
{
    BumpedVertex vertex = StartVertex(corner);
    WorldFrame frame = FrameInWorld(corner, model);
    PackDirection(frame, toward, vertex.light);
    vertex.sky[0] = std::clamp(sky.x, 0.0f, 1.0f);
    vertex.sky[1] = std::clamp(sky.y, 0.0f, 1.0f);
    vertex.sky[2] = std::clamp(sky.z, 0.0f, 1.0f);
    return vertex;
}

// --- Drawing

void UseBumpedArrays(const BumpedVertex *base)
{
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(BumpedVertex), base->position);
    glNormalPointer(GL_FLOAT, sizeof(BumpedVertex), base->normal);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(BumpedVertex), base->light);
    glSecondaryColorPointer(3, GL_FLOAT, sizeof(BumpedVertex), base->sky);
    for (GLenum unit : {GL_TEXTURE1, GL_TEXTURE2}) {
        glClientActiveTexture(unit);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, sizeof(BumpedVertex), base->coordinates);
    }
    glClientActiveTexture(GL_TEXTURE0);
}

void StopBumpedArrays()
{
    for (GLenum unit : {GL_TEXTURE1, GL_TEXTURE2}) {
        glClientActiveTexture(unit);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    glClientActiveTexture(GL_TEXTURE0);
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

void BindSurface(const SurfaceTextures &surface)
{
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, surface.colour);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, surface.normals);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
}

void SetUpFacadeCombiners(bool shadowed, const GLfloat sun[4], const GLfloat reflection[4])
{
    // The surface's own normal (0 to 1 for -1 to 1): straight out.
    static const GLfloat OUT[4] = {0.5f, 0.5f, 1.0f, 1.0f};
    int stage = 0;
    // N.L, and N.out: how far the surface's bumps turn from the wall, which shades the sky's light in grooves and on
    // slopes, so the bumps show in the shade too.
    SetStage(stage++, Expanded(GL_TEXTURE2_ARB), Expanded(GL_PRIMARY_COLOR_NV), Expanded(GL_TEXTURE2_ARB), Expanded(GL_CONSTANT_COLOR0_NV),
             Outputs{GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, true}, OUT, nullptr);
    if (shadowed)
        SetStage(stage++, Colour(GL_SPARE0_NV), Colour(GL_TEXTURE0_ARB), ZERO, ZERO, ProductTo(GL_SPARE0_NV), nullptr, nullptr);
    // x the sun's colour + the sky's light x N.out.
    SetStage(stage++, Colour(GL_SPARE0_NV), Colour(GL_CONSTANT_COLOR0_NV), Colour(GL_SECONDARY_COLOR_NV), Colour(GL_SPARE1_NV), SumTo(GL_SPARE0_NV), sun,
             nullptr);
    // The wall: x its colour; the glass: the sky's reflection x reflection, + its colour.
    Input sky = reflection != nullptr ? Colour(GL_TEXTURE3_ARB) : ZERO;
    Input mirror = reflection != nullptr ? Colour(GL_CONSTANT_COLOR0_NV) : ZERO;
    SetStage(stage++, Colour(GL_SPARE0_NV), Colour(GL_TEXTURE1_ARB), sky, mirror, Outputs{GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, false}, reflection,
             nullptr);
    SetStage(stage++, Colour(GL_SPARE1_NV), ONE, Colour(GL_TEXTURE1_ARB), ONE, SumTo(GL_SPARE1_NV), nullptr, nullptr);
    // Glass where the colour's alpha is 1, wall where it is 0.
    SetStage(stage++, AlphaOf(GL_TEXTURE1_ARB), Colour(GL_SPARE1_NV), InvertedAlphaOf(GL_TEXTURE1_ARB), Colour(GL_SPARE0_NV), SumTo(GL_SPARE0_NV),
             nullptr, nullptr);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, stage);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    SetFinal(GL_SPARE0_NV, GL_ZERO, GL_ZERO);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

void SetUpHullCombiners(UnitZero unitZero, const GLfloat sun[4], const GLfloat ambient[4], const GLfloat specular[4], const GLfloat reflection[4])
{
    int stage = 0;
    // N.L and N.H.
    SetStage(stage++, Expanded(GL_TEXTURE2_ARB), Expanded(GL_PRIMARY_COLOR_NV), Expanded(GL_TEXTURE2_ARB), Expanded(GL_SECONDARY_COLOR_NV),
             Outputs{GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, true}, nullptr, nullptr);
    // (N.H)^2, ^4, ^8; N.L and the highlight x the shadow.
    bool shadowed = unitZero == UnitZero::SHADOW;
    Input shadow = shadowed ? Colour(GL_TEXTURE0_ARB) : ONE;
    SetStage(stage++, Colour(GL_SPARE0_NV), shadow, Colour(GL_SPARE1_NV), Colour(GL_SPARE1_NV), Outputs{GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, false},
             nullptr, nullptr);
    SetStage(stage++, Colour(GL_SPARE1_NV), Colour(GL_SPARE1_NV), ZERO, ZERO, ProductTo(GL_SPARE1_NV), nullptr, nullptr);
    SetStage(stage++, Colour(GL_SPARE1_NV), Colour(GL_SPARE1_NV), ZERO, ZERO, ProductTo(GL_SPARE1_NV), nullptr, nullptr);
    if (shadowed)
        SetStage(stage++, Colour(GL_SPARE1_NV), Colour(GL_TEXTURE0_ARB), ZERO, ZERO, ProductTo(GL_SPARE1_NV), nullptr, nullptr);
    // N.L x sun + ambient; x the colour, and the highlight x gloss.
    SetStage(stage++, Colour(GL_SPARE0_NV), Colour(GL_CONSTANT_COLOR0_NV), ONE, Colour(GL_CONSTANT_COLOR1_NV), SumTo(GL_SPARE0_NV), sun, ambient);
    SetStage(stage++, Colour(GL_SPARE0_NV), Colour(GL_TEXTURE1_ARB), Colour(GL_SPARE1_NV), AlphaOf(GL_TEXTURE1_ARB),
             Outputs{GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, false}, nullptr, nullptr);
    // The fine plating over the colour, doubled (its average is a half).
    if (unitZero == UnitZero::DETAIL) {
        Outputs doubled{GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, false, GL_SCALE_BY_TWO_NV};
        SetStage(stage++, Colour(GL_SPARE0_NV), Colour(GL_TEXTURE0_ARB), ZERO, ZERO, doubled, nullptr, nullptr);
    }
    // The highlight's colour + the sky's reflection, added after the haze.
    SetStage(stage++, Colour(GL_SPARE1_NV), Colour(GL_CONSTANT_COLOR0_NV), Colour(GL_TEXTURE3_ARB), Colour(GL_CONSTANT_COLOR1_NV), SumTo(GL_SPARE1_NV),
             specular, reflection);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, stage);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    SetFinal(GL_SPARE0_NV, GL_SPARE1_NV, GL_ZERO);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

void SetUpFoliageCombiners()
{
    // The sun (the primary colour) x the shadow + the sky (the secondary), x the leaves' colour; their alpha out.
    SetStage(0, Colour(GL_PRIMARY_COLOR_NV), Colour(GL_TEXTURE0_ARB), Colour(GL_SECONDARY_COLOR_NV), ONE, SumTo(GL_SPARE0_NV), nullptr, nullptr);
    SetStage(1, Colour(GL_SPARE0_NV), Colour(GL_TEXTURE1_ARB), ZERO, ZERO, ProductTo(GL_SPARE0_NV), nullptr, nullptr);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    SetFinal(GL_SPARE0_NV, GL_ZERO, GL_TEXTURE1_ARB);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

void UseSkyReflection(const xodk::math::Matrix4 &view, GLuint sky)
{
    glActiveTexture(GL_TEXTURE3);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glTexGeni(GL_R, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glEnable(GL_TEXTURE_GEN_R);
    xodk::math::Matrix4 turn = view;
    turn.columns[3] = xodk::math::Vector4{0.0f, 0.0f, 0.0f, 1.0f};
    xodk::math::Matrix4 back = xodk::math::Transpose(turn);
    glMatrixMode(GL_TEXTURE);
    glLoadMatrixf(back.Data());
    glMatrixMode(GL_MODELVIEW);
    glBindTexture(GL_TEXTURE_CUBE_MAP, sky);
    glEnable(GL_TEXTURE_CUBE_MAP);
    glActiveTexture(GL_TEXTURE0);
}

void StopSkyReflection()
{
    glActiveTexture(GL_TEXTURE3);
    glDisable(GL_TEXTURE_CUBE_MAP);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glActiveTexture(GL_TEXTURE0);
}

void StopBumpedSurfaces()
{
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    for (GLenum unit : {GL_TEXTURE2, GL_TEXTURE1}) {
        glActiveTexture(unit);
        glDisable(GL_TEXTURE_2D);
    }
    glActiveTexture(GL_TEXTURE0);
}

// --- Hulls lit on the GPU

namespace {

// The program's environment parameters.
enum class HullParameter : GLuint {
    TOWARD_LIGHT = 0,  // in the hull's own space, unit length
    EYE = 1,           // in the hull's own space; w the detail's repeats
    TURN = 2,          // three rows: the hull's own space to the world's axes, without its scale
    SHADOW = 5,        // four rows: the hull's own space to the shadow map's coordinates
};

// What every hull program does: the position, the haze's distance, the light and the half vector in the corner's frame
// packed into the colours (0 to 1 for -1 to 1), the reflection vector in the world's axes on unit 3 and the surface's
// coordinates on units 1 and 2. Unit 0's coordinates follow, from the endings below.
constexpr const char *HULL_PROGRAM_START = R"(!!ARBvp1.0
ATTRIB inPosition = vertex.position;
ATTRIB inNormal = vertex.normal;
ATTRIB inCoordinates = vertex.texcoord[1];
ATTRIB inTangent = vertex.texcoord[2];
ATTRIB inBitangent = vertex.texcoord[3];
PARAM mvp[4] = { state.matrix.mvp };
PARAM modelView[4] = { state.matrix.modelview };
PARAM towardLight = program.env[0];
PARAM eye = program.env[1];
PARAM turn[3] = { program.env[2..4] };
PARAM shadow[4] = { program.env[5..8] };
PARAM half = { 0.5, 0.5, 0.5, 1 };
TEMP towardEye, halfway, reflected, work;

DP4 result.position.x, mvp[0], inPosition;
DP4 result.position.y, mvp[1], inPosition;
DP4 result.position.z, mvp[2], inPosition;
DP4 result.position.w, mvp[3], inPosition;
DP4 work.z, modelView[2], inPosition;
MOV result.fogcoord.x, -work.z;

DP3 work.x, towardLight, inTangent;
DP3 work.y, towardLight, inBitangent;
DP3 work.z, towardLight, inNormal;
MAD result.color.primary.xyz, work, half, half;
MOV result.color.primary.w, half.w;

SUB towardEye.xyz, eye, inPosition;
DP3 work.w, towardEye, towardEye;
RSQ work.w, work.w;
MUL towardEye.xyz, towardEye, work.w;
ADD halfway.xyz, towardEye, towardLight;
DP3 work.w, halfway, halfway;
RSQ work.w, work.w;
MUL halfway.xyz, halfway, work.w;
DP3 work.x, halfway, inTangent;
DP3 work.y, halfway, inBitangent;
DP3 work.z, halfway, inNormal;
MAD result.color.secondary.xyz, work, half, half;
MOV result.color.secondary.w, half.w;

DP3 work.w, inNormal, towardEye;
ADD work.w, work.w, work.w;
MAD reflected.xyz, inNormal, work.w, -towardEye;
DP3 result.texcoord[3].x, turn[0], reflected;
DP3 result.texcoord[3].y, turn[1], reflected;
DP3 result.texcoord[3].z, turn[2], reflected;
MOV result.texcoord[3].w, half.w;

MOV result.texcoord[1], inCoordinates;
MOV result.texcoord[2], inCoordinates;
)";

// Unit 0: nothing, the detail at its repeats, or the shadow map's coordinates.
constexpr const char *HULL_PROGRAM_PLAIN_END = R"(MOV result.texcoord[0], inCoordinates;
END
)";

constexpr const char *HULL_PROGRAM_DETAIL_END = R"(MUL result.texcoord[0].xy, inCoordinates, eye.w;
MOV result.texcoord[0].zw, half.wwww;
END
)";

constexpr const char *HULL_PROGRAM_SHADOW_END = R"(DP4 result.texcoord[0].x, shadow[0], inPosition;
DP4 result.texcoord[0].y, shadow[1], inPosition;
DP4 result.texcoord[0].z, shadow[2], inPosition;
DP4 result.texcoord[0].w, shadow[3], inPosition;
END
)";

GLuint hullPrograms[3] = {0, 0, 0};  // by UnitZero

GLuint LoadHullProgram(const char *ending)
{
    std::string text = std::string(HULL_PROGRAM_START) + ending;
    GLuint program = 0;
    glGenProgramsARB(1, &program);
    glBindProgramARB(GL_VERTEX_PROGRAM_ARB, program);
    glProgramStringARB(GL_VERTEX_PROGRAM_ARB, GL_PROGRAM_FORMAT_ASCII_ARB, static_cast<GLsizei>(text.size()), text.data());
    GLint errorPosition = -1;
    glGetIntegerv(GL_PROGRAM_ERROR_POSITION_ARB, &errorPosition);
    if (errorPosition != -1) {
        xodk::debug::output::Print("hulls: the vertex program at %d: %s\n", errorPosition,
                                   reinterpret_cast<const char *>(glGetString(GL_PROGRAM_ERROR_STRING_ARB)));
        glDeleteProgramsARB(1, &program);
        return 0;
    }
    return program;
}

void SetHullParameter(HullParameter parameter, GLuint row, float x, float y, float z, float w)
{
    glProgramEnvParameter4fARB(GL_VERTEX_PROGRAM_ARB, static_cast<GLuint>(parameter) + row, x, y, z, w);
}

}  // namespace

HullVertex MakeHullVertex(const FramedCorner &corner)
{
    Vector3 normal = xodk::math::Normalize(corner.normal);
    Vector3 tangent = xodk::math::Normalize(corner.tangent - normal * xodk::math::Dot(normal, corner.tangent));
    // Keep the bitangent's side, as FrameInWorld does: the same in the hull's space as in the world's, mirrored or not.
    Vector3 square = xodk::math::Cross(normal, tangent);
    Vector3 bitangent = xodk::math::Dot(square, corner.bitangent) < 0.0f ? -square : square;
    HullVertex vertex;
    vertex.position[0] = corner.position.x;
    vertex.position[1] = corner.position.y;
    vertex.position[2] = corner.position.z;
    vertex.normal[0] = normal.x;
    vertex.normal[1] = normal.y;
    vertex.normal[2] = normal.z;
    vertex.coordinates[0] = corner.coordinates[0];
    vertex.coordinates[1] = corner.coordinates[1];
    vertex.tangent[0] = tangent.x;
    vertex.tangent[1] = tangent.y;
    vertex.tangent[2] = tangent.z;
    vertex.bitangent[0] = bitangent.x;
    vertex.bitangent[1] = bitangent.y;
    vertex.bitangent[2] = bitangent.z;
    return vertex;
}

bool CreateHullPrograms()
{
    if (hullPrograms[0] != 0)
        return true;
    const char *endings[3] = {HULL_PROGRAM_PLAIN_END, HULL_PROGRAM_SHADOW_END, HULL_PROGRAM_DETAIL_END};
    for (int index = 0; index < 3; index++)
        hullPrograms[index] = LoadHullProgram(endings[index]);
    if (hullPrograms[0] == 0 || hullPrograms[1] == 0 || hullPrograms[2] == 0) {
        DestroyHullPrograms();
        return false;
    }
    return true;
}

void DestroyHullPrograms()
{
    for (GLuint &program : hullPrograms) {
        if (program != 0)
            glDeleteProgramsARB(1, &program);
        program = 0;
    }
}

void UseHullProgram(UnitZero unitZero, const HullVertex *base)
{
    glBindProgramARB(GL_VERTEX_PROGRAM_ARB, hullPrograms[static_cast<size_t>(unitZero)]);
    glEnable(GL_VERTEX_PROGRAM_ARB);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(HullVertex), base->position);
    glNormalPointer(GL_FLOAT, sizeof(HullVertex), base->normal);
    const float *arrays[3] = {base->coordinates, base->tangent, base->bitangent};
    const GLint sizes[3] = {2, 3, 3};
    for (int index = 0; index < 3; index++) {
        glClientActiveTexture(static_cast<GLenum>(GL_TEXTURE1 + index));
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(sizes[index], GL_FLOAT, sizeof(HullVertex), arrays[index]);
    }
    glClientActiveTexture(GL_TEXTURE0);
}

void PlaceHull(const xodk::math::Matrix4 &model, Vector3 toward, Vector3 eye, float detailRepeats, const xodk::math::Matrix4 *shadow)
{
    // The model's 3 x 3 part is a turn (perhaps mirrored) times a scale: the light into the hull's space by its
    // transpose, the turn back to the world's axes by its columns, each made unit length.
    Vector3 axes[3];
    for (int axis = 0; axis < 3; axis++)
        axes[axis] = xodk::math::Normalize(Vector3{model.columns[axis].x, model.columns[axis].y, model.columns[axis].z});
    Vector3 light = xodk::math::Normalize(Vector3{xodk::math::Dot(axes[0], toward), xodk::math::Dot(axes[1], toward), xodk::math::Dot(axes[2], toward)});
    Vector3 ownEye = xodk::math::TransformPoint(xodk::math::Invert(model), eye);
    SetHullParameter(HullParameter::TOWARD_LIGHT, 0, light.x, light.y, light.z, 0.0f);
    SetHullParameter(HullParameter::EYE, 0, ownEye.x, ownEye.y, ownEye.z, detailRepeats);
    SetHullParameter(HullParameter::TURN, 0, axes[0].x, axes[1].x, axes[2].x, 0.0f);
    SetHullParameter(HullParameter::TURN, 1, axes[0].y, axes[1].y, axes[2].y, 0.0f);
    SetHullParameter(HullParameter::TURN, 2, axes[0].z, axes[1].z, axes[2].z, 0.0f);
    if (shadow == nullptr)
        return;
    xodk::math::Matrix4 lookup = xodk::math::Multiply(*shadow, model);
    const xodk::math::Vector4 *columns = lookup.columns;
    for (GLuint row = 0; row < 4; row++) {
        auto component = [&](int column) {
            const xodk::math::Vector4 &c = columns[column];
            float values[4] = {c.x, c.y, c.z, c.w};
            return values[row];
        };
        SetHullParameter(HullParameter::SHADOW, row, component(0), component(1), component(2), component(3));
    }
}

void StopHullProgram()
{
    for (int index = 2; index >= 0; index--) {
        glClientActiveTexture(static_cast<GLenum>(GL_TEXTURE1 + index));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    glClientActiveTexture(GL_TEXTURE0);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_VERTEX_PROGRAM_ARB);
}

}  // namespace scene
