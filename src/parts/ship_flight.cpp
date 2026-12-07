// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// U2A remastered: the ships over the horizon. The 1993 part (PSI's U2A.C, the port's u2a.cpp) showed the night
// landscape left by ALKU until the music reached order 11, row 47 (14.0 seconds in), then played its VISU scene, one
// animation frame per 70 Hz frame: a mothership passes low overhead and away to the horizon, then fighters sweep over
// and after it. Here the same scene, camera and frames (blended between the 1993 frames for 60 frames a second) fly
// over ALKU's painted night, held where its pan ended (parts.hpp, DrawNightBackdrop), as the 1993 ships flew over its
// picture. The hulls are plated metal as on a large film model (scene/surface_textures): sections and plates with fine
// panel lines, vents, trenches of machinery, worn markings and grime, bump mapped per pixel with glossy highlights in
// the register combiners (scene/bumped_surfaces), the mothership's with finer plating laid over it for when it passes
// close, lit by the painting's moon high above, the night mirrored in their plating; rows of small windows shine warm
// on the mothership's decks underneath, its engines burn blue-white, and the fighters' engines leave trails.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/frame_statistics.hpp"
#include "scene/bloom.hpp"
#include "scene/bumped_surfaces.hpp"
#include "scene/glow_billboards.hpp"
#include "scene/night_reflections.hpp"
#include "scene/surface_textures.hpp"
#include "scene/visu_meshes.hpp"
#include "scene/visu_scene.hpp"

namespace {

using xodk::math::Vector3;

// The 1993 animation began 14.003 seconds into the part, measured on the 1993 demo; the part begins this far into
// the soundtrack (demo/timeline.cpp).
constexpr double ANIMATION_START = 14.003;
constexpr double U2A_START = 79.872;

scene::VisuScene flightScene;
scene::VisuPlayback playback;

// A shape's triangles: its hull framed for its plating (lit by the hull program), and the mothership's decks, where rows
// of windows shine.
struct ShapeMeshes {
    GLuint hull = 0;
    GLsizei hullCount = 0;
    scene::MeshBuffer shining;
};

std::vector<ShapeMeshes> meshes;  // per shape
GLuint glowTexture = 0;
bool ready = false;

// --- The ships' surfaces

// The mothership's decks underneath: the 1993 lighter rectangles (colour 4 against the hull's 0), here plating with
// rows of windows lit a warm white.
bool Shines(const scene::VisuShape &shape, const scene::VisuCorner &corner)
{
    return shape.name == "Sippi" && corner.colour == 4;
}

// How many units a repeat of the plating covers, for the ships' sizes: the mothership (about 30000 units across and
// 73000 long) one repeat across, so far away its sections read large and the repeat does not show; a fighter (about
// 500 across, its plating half the texels) two or three.
float PlatingSize(const scene::VisuShape &shape)
{
    return shape.name == "Sippi" ? 30000.0f : 200.0f;
}

// The mothership's finer plating: this many repeats in each repeat of its own, for when it passes close.
constexpr float DETAIL_REPEATS = 12.0f;

void BuildMeshes()
{
    for (const scene::VisuShape &shape : flightScene.shapes) {
        std::vector<scene::HullVertex> hull;
        std::vector<scene::LitVertex> shining;
        for (size_t first = 0; first + 2 < shape.corners.size(); first += 3) {
            Vector3 positions[3];
            Vector3 normals[3];
            for (size_t index = 0; index < 3; index++) {
                const scene::VisuCorner &corner = shape.corners[first + index];
                positions[index] = Vector3{corner.position[0], corner.position[1], corner.position[2]};
                normals[index] = Vector3{corner.normal[0], corner.normal[1], corner.normal[2]};
            }
            scene::FramedCorner framed[3];
            scene::FrameTriangle(positions, normals, PlatingSize(shape), framed);
            for (const scene::FramedCorner &corner : framed)
                hull.push_back(scene::MakeHullVertex(corner));
        }
        for (const scene::VisuCorner &corner : shape.corners) {
            scene::LitVertex vertex;
            std::copy(corner.position, corner.position + 3, vertex.position);
            std::copy(corner.normal, corner.normal + 3, vertex.normal);
            if (Shines(shape, corner)) {
                // Some decks brighter than others.
                float warmth = 0.8f + 0.2f * std::sin(corner.position[0] * 0.0004f + corner.position[1] * 0.0002f);
                vertex.colour[0] = static_cast<uint8_t>(255.0f * warmth);
                vertex.colour[1] = static_cast<uint8_t>(214.0f * warmth);
                vertex.colour[2] = static_cast<uint8_t>(150.0f * warmth);
                vertex.colour[3] = 255;
                shining.push_back(vertex);
            }
        }
        ShapeMeshes shapeMeshes;
        if (!hull.empty()) {
            glGenBuffers(1, &shapeMeshes.hull);
            glBindBuffer(GL_ARRAY_BUFFER, shapeMeshes.hull);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(hull.size() * sizeof(scene::HullVertex)), hull.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            shapeMeshes.hullCount = static_cast<GLsizei>(hull.size());
        }
        shapeMeshes.shining = scene::UploadMesh(shining);
        meshes.push_back(shapeMeshes);
    }
}

// --- Engines and running lights

// A light on a shape, in its own coordinates.
struct ShapeLight {
    int shape;
    Vector3 point;
    float size;
    Vector3 colour;
    float blink;  // blinks once a second at this phase (0 to 1), or steady when negative
};

std::vector<ShapeLight> shapeLights;

// The centres and sizes of a shape's polygons that pass test.
template <typename Test>
void FindPolygons(int shapeIndex, Test test, float sizeScale, Vector3 colour, float blink)
{
    const scene::VisuShape &shape = flightScene.shapes[static_cast<size_t>(shapeIndex)];
    std::vector<bool> done;
    for (size_t first = 0; first < shape.corners.size(); first += 3) {
        const scene::VisuCorner &corner = shape.corners[first];
        if (corner.polygon < done.size() && done[corner.polygon])
            continue;
        if (!test(corner))
            continue;
        if (done.size() <= corner.polygon)
            done.resize(corner.polygon + 1u, false);
        done[corner.polygon] = true;
        Vector3 sum{0.0f, 0.0f, 0.0f};
        float lowest[3] = {1e30f, 1e30f, 1e30f};
        float highest[3] = {-1e30f, -1e30f, -1e30f};
        int count = 0;
        for (size_t other = first; other < shape.corners.size() && shape.corners[other].polygon == corner.polygon; other++) {
            const float *position = shape.corners[other].position;
            sum = sum + Vector3{position[0], position[1], position[2]};
            for (int axis = 0; axis < 3; axis++) {
                lowest[axis] = std::min(lowest[axis], position[axis]);
                highest[axis] = std::max(highest[axis], position[axis]);
            }
            count++;
        }
        float extent = std::max({highest[0] - lowest[0], highest[1] - lowest[1], highest[2] - lowest[2]});
        shapeLights.push_back(ShapeLight{shapeIndex, sum / static_cast<float>(count), extent * sizeScale, colour, blink});
    }
}

int ShapeNamed(const char *name)
{
    for (size_t index = 0; index < flightScene.shapes.size(); index++) {
        if (flightScene.shapes[index].name == name)
            return static_cast<int>(index);
    }
    return -1;
}

void FindLights()
{
    shapeLights.clear();
    // The mothership's engines: the faces at its stern (it flies toward -y), burning blue-white.
    int mothership = ShapeNamed("Sippi");
    if (mothership >= 0) {
        // Five engines across the stern's face (the faces looking along +y).
        const scene::VisuShape &shape = flightScene.shapes[static_cast<size_t>(mothership)];
        float lowest[3] = {1e30f, 1e30f, 1e30f};
        float highest[3] = {-1e30f, -1e30f, -1e30f};
        for (const scene::VisuCorner &corner : shape.corners) {
            if (corner.normal[1] < 0.85f)
                continue;
            for (int axis = 0; axis < 3; axis++) {
                lowest[axis] = std::min(lowest[axis], corner.position[axis]);
                highest[axis] = std::max(highest[axis], corner.position[axis]);
            }
        }
        constexpr int ENGINES = 5;
        if (lowest[0] < highest[0]) {
            float height = highest[2] - lowest[2];
            for (int engine = 0; engine < ENGINES; engine++) {
                float across = (static_cast<float>(engine) + 0.5f) / ENGINES;
                Vector3 point{lowest[0] + (highest[0] - lowest[0]) * (0.15f + 0.7f * across), highest[1], (lowest[2] + highest[2]) / 2.0f};
                shapeLights.push_back(ShapeLight{mothership, point, height * 0.55f, Vector3{0.55f, 0.75f, 1.0f}, -1.0f});
            }
        }
        // Red and green running lights at the widest points, blinking.
        Vector3 left{1e30f, 0.0f, 0.0f};
        Vector3 right{-1e30f, 0.0f, 0.0f};
        for (const scene::VisuCorner &corner : shape.corners) {
            if (corner.position[0] < left.x)
                left = Vector3{corner.position[0], corner.position[1], corner.position[2]};
            if (corner.position[0] > right.x)
                right = Vector3{corner.position[0], corner.position[1], corner.position[2]};
        }
        shapeLights.push_back(ShapeLight{mothership, left, 900.0f, Vector3{1.0f, 0.2f, 0.15f}, 0.0f});
        shapeLights.push_back(ShapeLight{mothership, right, 900.0f, Vector3{0.2f, 1.0f, 0.3f}, 0.5f});
    }
    // The fighters' engines: the one polygon of colour 64 (the 1993 exhaust's red ramp).
    int fighter = ShapeNamed("s01");
    if (fighter >= 0) {
        auto exhaust = [](const scene::VisuCorner &corner) {
            return corner.colour == 64;
        };
        FindPolygons(fighter, exhaust, 0.8f, Vector3{1.0f, 0.55f, 0.75f}, -1.0f);
    }
}

// --- Drawing

// The hulls' light: the painting's moon, high above and a little behind the camera on the left, so the mothership's
// stern catches it from the side as it pulls away (from straight behind, its highlights would wash the stern out);
// its cold white, the moonlit land's grey from below, the highlights' and how much of the night the plating mirrors
// (little, so the hull reads as metal rather than taking the sky's purple).
const Vector3 HULL_LIGHT = xodk::math::Normalize(Vector3{0.45f, 0.45f, 0.77f});
constexpr GLfloat HULL_LIGHT_COLOUR[4] = {0.75f, 0.78f, 0.86f, 1.0f};
constexpr GLfloat HULL_AMBIENT[4] = {0.22f, 0.23f, 0.27f, 1.0f};
constexpr GLfloat HULL_SHINE[4] = {0.7f, 0.74f, 0.8f, 1.0f};
constexpr GLfloat HULL_MIRROR[4] = {0.12f, 0.12f, 0.14f, 1.0f};

// The plating: the mothership's silver-grey, the fighters' a cooler grey; then the mothership's finer plating and its
// windows. Drawn one a frame while the land waits for the ships.
scene::SurfaceTextures platings[2];
GLuint hullDetail = 0;
GLuint windowRows = 0;
int platingsMade = 0;
GLuint nightReflections = 0;
bool hullProgramsReady = false;

constexpr int PLATING_STEPS = 4;

// The windows along the mothership's decks (128 x 128, repeating): rows of small windows three texels by one, a run
// lit here and there along each row, some dark; black between (they are added).
GLuint MakeWindowRows()
{
    constexpr int SIZE = 128;
    std::vector<uint8_t> texels(SIZE * SIZE * 4, 0);
    for (int row = 0; row < SIZE / 6; row++) {
        auto rowNumber = static_cast<uint32_t>(row);
        if (scene::Random(rowNumber, 0u, 501u) < 0.3f)
            continue;
        int y = row * 6 + 3;
        for (int window = 0; window < SIZE / 4; window++) {
            auto number = static_cast<uint32_t>(window);
            // Runs of windows: lit where slow noise along the row is high, a few single ones off.
            float run = scene::Random(number / 6u, rowNumber, 502u);
            if (run < 0.35f || scene::Random(number, rowNumber, 503u) < 0.12f)
                continue;
            float brightness = 0.7f + 0.3f * scene::Random(number, rowNumber, 504u);
            for (int x = window * 4; x < window * 4 + 3; x++) {
                uint8_t *texel = &texels[static_cast<size_t>((y * SIZE + x) * 4)];
                texel[0] = static_cast<uint8_t>(255.0f * brightness);
                texel[1] = static_cast<uint8_t>(255.0f * brightness);
                texel[2] = static_cast<uint8_t>(255.0f * brightness);
                texel[3] = 255;
            }
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 4.0f);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, SIZE, SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

const Vector3 PLATING_TINTS[2] = {{0.7f, 0.71f, 0.73f}, {0.56f, 0.59f, 0.64f}};

// The mothership's plating large, the fighters' small (they never fill much of the screen).
int PlatingSize(int plating)
{
    return plating == 0 ? 512 : 256;
}

// The preparation (demo/preparation.hpp) paints the platings and the hull detail ahead, through ALKU.
std::array<scene::SurfaceTexels, 2> platingTexels;
std::vector<uint8_t> hullDetailTexels;
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;

void MakeNextPlating()
{
    if (platingsMade >= PLATING_STEPS)
        return;
    // The mothership's plating large, the fighters' small (they never fill much of the screen).
    if (platingsMade < 2)
        platings[platingsMade] = scene::MakeSurface(scene::Surface::HULL, PLATING_TINTS[platingsMade], PlatingSize(platingsMade));
    else if (platingsMade == 2)
        hullDetail = scene::MakeHullDetail();
    else
        windowRows = MakeWindowRows();
    platingsMade++;
}

// The fighters' exhaust trails: where each engine was over the last frames, newest first.
constexpr int TRAIL_POINTS = 22;

struct Trail {
    Vector3 points[TRAIL_POINTS];
    int count = 0;
    double seconds = -1.0;
};

std::vector<Trail> trails;  // per object
std::vector<scene::Glow> glows;

// The determinant of a transform's 3 x 3 part: the 1993 scene mirrors some fighters, which turns their triangles round.
float Determinant(const xodk::math::Matrix4 &matrix)
{
    const xodk::math::Vector4 *c = matrix.columns;
    return c[0].x * (c[1].y * c[2].z - c[2].y * c[1].z) - c[1].x * (c[0].y * c[2].z - c[2].y * c[0].z) + c[2].x * (c[0].y * c[1].z - c[1].y * c[0].z);
}

// A glow's size, at most share of its distance from the eye: a fighter passing by the camera would otherwise spread its
// engine's glows over the whole screen, layer on layer (13 ms of the 1.6's frame), where the bloom already glares.
float CappedSize(float size, Vector3 world, const xodk::math::Matrix4 &view, float share)
{
    return std::min(size, xodk::math::Length(xodk::math::TransformPoint(view, world)) * share);
}

// The largest share of its distance a glow's core and its halo take.
constexpr float CORE_SHARE = 0.12f;
constexpr float HALO_SHARE = 0.3f;

// Adds the engine's place to its trail (once a frame; a jump starts the trail again) and the trail's glows.
void AddTrail(int object, Vector3 engine, float size, double seconds, const xodk::math::Matrix4 &view)
{
    if (static_cast<size_t>(object) >= trails.size())
        trails.resize(static_cast<size_t>(object) + 1);
    Trail &trail = trails[static_cast<size_t>(object)];
    if (seconds < trail.seconds || seconds - trail.seconds > 0.2)
        trail.count = 0;
    if (seconds != trail.seconds) {
        for (int index = std::min(trail.count, TRAIL_POINTS - 1); index > 0; index--)
            trail.points[index] = trail.points[index - 1];
        trail.points[0] = engine;
        trail.count = std::min(trail.count + 1, TRAIL_POINTS);
        trail.seconds = seconds;
    }
    for (int index = 1; index < trail.count; index++) {
        float age = static_cast<float>(index) / TRAIL_POINTS;
        float fade = (1.0f - age) * (1.0f - age);
        float pointSize = CappedSize(size * (0.9f + 0.8f * age), trail.points[index], view, CORE_SHARE);
        glows.push_back(scene::Glow{trail.points[index], pointSize, 1.0f, 0.45f + 0.3f * fade, 0.6f, 0.3f * fade, 0.0f});
    }
}

// The hulls, lit per corner by the hull program from their buffer objects.
void DrawHulls(const xodk::math::Matrix4 &view, Vector3 eye)
{
    if (!hullProgramsReady)
        return;
    scene::UseSkyReflection(view, nightReflections);
    for (int object = 1; object < playback.ObjectCount(); object++) {
        int shape = flightScene.shapeOfObject[static_cast<size_t>(object)];
        if (shape < 0 || !playback.Visible(object))
            continue;
        const ShapeMeshes &shapeMeshes = meshes[static_cast<size_t>(shape)];
        if (shapeMeshes.hullCount == 0)
            continue;
        xodk::math::Matrix4 model = playback.Transform(object);
        glLoadMatrixf(xodk::math::Multiply(view, model).Data());
        glFrontFace(Determinant(model) < 0.0f ? GL_CW : GL_CCW);
        bool mothership = flightScene.shapes[static_cast<size_t>(shape)].name == "Sippi";
        scene::UnitZero unitZero = mothership ? scene::UnitZero::DETAIL : scene::UnitZero::NOTHING;
        scene::BindSurface(platings[mothership ? 0 : 1]);
        if (mothership) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, hullDetail);
            glEnable(GL_TEXTURE_2D);
        }
        glBindBuffer(GL_ARRAY_BUFFER, shapeMeshes.hull);
        scene::UseHullProgram(unitZero, nullptr);
        scene::PlaceHull(model, HULL_LIGHT, eye, DETAIL_REPEATS, nullptr);
        scene::SetUpHullCombiners(unitZero, HULL_LIGHT_COLOUR, HULL_AMBIENT, HULL_SHINE, HULL_MIRROR);
        glDrawArrays(GL_TRIANGLES, 0, shapeMeshes.hullCount);
        render::CountDraw(shapeMeshes.hullCount / 3);
        scene::StopHullProgram();
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        if (mothership) {
            glActiveTexture(GL_TEXTURE0);
            glDisable(GL_TEXTURE_2D);
        }
    }
    scene::StopBumpedSurfaces();
    scene::StopSkyReflection();
    glFrontFace(GL_CCW);
}

// How far apart (in the mothership's units) the window texture repeats: a window about 60 units long.
constexpr float WINDOW_REPEAT = 4000.0f;

// The windows: the window rows on the decks' triangles, added over the plating (the haze black meanwhile, so it is not
// added twice), their coordinates from the decks' positions: rows along the ship's length.
void UseWindowRows()
{
    static const GLfloat ALONG[4] = {0.0f, 1.0f / WINDOW_REPEAT, 0.0f, 0.0f};
    static const GLfloat ACROSS[4] = {1.0f / WINDOW_REPEAT, 0.0f, 0.0f, 0.0f};
    static const GLfloat BLACK[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, windowRows);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, ALONG);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, ACROSS);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -4.0f);
    glFogfv(GL_FOG_COLOR, BLACK);
}

void StopWindowRows(const GLfloat haze[4])
{
    glFogfv(GL_FOG_COLOR, haze);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_2D);
}

// The mothership's windows, and every ship's engines, running lights and trails.
void DrawLights(const xodk::math::Matrix4 &view, double seconds, const GLfloat haze[4])
{
    glows.clear();
    UseWindowRows();
    for (int object = 1; object < playback.ObjectCount(); object++) {
        int shape = flightScene.shapeOfObject[static_cast<size_t>(object)];
        if (shape < 0 || !playback.Visible(object))
            continue;
        xodk::math::Matrix4 model = playback.Transform(object);
        const ShapeMeshes &shapeMeshes = meshes[static_cast<size_t>(shape)];
        if (shapeMeshes.shining.count > 0) {
            glLoadMatrixf(xodk::math::Multiply(view, model).Data());
            glFrontFace(Determinant(model) < 0.0f ? GL_CW : GL_CCW);
            scene::DrawMesh(shapeMeshes.shining);
            render::CountDraw(shapeMeshes.shining.count / 3);
            glFrontFace(GL_CCW);
        }
        for (const ShapeLight &light : shapeLights) {
            if (light.shape != shape)
                continue;
            float on = 1.0f;
            if (light.blink >= 0.0f) {
                double phase = seconds + light.blink;
                on = phase - std::floor(phase) < 0.12 ? 1.0f : 0.0f;
            }
            // The glow keeps a visible size however far the ship is: never under a 600th of its distance.
            Vector3 world = xodk::math::TransformPoint(model, light.point);
            float scale = std::cbrt(std::fabs(Determinant(model)));
            Vector3 eyePoint = xodk::math::TransformPoint(view, world);
            float size = std::max(light.size * scale, xodk::math::Length(eyePoint) / 600.0f);
            float flicker = 0.9f + 0.1f * std::sin(static_cast<float>(seconds) * 31.0f + light.point.x);
            float core = CappedSize(size, world, view, CORE_SHARE);
            float halo = CappedSize(size * 2.5f, world, view, HALO_SHARE);
            glows.push_back(scene::Glow{world, core, light.colour.x * flicker, light.colour.y * flicker, light.colour.z * flicker, on, 0.0f});
            glows.push_back(scene::Glow{world, halo, light.colour.x, light.colour.y, light.colour.z, on * 0.12f, 0.0f});
            if (light.blink < 0.0f && flightScene.shapes[static_cast<size_t>(shape)].name != "Sippi")
                AddTrail(object, world, size * 0.7f, seconds, view);
        }
    }
    StopWindowRows(haze);
    glLoadMatrixf(view.Data());
    scene::DrawGlows(glows, view, glowTexture, true, 0.6f);
}

void DrawShips(double seconds)
{
    const xodk::math::Matrix4 view = playback.Transform(0);
    xodk::math::Matrix4 camera = xodk::math::Invert(view);
    Vector3 eye{camera.columns[3].x, camera.columns[3].y, camera.columns[3].z};
    scene::LoadScreenProjection(playback.HorizontalTangent(), 300.0f, 3000000.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glShadeModel(GL_SMOOTH);
    glDisable(GL_LIGHTING);
    // Far ships fade into the horizon's haze, only once they are near it: the mothership keeps its metal while it is big.
    const GLfloat haze[4] = {0.16f, 0.05f, 0.13f, 1.0f};
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 200000.0f);
    glFogf(GL_FOG_END, 900000.0f);
    glFogfv(GL_FOG_COLOR, haze);
    DrawHulls(view, eye);
    DrawLights(view, seconds, haze);
    glDisable(GL_FOG);
}

}  // namespace

namespace parts {

void PrepareShipFlight()
{
    if (prepared)
        return;
    prepared = true;
    platingsMade = 0;
    demo::preparation::RunInBackground([] {
        for (int plating = 0; plating < 2; plating++)
            platingTexels[static_cast<size_t>(plating)] = scene::PaintSurfaceTexels(scene::Surface::HULL, PLATING_TINTS[plating], PlatingSize(plating));
        hullDetailTexels = scene::PaintHullDetailTexels();
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        for (int plating = 0; plating < 2; plating++) {
            platings[plating] = scene::UploadSurface(platingTexels[static_cast<size_t>(plating)]);
            platingTexels[static_cast<size_t>(plating)] = scene::SurfaceTexels{};
        }
        hullDetail = scene::UploadHullDetail(hullDetailTexels);
        hullDetailTexels = std::vector<uint8_t>();
        platingsMade = 3;
    });
}

void StartShipFlight()
{
    PrepareShipFlight();
    demo::preparation::Finish(preparedTicket);
    ready = scene::LoadVisuScene("U2A", flightScene);
    if (!ready) {
        xodk::debug::output::Print("U2A: the 1993 scene is missing\n");
        return;
    }
    playback.Start(flightScene);
    BuildMeshes();
    FindLights();
    glowTexture = scene::MakeGlowTexture(64);
    nightReflections = scene::MakeNightReflections();
    hullProgramsReady = scene::CreateHullPrograms();
    if (!hullProgramsReady)
        xodk::debug::output::Print("U2A: no hull program\n");
    trails.clear();
    if (!scene::CreateLightBloom())
        xodk::debug::output::Print("U2A: no bloom\n");
    parts::PrepareNightBackdrop();
}

void DrawShipFlight(const demo::PartTime &time)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    if (!ready) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }
    // No clear: the backdrop covers the screen, and the ships clear the depth they use.
    // The platings one a frame while the land waits; at once if the ships are due.
    MakeNextPlating();
    if (time.seconds > ANIMATION_START) {
        while (platingsMade < PLATING_STEPS)
            MakeNextPlating();
    }
    playback.SeekTo((time.seconds - ANIMATION_START) * demo::VGA_HZ + 1.0);
    // ALKU's backdrop: its clock counts from ALKU's start, the soundtrack's.
    // First small, for the bloom: its glow is laid on with the backdrop, and over the ships where they stand.
    scene::BeginBloomLight();
    parts::DrawNightBackdrop(time.seconds + U2A_START, false);
    DrawShips(time.seconds);
    scene::MakeBloomLight(0.45f, 0.9f);
    parts::DrawNightBackdrop(time.seconds + U2A_START, true);
    scene::AddBloomLight();
    DrawShips(time.seconds);
    scene::AddBloomLightWhereDrawn();
}

void StopShipFlight()
{
    prepared = false;
    // The backdrop and the bloom stay for PAM, which follows.
    for (ShapeMeshes &shapeMeshes : meshes) {
        scene::DeleteMesh(shapeMeshes.shining);
        glDeleteBuffers(1, &shapeMeshes.hull);
    }
    scene::DestroyHullPrograms();
    hullProgramsReady = false;
    meshes.clear();
    for (int plating = 0; plating < std::min(platingsMade, 2); plating++)
        scene::DeleteSurface(platings[plating]);
    glDeleteTextures(1, &hullDetail);
    glDeleteTextures(1, &windowRows);
    hullDetail = 0;
    windowRows = 0;
    platingsMade = 0;
    glDeleteTextures(1, &nightReflections);
    nightReflections = 0;
    trails.clear();
    glDeleteTextures(1, &glowTexture);
    glowTexture = 0;
    flightScene = scene::VisuScene{};
    ready = false;
}

}  // namespace parts
