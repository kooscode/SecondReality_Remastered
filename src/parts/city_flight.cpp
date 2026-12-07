// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// U2E remastered: the flight through the city. The 1993 part (PSI's U2E.C, the port's u2e.cpp) faded the picture
// before it to white, framed a white letterbox, and 4.0 seconds in cut to its VISU scene: the camera chasing a small
// ship between the blocks, over the trees and plazas and down the streets, one animation frame per two VGA frames, to
// the Future Crew name standing at the city's edge; when the stream ended (55.39 seconds in) it faded to white.
//
// Here the same scene, camera path and frames are lit late in a golden afternoon, the camera and what moves following
// smoothed curves through the 1993 poses at 60 frames a second (scene::SmoothedMotion). The whole city stands at once
// (the 1993 part showed only the blocks near the camera), each block built of real materials chosen by its 1993 colour:
// offices of concrete with framed windows, glass towers, brick houses, precast panels, gravel roofs with vents, stone
// plazas and streets with their markings; some windows lit from inside, the glass reflecting the sky. The ship is
// plated metal as on a film model, with glossy highlights and the sky in its plating. The trees stand where the 1993
// trees did: bark trunks and branches, crowns of leaf clusters (crossed octagons, alpha tested) lit by the sun and shading
// each other through the shadow map. The buildings and the ship are bump mapped (dot3 per pixel in the register
// combiners, scene/bumped_surfaces) with their procedural textures (scene/surface_textures), shadowed by the sun through
// a shadow map (EXT_framebuffer_object, a depth texture and ARB_shadow), hazed toward the horizon, with bloom; the name
// is polished chrome. The textures are drawn while the screen is white, before the city appears.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <vector>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/frame_statistics.hpp"
#include "render/text.hpp"
#include "scene/bloom.hpp"
#include "scene/bumped_surfaces.hpp"
#include "scene/glow_billboards.hpp"
#include "scene/screen_effects.hpp"
#include "scene/surface_textures.hpp"
#include "scene/visu_meshes.hpp"
#include "scene/visu_scene.hpp"

namespace {

using xodk::math::Matrix4;
using xodk::math::Vector3;

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;

// The 1993 timing, measured on the 1993 demo: the scene's first frame 4.0005 seconds in, the stream's end at 55.39
// seconds and the fade to white after it (16 VGA frames). The 1993 part faded JPLOGO's last frame to white over its
// first 33 VGA frames; here JPLOGO ends in that white itself (its last strike's flash), and this part starts on it.
constexpr double ANIMATION_START = 4.0005;
constexpr double ANIMATION_END = 55.39;
constexpr double CLOSING_FADE_SECONDS = 16.0 / demo::VGA_HZ;
// The remaster lets the city appear out of the white over this long, eased at both ends, rather than cutting to it.
constexpr double APPEAR_SECONDS = 0.9;

scene::VisuScene city;
scene::VisuPlayback playback;
scene::SmoothedMotion motion;  // the camera's and the moving objects' paths, smoothed
bool ready = false;
bool nameShown = false;  // the Future Crew name is in the 1993 scene at this frame
bool warmedUp = false;   // a frame of the city has been drawn (under the white)

// The least memory free so far in the part, in KB, for the debug output.
size_t lowestFree = 0;

// Prints the memory free after a stage of the part's start, and the least so far.
void NoteMemory(const char *stage)
{
    size_t free = xodk::runtime::memory::GetAvailableMemoryBytes() / 1024;
    if (lowestFree == 0 || free < lowestFree)
        lowestFree = free;
    xodk::debug::output::Print("U2E memory: %s, %u KB free (least %u KB)\n", stage, static_cast<unsigned>(free), static_cast<unsigned>(lowestFree));
}

// --- Light and sky

// Toward the sun, low in the late afternoon; its light, the sky's from above and the ground's from below.
const Vector3 SUN = xodk::math::Normalize(Vector3{-0.62f, 0.52f, 0.5f});
constexpr Vector3 SUN_LIGHT = {0.86f, 0.76f, 0.6f};
constexpr Vector3 SKY_LIGHT = {0.44f, 0.5f, 0.62f};
constexpr Vector3 GROUND_LIGHT = {0.3f, 0.25f, 0.2f};
constexpr Vector3 ZENITH = {0.2f, 0.36f, 0.66f};
constexpr Vector3 COOL_HORIZON = {0.68f, 0.72f, 0.8f};
constexpr Vector3 WARM_HORIZON = {1.0f, 0.74f, 0.48f};
constexpr Vector3 GROUND_HAZE = {0.2f, 0.18f, 0.17f};
constexpr GLfloat HAZE[4] = {0.78f, 0.7f, 0.62f, 1.0f};
constexpr float HAZE_START = 18000.0f;
constexpr float HAZE_END = 170000.0f;

Vector3 Mix(Vector3 a, Vector3 b, float share)
{
    return a + (b - a) * share;
}

// The sky's colour looking along direction: deep blue overhead, the horizon warm toward the sun and cool away from
// it, a glow round the sun, the hazy ground below the horizon.
Vector3 SkyColour(Vector3 direction)
{
    Vector3 level = xodk::math::Normalize(Vector3{direction.x, direction.y, 0.0001f});
    Vector3 sunLevel = xodk::math::Normalize(Vector3{SUN.x, SUN.y, 0.0f});
    float towardSun = std::max(xodk::math::Dot(level, sunLevel), 0.0f);
    Vector3 horizon = Mix(COOL_HORIZON, WARM_HORIZON, towardSun * towardSun);
    float height = direction.z;
    Vector3 colour;
    if (height >= 0.0f)
        colour = Mix(horizon, ZENITH, std::pow(height, 0.55f));
    else
        colour = Mix(horizon, GROUND_HAZE, std::min(-height * 4.0f, 1.0f));
    float sunAngle = std::max(xodk::math::Dot(direction, SUN), 0.0f);
    float glow = 0.55f * std::pow(sunAngle, 24.0f) + 0.25f * std::pow(sunAngle, 4.0f) * std::max(1.0f - std::fabs(height) * 2.0f, 0.0f);
    colour = colour + SUN_LIGHT * glow;
    return Vector3{std::min(colour.x, 1.0f), std::min(colour.y, 1.0f), std::min(colour.z, 1.0f)};
}

// The sky as a cube map, for the sky itself and the reflections in the glass and the chrome.
constexpr int SKY_SIZE = 128;
GLuint skyTexture = 0;

void BuildSkyTexture()
{
    std::vector<uint8_t> texels(SKY_SIZE * SKY_SIZE * 4);
    glGenTextures(1, &skyTexture);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyTexture);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    for (int face = 0; face < 6; face++) {
        for (int y = 0; y < SKY_SIZE; y++) {
            for (int x = 0; x < SKY_SIZE; x++) {
                // The face's texel as a direction, as GL lays cube map faces out.
                float s = (static_cast<float>(x) + 0.5f) / SKY_SIZE * 2.0f - 1.0f;
                float t = (static_cast<float>(y) + 0.5f) / SKY_SIZE * 2.0f - 1.0f;
                const Vector3 directions[6] = {{1.0f, -t, -s}, {-1.0f, -t, s}, {s, 1.0f, t}, {s, -1.0f, -t}, {s, -t, 1.0f}, {-s, -t, -1.0f}};
                Vector3 colour = SkyColour(xodk::math::Normalize(directions[face]));
                uint8_t *texel = &texels[static_cast<size_t>((y * SKY_SIZE + x) * 4)];
                texel[0] = static_cast<uint8_t>(colour.x * 255.0f);
                texel[1] = static_cast<uint8_t>(colour.y * 255.0f);
                texel[2] = static_cast<uint8_t>(colour.z * 255.0f);
                texel[3] = 255;
            }
        }
        glTexImage2D(static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), 0, GL_RGBA8, SKY_SIZE, SKY_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     texels.data());
    }
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
}

// --- Looks

// What each surface of the city is made of.
enum class Look : uint8_t {
    OFFICE,
    GLASS_TOWER,
    BRICK,
    CONCRETE,
    METAL,
    BARK,
    ROOF,
    PAVING,
    ASPHALT,
    HULL,
    CHROME,
    ROAD_PAINT,
};

constexpr int LOOKS = 12;

// A look's surface and tint, the units its texture repeats over, and how much of the sky its glass reflects.
struct LookStyle {
    scene::Surface surface;
    Vector3 tint;
    float size;
    float reflection;
};

constexpr std::array<LookStyle, LOOKS> STYLES = {
    LookStyle{scene::Surface::OFFICE, {0.8f, 0.81f, 0.76f}, 2800.0f, 0.45f},
    LookStyle{scene::Surface::GLASS_TOWER, {0.72f, 0.86f, 1.0f}, 3000.0f, 0.62f},
    LookStyle{scene::Surface::BRICK, {0.74f, 0.4f, 0.3f}, 2800.0f, 0.35f},
    LookStyle{scene::Surface::CONCRETE, {0.8f, 0.79f, 0.82f}, 2800.0f, 0.45f},
    LookStyle{scene::Surface::METAL, {0.56f, 0.58f, 0.62f}, 1200.0f, 0.0f},
    LookStyle{scene::Surface::BARK, {0.34f, 0.31f, 0.28f}, 260.0f, 0.0f},
    LookStyle{scene::Surface::ROOF, {0.58f, 0.56f, 0.53f}, 3000.0f, 0.0f},
    LookStyle{scene::Surface::PAVING, {0.88f, 0.84f, 0.76f}, 1500.0f, 0.0f},
    LookStyle{scene::Surface::ASPHALT, {0.27f, 0.27f, 0.28f}, 6000.0f, 0.0f},
    LookStyle{scene::Surface::HULL, {0.55f, 0.57f, 0.6f}, 900.0f, 0.0f},
    LookStyle{scene::Surface::CHROME, {1.0f, 1.0f, 1.0f}, 2000.0f, 0.95f},
    LookStyle{scene::Surface::ROAD_PAINT, {0.86f, 0.85f, 0.78f}, 400.0f, 0.0f},
};

// The surfaces' textures and then the trees' leaves (MAKE_STEPS in all): painted and compressed ahead, through JPLOGO,
// by the preparation's worker (demo/preparation.hpp), and made textures one a frame while the screen is white.
std::array<scene::SurfaceTextures, LOOKS> surfaces;
int surfacesMade = 0;
GLuint leafTexture = 0;
std::array<scene::SurfaceTexels, LOOKS> surfaceTexels;
render::CompressedTexels leafTexels;
bool surfacesQueued = false;
demo::preparation::Ticket surfacesTicket = 0;  // the painting's step

constexpr int MAKE_STEPS = LOOKS + 1;

void PaintSurfaces()
{
    if (surfacesQueued)
        return;
    surfacesQueued = true;
    surfacesTicket = demo::preparation::RunInBackground([] {
        for (size_t look = 0; look < static_cast<size_t>(LOOKS); look++)
            surfaceTexels[look] = scene::PaintSurfaceTexels(STYLES[look].surface, STYLES[look].tint);
        leafTexels = scene::PaintLeafTexels();
    });
}

void MakeNextSurface()
{
    if (surfacesMade >= MAKE_STEPS)
        return;
    demo::preparation::Finish(surfacesTicket);
    auto look = static_cast<size_t>(surfacesMade);
    if (surfacesMade == LOOKS) {
        leafTexture = scene::UploadLeafTexture(leafTexels);
        leafTexels = render::CompressedTexels{};
    } else {
        surfaces[look] = scene::UploadSurface(surfaceTexels[look]);
        surfaceTexels[look] = scene::SurfaceTexels{};
    }
    surfacesMade++;
    if (surfacesMade == MAKE_STEPS) {
        surfacesQueued = false;
        NoteMemory("surfaces made");
    }
}

// A corner left out (the 1993 window panes standing in front of a wall: the textures have windows of their own) or
// shining on its own (the ship's engine), else its look.
constexpr int LEFT_OUT = -1;
constexpr int SHINING = -2;

// The Future Crew name, and the flat slab standing at its near end that the camera meets first.
bool IsName(const scene::VisuShape &shape)
{
    return shape.name == "logo" || shape.name == "fcirto";
}

bool IsTree(const scene::VisuShape &shape)
{
    return shape.name.starts_with("Tree");
}

// The look of a triangle of shape by its first corner and its face's normal (in the world): by what the shape is, and
// for buildings by facing (roofs, undersides) and by the 1993 colour of its walls.
int LookOf(const scene::VisuShape &shape, const scene::VisuCorner &corner, Vector3 face)
{
    if (corner.colour == 160)
        return SHINING;
    if (shape.name[0] == '_')
        return static_cast<int>(Look::PAVING);
    // The slab by the name is a wall of the city's precast panels; alone and flat, chrome would show only grey sky.
    if (shape.name == "fcirto")
        return static_cast<int>(Look::CONCRETE);
    if (IsName(shape))
        return static_cast<int>(Look::CHROME);
    // The 1993 lit windows standing a little in front of some walls (twelve panes a cluster): the walls' textures
    // have windows of their own.
    if (shape.name == "fcirto01")
        return LEFT_OUT;
    if (shape.name == "s01" || shape.name == "Car02")
        return static_cast<int>(Look::HULL);
    // The trees are built apart (AddTree).
    if (IsTree(shape))
        return LEFT_OUT;
    if (face.z > 0.7f)
        return static_cast<int>(Look::ROOF);
    if (face.z < -0.7f)
        return static_cast<int>(Look::METAL);
    switch (corner.colour) {
    case 64:
        return static_cast<int>(Look::OFFICE);
    case 96:
        return static_cast<int>(Look::GLASS_TOWER);
    case 128:
        return static_cast<int>(Look::BRICK);
    case 16:
    case 192:
        return static_cast<int>(Look::CONCRETE);
    case 0:
        // The 1993 dark boxes on the walls: bay windows of dark glass.
        return static_cast<int>(Look::GLASS_TOWER);
    default:
        return static_cast<int>(Look::METAL);
    }
}

// The sky's light on a corner (the land's from below): walls see less of it toward their feet.
Vector3 SkyLightOn(Vector3 position, Vector3 normal)
{
    Vector3 sky = Mix(GROUND_LIGHT, SKY_LIGHT, 0.5f + 0.5f * normal.z);
    float open = normal.z > 0.7f ? 1.0f : 0.62f + 0.38f * std::clamp(position.z / 2500.0f, 0.0f, 1.0f);
    return sky * open;
}

// --- Framing the shapes

// A shape's triangles framed for their textures, sorted by look, in the space of the matrix they were framed through,
// and its shining triangles' corners.
struct FramedShape {
    std::array<std::vector<scene::FramedCorner>, LOOKS> byLook;
    std::vector<Vector3> shining;
    Vector3 wingTips[2];  // a hull's farthest corners each way across, for its running lights
};

FramedShape FrameShape(const scene::VisuShape &shape, const Matrix4 &model, float lift)
{
    FramedShape framed;
    framed.wingTips[0] = Vector3{1e30f, 0.0f, 0.0f};
    framed.wingTips[1] = Vector3{-1e30f, 0.0f, 0.0f};
    for (size_t first = 0; first + 2 < shape.corners.size(); first += 3) {
        Vector3 positions[3];
        Vector3 normals[3];
        for (size_t index = 0; index < 3; index++) {
            const scene::VisuCorner &corner = shape.corners[first + index];
            positions[index] = xodk::math::TransformPoint(model, Vector3{corner.position[0], corner.position[1], corner.position[2]});
            positions[index].z += lift;
            xodk::math::Vector4 turned = xodk::math::Transform(model, xodk::math::Vector4{corner.normal[0], corner.normal[1], corner.normal[2], 0.0f});
            normals[index] = xodk::math::Normalize(Vector3{turned.x, turned.y, turned.z});
        }
        Vector3 face = xodk::math::Normalize(xodk::math::Cross(positions[1] - positions[0], positions[2] - positions[0]));
        int look = LookOf(shape, shape.corners[first], face);
        if (look == LEFT_OUT)
            continue;
        if (look == SHINING) {
            framed.shining.insert(framed.shining.end(), positions, positions + 3);
            continue;
        }
        for (const Vector3 &position : positions) {
            if (position.x < framed.wingTips[0].x)
                framed.wingTips[0] = position;
            if (position.x > framed.wingTips[1].x)
                framed.wingTips[1] = position;
        }
        scene::FramedCorner corners[3];
        scene::FrameTriangle(positions, normals, STYLES[static_cast<size_t>(look)].size, corners);
        framed.byLook[static_cast<size_t>(look)].insert(framed.byLook[static_cast<size_t>(look)].end(), corners, corners + 3);
    }
    return framed;
}

// --- Trees

// A corner of a leaf cluster's octagon: its colours the sun's light on it (before the shadow) and the sky's.
struct LeafVertex {
    float position[3];
    float coordinates[2];
    uint8_t sun[4];
    float sky[3];  // floats: three bytes of secondary colour would be copied and converted at every draw
};

constexpr int LEAF_CLUSTERS = 64;  // a crown's

// A tree's crown, for culling and for drawing the nearest first, and where its leaves' indices are.
struct Tree {
    Vector3 middle;
    float reach;      // the crown's farthest from its middle
    size_t first;     // its first index in leafIndices
    GLsizei count;    // its indices
    GLuint lowest;    // its vertices' range
    GLuint highest;
};

constexpr int TRUNK_SIDES = 10;
constexpr int BRANCH_SIDES = 6;
constexpr int BRANCHES = 6;

std::vector<Tree> trees;
std::vector<uint16_t> leafIndices;
GLuint leafBuffer = 0;

// A leaf cluster's outline on each of its three crossed planes, in half sizes: the octagon round the leaves (they stay
// within 0.94 of the middle), a sixth less to fill than the square, whose corners are empty.
constexpr float OCTAGON_CUT = 0.4142f;
constexpr std::array<std::array<float, 2>, 8> CLUSTER_OUTLINE = {{{-OCTAGON_CUT, -1.0f},
                                                                  {OCTAGON_CUT, -1.0f},
                                                                  {1.0f, -OCTAGON_CUT},
                                                                  {1.0f, OCTAGON_CUT},
                                                                  {OCTAGON_CUT, 1.0f},
                                                                  {-OCTAGON_CUT, 1.0f},
                                                                  {-1.0f, OCTAGON_CUT},
                                                                  {-1.0f, -OCTAGON_CUT}}};

uint8_t LightByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// A random unit vector from the hash of a and b.
Vector3 RandomDirection(uint32_t a, uint32_t b)
{
    float up = 2.0f * scene::Random(a, b, 601u) - 1.0f;
    float around = 6.2832f * scene::Random(a, b, 602u);
    float level = std::sqrt(1.0f - up * up);
    return Vector3{level * std::cos(around), level * std::sin(around), up};
}

// A limb from from to to, round (sides faces), radius tapering from fromRadius to toRadius, in bark: s around it (whole
// repeats, so the bark meets itself), t along it.
void AddLimb(Vector3 from, Vector3 to, float fromRadius, float toRadius, int sides, std::vector<scene::BumpedVertex> &bark)
{
    Vector3 axis = xodk::math::Normalize(to - from);
    Vector3 side = xodk::math::Normalize(xodk::math::Cross(axis, std::fabs(axis.z) < 0.9f ? Vector3{0.0f, 0.0f, 1.0f} : Vector3{1.0f, 0.0f, 0.0f}));
    Vector3 other = xodk::math::Cross(axis, side);
    float size = STYLES[static_cast<size_t>(Look::BARK)].size;
    float repeats = std::max(1.0f, std::round(6.2832f * fromRadius / size));
    Matrix4 identity = xodk::math::MakeIdentity();
    auto corner = [&](int step, bool top) {
        float angle = 6.2832f * static_cast<float>(step) / static_cast<float>(sides);
        Vector3 out = side * std::cos(angle) + other * std::sin(angle);
        scene::FramedCorner framed;
        framed.position = (top ? to : from) + out * (top ? toRadius : fromRadius);
        framed.normal = out;
        framed.tangent = other * std::cos(angle) - side * std::sin(angle);
        framed.bitangent = axis;
        framed.coordinates[0] = repeats * static_cast<float>(step) / static_cast<float>(sides);
        framed.coordinates[1] = xodk::math::Dot(framed.position, axis) / size;
        return scene::LightFacadeCorner(framed, identity, SUN, SkyLightOn(framed.position, out));
    };
    for (int step = 0; step < sides; step++) {
        scene::BumpedVertex quad[4] = {corner(step, false), corner(step + 1, false), corner(step + 1, true), corner(step, true)};
        for (int index : {0, 1, 2, 0, 2, 3})
            bark.push_back(quad[index]);
    }
}

// A tree where a 1993 tree stands (shape through model): a trunk and branches of bark up into a crown of leaf
// clusters filling the 1993 crown (its colour 32 polygons), each cluster three crossed octagons of one of the leaf
// texture's four clusters; the leaves lit from the crown's middle outward, darker inside it, wrapped round so the side
// away from the sun is not black.
void AddTree(const scene::VisuShape &shape, const Matrix4 &model, std::vector<scene::BumpedVertex> &bark, std::vector<LeafVertex> &leaves)
{
    Vector3 lowest[2] = {{1e30f, 1e30f, 1e30f}, {1e30f, 1e30f, 1e30f}};
    Vector3 highest[2] = {{-1e30f, -1e30f, -1e30f}, {-1e30f, -1e30f, -1e30f}};
    for (const scene::VisuCorner &corner : shape.corners) {
        Vector3 world = xodk::math::TransformPoint(model, Vector3{corner.position[0], corner.position[1], corner.position[2]});
        int part = corner.colour == 32 ? 1 : 0;
        lowest[part] = Vector3{std::min(lowest[part].x, world.x), std::min(lowest[part].y, world.y), std::min(lowest[part].z, world.z)};
        highest[part] = Vector3{std::max(highest[part].x, world.x), std::max(highest[part].y, world.y), std::max(highest[part].z, world.z)};
    }
    Vector3 middle = (lowest[1] + highest[1]) * 0.5f;
    Vector3 radii = (highest[1] - lowest[1]) * 0.5f;
    Vector3 base{(lowest[0].x + highest[0].x) * 0.5f, (lowest[0].y + highest[0].y) * 0.5f, lowest[0].z};
    auto seed = static_cast<uint32_t>(std::fabs(base.x) + std::fabs(base.y));
    Vector3 top{middle.x, middle.y, middle.z + radii.z * 0.3f};
    AddLimb(base, top, 46.0f, 22.0f, TRUNK_SIDES, bark);
    for (int branch = 0; branch < BRANCHES; branch++) {
        auto number = static_cast<uint32_t>(branch);
        float height = 0.55f + 0.3f * scene::Random(number, seed, 603u);
        Vector3 from = base + (top - base) * height;
        float angle = 6.2832f * (static_cast<float>(branch) + 0.6f * scene::Random(number, seed, 604u)) / BRANCHES;
        Vector3 to{middle.x + std::cos(angle) * radii.x * 0.45f, middle.y + std::sin(angle) * radii.y * 0.45f,
                   middle.z + radii.z * (0.4f * scene::Random(number, seed, 605u) - 0.1f)};
        AddLimb(from, to, 20.0f, 7.0f, BRANCH_SIDES, bark);
    }
    float reach = std::max({radii.x, radii.y, radii.z});
    float clusterSize = 0.34f * (radii.x + radii.y + radii.z) / 3.0f;
    Tree tree{middle, reach + clusterSize, leafIndices.size(), 0, static_cast<GLuint>(leaves.size()), 0};
    for (int cluster = 0; cluster < LEAF_CLUSTERS; cluster++) {
        auto number = static_cast<uint32_t>(cluster);
        Vector3 direction = RandomDirection(number, seed);
        // Mostly toward the crown's surface, where the leaves show; the bottom flatter.
        float depth = 0.45f + 0.55f * std::sqrt(scene::Random(number, seed, 606u));
        direction.z = std::max(direction.z, -0.6f);
        Vector3 centre = middle + Vector3{direction.x * radii.x, direction.y * radii.y, direction.z * radii.z} * depth;
        Vector3 outward = xodk::math::Normalize(direction * depth + Vector3{0.0f, 0.0f, 0.25f});
        float half = clusterSize * (0.8f + 0.4f * scene::Random(number, seed, 607u));
        int cell = static_cast<int>(scene::Random(number, seed, 608u) * 4.0f) % 4;
        float cellS = 0.5f * static_cast<float>(cell % 2);
        float cellT = 0.5f * static_cast<float>(cell / 2);
        // Three crossed octagons, square to each other, turned at random.
        Vector3 axes[3];
        axes[0] = RandomDirection(number, seed + 1u);
        axes[1] = xodk::math::Normalize(xodk::math::Cross(axes[0], RandomDirection(number, seed + 2u)));
        axes[2] = xodk::math::Cross(axes[0], axes[1]);
        for (int plane = 0; plane < 3; plane++) {
            Vector3 across = axes[plane];
            Vector3 up = axes[(plane + 1) % 3];
            auto first = static_cast<uint16_t>(leaves.size());
            for (const auto &corner : CLUSTER_OUTLINE) {
                Vector3 offset = across * (corner[0] * half) + up * (corner[1] * half);
                Vector3 position = centre + offset;
                Vector3 normal = xodk::math::Normalize(outward + xodk::math::Normalize(offset) * 0.45f);
                float sun = std::clamp((xodk::math::Dot(normal, SUN) + 0.4f) / 1.4f, 0.0f, 1.0f) * (0.7f + 0.3f * depth);
                Vector3 sky = Mix(GROUND_LIGHT, SKY_LIGHT, 0.5f + 0.5f * normal.z) * (0.55f + 0.45f * depth);
                LeafVertex vertex;
                vertex.position[0] = position.x;
                vertex.position[1] = position.y;
                vertex.position[2] = position.z;
                vertex.coordinates[0] = cellS + 0.5f * (corner[0] * 0.5f + 0.5f);
                vertex.coordinates[1] = cellT + 0.5f * (corner[1] * 0.5f + 0.5f);
                vertex.sun[0] = LightByte(SUN_LIGHT.x * sun);
                vertex.sun[1] = LightByte(SUN_LIGHT.y * sun);
                vertex.sun[2] = LightByte(SUN_LIGHT.z * sun);
                vertex.sun[3] = 255;
                vertex.sky[0] = std::clamp(sky.x, 0.0f, 1.0f);
                vertex.sky[1] = std::clamp(sky.y, 0.0f, 1.0f);
                vertex.sky[2] = std::clamp(sky.z, 0.0f, 1.0f);
                leaves.push_back(vertex);
            }
            for (int corner = 1; corner + 1 < static_cast<int>(CLUSTER_OUTLINE.size()); corner++) {
                for (int index : {0, corner, corner + 1})
                    leafIndices.push_back(static_cast<uint16_t>(first + index));
            }
        }
    }
    if (leaves.size() > 0xFFFF)
        xodk::debug::output::Print("U2E: too many leaves for 16-bit indices\n");
    tree.count = static_cast<GLsizei>(leafIndices.size() - tree.first);
    tree.highest = static_cast<GLuint>(leaves.size() - 1);
    trees.push_back(tree);
}

void UploadLeaves(const std::vector<LeafVertex> &leaves)
{
    if (leaves.empty())
        return;
    glGenBuffers(1, &leafBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, leafBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(leaves.size() * sizeof(LeafVertex)), leaves.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// The leaves' arrays from their buffer: positions, and the coordinates on unit (the leaf texture's), and for the
// lit pass their colours.
void UseLeafArrays(GLenum unit, bool lit)
{
    glBindBuffer(GL_ARRAY_BUFFER, leafBuffer);
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(LeafVertex), reinterpret_cast<const void *>(offsetof(LeafVertex, position)));
    glClientActiveTexture(unit);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2, GL_FLOAT, sizeof(LeafVertex), reinterpret_cast<const void *>(offsetof(LeafVertex, coordinates)));
    glClientActiveTexture(GL_TEXTURE0);
    if (lit) {
        glEnableClientState(GL_COLOR_ARRAY);
        glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(LeafVertex), reinterpret_cast<const void *>(offsetof(LeafVertex, sun)));
        glSecondaryColorPointer(3, GL_FLOAT, sizeof(LeafVertex), reinterpret_cast<const void *>(offsetof(LeafVertex, sky)));
    }
}

void StopLeafArrays(GLenum unit)
{
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glClientActiveTexture(unit);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glClientActiveTexture(GL_TEXTURE0);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// The trees' leaves (their arrays in use), the nearest tree first so the farther ones' hidden leaves are not shaded;
// trees behind the eye or past the haze are left out.
void DrawLeaves(Vector3 eye, Vector3 forward)
{
    std::array<std::pair<float, size_t>, 16> order;
    size_t shown = 0;
    for (size_t index = 0; index < trees.size() && shown < order.size(); index++) {
        Vector3 toward = trees[index].middle - eye;
        float distance = xodk::math::Length(toward);
        if (xodk::math::Dot(toward, forward) < -trees[index].reach || distance > HAZE_END + trees[index].reach)
            continue;
        order[shown++] = {distance, index};
    }
    std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(shown));
    for (size_t entry = 0; entry < shown; entry++) {
        const Tree &tree = trees[order[entry].second];
        glDrawRangeElements(GL_TRIANGLES, tree.lowest, tree.highest, tree.count, GL_UNSIGNED_SHORT, leafIndices.data() + tree.first);
        render::CountDraw(tree.count / 3);
    }
}

// --- The still city

// The 1993 plazas' grid: blocks 6000 units apart, the first street beside the one from (-19992, -20983).
constexpr float BLOCK = 6000.0f;
constexpr float STREET_X = -19992.0f;
constexpr float STREET_Y = -20983.0f;

// The ground's extent: the blocks from FIRST_COLUMN and FIRST_ROW, BLOCKS each way (beyond the haze's end).
constexpr int FIRST_COLUMN = -30;
constexpr int FIRST_ROW = -27;
constexpr int BLOCKS = 54;
constexpr float STREET_WIDTH = BLOCK / 6.0f;
constexpr float KERB = 60.0f;  // the asphalt showing between a street and the paving of its blocks

// The city is cut into square cells CELL units across over the ground, so that cells out of view are not drawn, and
// cells the shadow map does not reach are drawn without its lookup (nothing is shadowed there; the lookup at every
// pixel of the streets and blocks out to the haze cost the 1.6 several milliseconds a frame).
constexpr float CELL = 24000.0f;
constexpr int CELLS_ACROSS = 14;
constexpr int CELL_COUNT = CELLS_ACROSS * CELLS_ACROSS;

// What each cell holds, of every look.
struct CellBounds {
    Vector3 lowest{1e30f, 1e30f, 1e30f};
    Vector3 highest{-1e30f, -1e30f, -1e30f};
};

std::array<CellBounds, CELL_COUNT> cellBounds;
// This frame: the cells in view, and those the shadow map reaches.
std::array<bool, CELL_COUNT> cellShown;
std::array<bool, CELL_COUNT> cellShadowed;

// A buffer object of bumped triangles, cell by cell: cell c's corners from starts[c] up to starts[c + 1].
struct CityBatch {
    GLuint buffer = 0;
    GLsizei count = 0;
    std::array<GLint, CELL_COUNT + 1> starts{};
};

std::array<CityBatch, LOOKS> stillCity;
std::array<CityBatch, LOOKS> nameBatch;  // the Future Crew name, drawn while the 1993 scene shows it

// Objects that never move once shown (most of the city) are drawn always; those that do (the ship, the cars, a
// block that slides into a shot) each frame from the stream.
std::vector<bool> objectMoves;
std::vector<int> nameObjects;  // objects of the name's shapes

// The cell a point of the ground lies over (the ground's edge cells take what lies beyond it).
int CellOf(Vector3 point)
{
    constexpr float LOW_X = STREET_X + FIRST_COLUMN * BLOCK;
    constexpr float LOW_Y = STREET_Y + FIRST_ROW * BLOCK;
    int column = std::clamp(static_cast<int>(std::floor((point.x - LOW_X) / CELL)), 0, CELLS_ACROSS - 1);
    int row = std::clamp(static_cast<int>(std::floor((point.y - LOW_Y) / CELL)), 0, CELLS_ACROSS - 1);
    return row * CELLS_ACROSS + column;
}

// Uploads the triangles sorted by the cell of their middle, and widens the cells' bounds to hold them.
CityBatch Upload(const std::vector<scene::BumpedVertex> &vertices)
{
    CityBatch batch;
    if (vertices.empty())
        return batch;
    size_t triangles = vertices.size() / 3;
    std::vector<int> cells(triangles);
    std::array<GLint, CELL_COUNT + 1> counts{};
    for (size_t triangle = 0; triangle < triangles; triangle++) {
        Vector3 middle{0.0f, 0.0f, 0.0f};
        for (size_t corner = 0; corner < 3; corner++) {
            const float *position = vertices[triangle * 3 + corner].position;
            middle = middle + Vector3{position[0], position[1], position[2]} / 3.0f;
        }
        cells[triangle] = CellOf(middle);
        counts[static_cast<size_t>(cells[triangle]) + 1] += 3;
    }
    for (size_t cell = 0; cell < CELL_COUNT; cell++)
        counts[cell + 1] += counts[cell];
    batch.starts = counts;
    std::vector<scene::BumpedVertex> sorted(vertices.size());
    for (size_t triangle = 0; triangle < triangles; triangle++) {
        auto cell = static_cast<size_t>(cells[triangle]);
        CellBounds &bounds = cellBounds[cell];
        for (size_t corner = 0; corner < 3; corner++) {
            const scene::BumpedVertex &vertex = vertices[triangle * 3 + corner];
            sorted[static_cast<size_t>(counts[cell]++)] = vertex;
            for (int axis = 0; axis < 3; axis++) {
                float value = vertex.position[axis];
                float *lowest = axis == 0 ? &bounds.lowest.x : axis == 1 ? &bounds.lowest.y : &bounds.lowest.z;
                float *highest = axis == 0 ? &bounds.highest.x : axis == 1 ? &bounds.highest.y : &bounds.highest.z;
                *lowest = std::min(*lowest, value);
                *highest = std::max(*highest, value);
            }
        }
    }
    glGenBuffers(1, &batch.buffer);
    glBindBuffer(GL_ARRAY_BUFFER, batch.buffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sorted.size() * sizeof(scene::BumpedVertex)), sorted.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    batch.count = static_cast<GLsizei>(sorted.size());
    return batch;
}

// --- The ground

// A rectangle of the ground seen from above.
struct Area {
    float x0;
    float y0;
    float x1;
    float y1;
};

// Whether a and b, b grown by margin each way, overlap.
bool Overlaps(const Area &a, const Area &b, float margin)
{
    return a.x0 < b.x1 + margin && b.x0 - margin < a.x1 && a.y0 < b.y1 + margin && b.y0 - margin < a.y1;
}

// The ground's extent: the blocks the generated streets run between.
constexpr Area GROUND{STREET_X + FIRST_COLUMN * BLOCK, STREET_Y + FIRST_ROW * BLOCK, STREET_X + (FIRST_COLUMN + BLOCKS) * BLOCK,
                      STREET_Y + (FIRST_ROW + BLOCKS) * BLOCK};

// How far apart (at most) two 1993 plazas stand across a street between them, and how much of their edges must face
// each other for it to be one.
constexpr float STREET_GAP_LEAST = 400.0f;
constexpr float STREET_GAP_MOST = 1800.0f;
constexpr float STREET_FACING = 1000.0f;

// The markings: a strip PAINT_WIDTH wide down the middle of each street, a little over the asphalt, its texture a dash
// and a gap every ROAD_PAINT size along it.
constexpr float PAINT_WIDTH = 60.0f;
constexpr float PAINT_HEIGHT = 3.0f;

// A level quad of the ground from (x0, y0) to (x1, y1) at height, its texture repeating every size units from the
// world's origin (so neighbouring quads meet without a seam), lit, onto vertices.
void AddLevelQuad(float x0, float y0, float x1, float y1, float height, float size, std::vector<scene::BumpedVertex> &vertices)
{
    Vector3 up{0.0f, 0.0f, 1.0f};
    Matrix4 identity = xodk::math::MakeIdentity();
    const Vector3 points[6] = {{x0, y0, height}, {x1, y0, height}, {x1, y1, height}, {x0, y0, height}, {x1, y1, height}, {x0, y1, height}};
    for (const Vector3 &point : points) {
        scene::FramedCorner corner{point, up, Vector3{1.0f, 0.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f}, {point.x / size, point.y / size}};
        vertices.push_back(scene::LightFacadeCorner(corner, identity, SUN, SkyLightOn(point, up)));
    }
}

// The middle line of a street from from to to along y (across true) or along x, at middle the other way: one strip,
// its dashes placed by their distance from the world's origin, so the lines of streets meeting end to end run on
// without a break.
void AddMiddleLine(float from, float to, float middle, bool across, std::vector<scene::BumpedVertex> &vertices)
{
    if (to <= from)
        return;
    float size = STYLES[static_cast<size_t>(Look::ROAD_PAINT)].size;
    Vector3 up{0.0f, 0.0f, 1.0f};
    Vector3 along = across ? Vector3{0.0f, 1.0f, 0.0f} : Vector3{1.0f, 0.0f, 0.0f};
    Vector3 side = xodk::math::Cross(up, along);
    Matrix4 identity = xodk::math::MakeIdentity();
    float half = PAINT_WIDTH / 2.0f;
    // Corners: (distance along, offset across), counter-clockwise from above.
    const float corners[6][2] = {{from, -half}, {to, -half}, {to, half}, {from, -half}, {to, half}, {from, half}};
    for (const auto &corner : corners) {
        Vector3 point = along * corner[0] + side * corner[1] + (across ? Vector3{middle, 0.0f, PAINT_HEIGHT} : Vector3{0.0f, middle, PAINT_HEIGHT});
        scene::FramedCorner framed{point, up, along, side, {corner[0] / size, 0.5f + corner[1] / PAINT_WIDTH * 0.5f}};
        vertices.push_back(scene::LightFacadeCorner(framed, identity, SUN, SkyLightOn(point, up)));
    }
}

// The ground: asphalt, paving slabs and the streets' markings, fitted round the 1993 plazas (their triangles' bounds in
// plazas). Where they stand, the 1993 city lays out the streets, the gaps between its plazas, which are not on one grid
// (some plazas are turned a little): asphalt covers that whole area under them, unbroken, and the markings run down the
// middle of each gap. Round it, the city goes on as blocks of paving between a grid of streets lined up with the
// plazas, out past the haze. Asphalt and paving are laid only where they show: as one plane under the whole city every
// pixel of it was shaded under every slab.
void AddGround(const std::vector<Area> &plazas, std::vector<scene::BumpedVertex> &asphalt, std::vector<scene::BumpedVertex> &paving,
               std::vector<scene::BumpedVertex> &paint)
{
    float asphaltSize = STYLES[static_cast<size_t>(Look::ASPHALT)].size;
    // The 1993 city's area, wide enough round its plazas to take every block whose slab is left out near them.
    Area old{1e30f, 1e30f, -1e30f, -1e30f};
    for (const Area &plaza : plazas)
        old = Area{std::min(old.x0, plaza.x0), std::min(old.y0, plaza.y0), std::max(old.x1, plaza.x1), std::max(old.y1, plaza.y1)};
    constexpr float AROUND = STREET_GAP_MOST + BLOCK;
    old = Area{old.x0 - AROUND, old.y0 - AROUND, old.x1 + AROUND, old.y1 + AROUND};
    auto nearPlaza = [&](const Area &area, float margin) {
        return std::any_of(plazas.begin(), plazas.end(), [&](const Area &plaza) {
            return Overlaps(area, plaza, margin);
        });
    };
    // Asphalt under the 1993 city, a quad a block across so the haze shades it smoothly.
    for (float x = old.x0; x < old.x1; x += BLOCK) {
        for (float y = old.y0; y < old.y1; y += BLOCK)
            AddLevelQuad(x, y, std::min(x + BLOCK, old.x1), std::min(y + BLOCK, old.y1), 0.0f, asphaltSize, asphalt);
    }
    // The generated grid's streets round it: across (constant x) the whole block long, along (constant y) between the
    // streets across, each with its markings, except where the 1993 city's area takes over.
    auto outside = [&](float from, float to, float middle, bool across, auto &&add) {
        // The stretch from from to to, less the part inside the 1993 city's area.
        bool crosses = across ? middle > old.x0 && middle < old.x1 : middle > old.y0 && middle < old.y1;
        float low = across ? old.y0 : old.x0;
        float high = across ? old.y1 : old.x1;
        if (!crosses || to <= low || from >= high) {
            add(from, to);
            return;
        }
        if (from < low)
            add(from, low);
        if (to > high)
            add(high, to);
    };
    for (int line = 0; line <= BLOCKS; line++) {
        float across = STREET_X + static_cast<float>(FIRST_COLUMN + line) * BLOCK;
        float along = STREET_Y + static_cast<float>(FIRST_ROW + line) * BLOCK;
        for (int block = 0; block < BLOCKS; block++) {
            float y0 = STREET_Y + static_cast<float>(FIRST_ROW + block) * BLOCK;
            if (across + STREET_WIDTH + KERB <= GROUND.x1) {
                float middle = across + STREET_WIDTH / 2.0f;
                outside(y0, y0 + BLOCK, middle, true, [&](float from, float to) {
                    AddLevelQuad(across - KERB, from, across + STREET_WIDTH + KERB, to, 0.0f, asphaltSize, asphalt);
                });
                outside(y0 + STREET_WIDTH, y0 + BLOCK, middle, true, [&](float from, float to) {
                    AddMiddleLine(from, to, middle, true, paint);
                });
            }
            float x0 = STREET_X + static_cast<float>(FIRST_COLUMN + block) * BLOCK;
            if (along + STREET_WIDTH + KERB <= GROUND.y1) {
                float middle = along + STREET_WIDTH / 2.0f;
                outside(x0 + STREET_WIDTH + KERB, x0 + BLOCK - KERB, middle, false, [&](float from, float to) {
                    AddLevelQuad(from, along - KERB, to, along + STREET_WIDTH + KERB, 0.0f, asphaltSize, asphalt);
                });
                outside(x0 + STREET_WIDTH, x0 + BLOCK, middle, false, [&](float from, float to) {
                    AddMiddleLine(from, to, middle, false, paint);
                });
            }
        }
    }
    // The blocks' paving slabs, a little above the asphalt and below the 1993 plazas: none at a plaza or the street round
    // it, where the 1993 layout decides.
    constexpr float SLAB_HEIGHT = 15.0f;
    float pavingSize = STYLES[static_cast<size_t>(Look::PAVING)].size;
    for (int row = FIRST_ROW; row < FIRST_ROW + BLOCKS; row++) {
        for (int column = FIRST_COLUMN; column < FIRST_COLUMN + BLOCKS; column++) {
            Area slab{STREET_X + static_cast<float>(column) * BLOCK + STREET_WIDTH + KERB, STREET_Y + static_cast<float>(row) * BLOCK + STREET_WIDTH + KERB,
                      STREET_X + static_cast<float>(column + 1) * BLOCK - KERB, STREET_Y + static_cast<float>(row + 1) * BLOCK - KERB};
            if (nearPlaza(slab, STREET_GAP_MOST))
                continue;
            AddLevelQuad(slab.x0, slab.y0, slab.x1, slab.y1, SLAB_HEIGHT, pavingSize, paving);
        }
    }
    // The markings of the 1993 streets: down the middle of each gap where two plazas face each other across a street.
    for (const Area &a : plazas) {
        for (const Area &b : plazas) {
            float gapAcross = b.x0 - a.x1;
            float facingAcross = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
            if (gapAcross >= STREET_GAP_LEAST && gapAcross <= STREET_GAP_MOST && facingAcross >= STREET_FACING)
                AddMiddleLine(std::max(a.y0, b.y0), std::min(a.y1, b.y1), (a.x1 + b.x0) / 2.0f, true, paint);
            float gapAlong = b.y0 - a.y1;
            float facingAlong = std::min(a.x1, b.x1) - std::max(a.x0, b.x0);
            if (gapAlong >= STREET_GAP_LEAST && gapAlong <= STREET_GAP_MOST && facingAlong >= STREET_FACING)
                AddMiddleLine(std::max(a.x0, b.x0), std::min(a.x1, b.x1), (a.y1 + b.y0) / 2.0f, false, paint);
        }
    }
}

// Which objects move, and the pose each still object is shown in: the whole stream played once.
std::vector<scene::VisuPose> FindStillPoses()
{
    scene::VisuAnimation animation;
    animation.Start(city);
    size_t count = city.shapeOfObject.size();
    std::vector<scene::VisuPose> first(count);
    std::vector<bool> shown(count, false);
    objectMoves.assign(count, false);
    while (animation.Step()) {
        for (size_t object = 1; object < count; object++) {
            const scene::VisuPose &pose = animation.poses[object];
            if (!pose.visible)
                continue;
            if (!shown[object]) {
                first[object] = pose;
                shown[object] = true;
            } else if (std::memcmp(first[object].matrix, pose.matrix, sizeof(pose.matrix)) != 0 ||
                       std::memcmp(first[object].position, pose.position, sizeof(pose.position)) != 0) {
                objectMoves[object] = true;
            }
        }
    }
    for (size_t object = 1; object < count; object++) {
        if (!shown[object])
            objectMoves[object] = true;
    }
    return first;
}

// The framed triangles lit in the world, onto lists by look; a still hull is lit as riveted metal.
void LightStill(const FramedShape &framed, std::array<std::vector<scene::BumpedVertex>, LOOKS> &byLook)
{
    Matrix4 identity = xodk::math::MakeIdentity();
    for (size_t look = 0; look < static_cast<size_t>(LOOKS); look++) {
        size_t target = look == static_cast<size_t>(Look::HULL) ? static_cast<size_t>(Look::METAL) : look;
        for (const scene::FramedCorner &corner : framed.byLook[look])
            byLook[target].push_back(scene::LightFacadeCorner(corner, identity, SUN, SkyLightOn(corner.position, corner.normal)));
    }
}

void BuildStillCity()
{
    cellBounds.fill(CellBounds{});
    std::vector<scene::VisuPose> poses = FindStillPoses();
    // The camera's and the moving objects' paths, smoothed.
    std::vector<int> moving{0};
    for (size_t object = 1; object < objectMoves.size(); object++) {
        if (objectMoves[object] && city.shapeOfObject[object] >= 0)
            moving.push_back(static_cast<int>(object));
    }
    motion.Build(city, moving);
    std::array<std::vector<scene::BumpedVertex>, LOOKS> byLook;
    std::array<std::vector<scene::BumpedVertex>, LOOKS> nameByLook;
    std::vector<LeafVertex> leaves;
    trees.clear();
    leafIndices.clear();
    std::vector<Area> plazas;
    // Each still shape once per pose: the 1993 scene shows copies of a shape in one place at different times.
    std::vector<std::pair<int, std::vector<int32_t>>> placed;
    nameObjects.clear();
    int groundRank = 0;
    for (size_t object = 1; object < city.shapeOfObject.size(); object++) {
        int shapeIndex = city.shapeOfObject[object];
        const scene::VisuShape &shape = city.shapes[static_cast<size_t>(shapeIndex)];
        if (IsName(shape))
            nameObjects.push_back(static_cast<int>(object));
        if (objectMoves[object])
            continue;
        std::vector<int32_t> key(poses[object].matrix, poses[object].matrix + 9);
        key.insert(key.end(), poses[object].position, poses[object].position + 3);
        auto same = [&](const std::pair<int, std::vector<int32_t>> &entry) {
            return entry.first == shapeIndex && entry.second == key;
        };
        if (std::find_if(placed.begin(), placed.end(), same) != placed.end())
            continue;
        placed.emplace_back(shapeIndex, key);
        if (IsTree(shape)) {
            AddTree(shape, scene::PoseTransform(poses[object]), byLook[static_cast<size_t>(Look::BARK)], leaves);
            continue;
        }
        float lift = 0.0f;
        if (shape.name[0] == '_') {
            groundRank++;
            lift = 1.5f * static_cast<float>(groundRank);
            Matrix4 model = scene::PoseTransform(poses[object]);
            for (size_t first = 0; first + 2 < shape.corners.size(); first += 3) {
                Area area{1e30f, 1e30f, -1e30f, -1e30f};
                for (size_t index = first; index < first + 3; index++) {
                    const float *position = shape.corners[index].position;
                    Vector3 world = xodk::math::TransformPoint(model, Vector3{position[0], position[1], position[2]});
                    area = Area{std::min(area.x0, world.x), std::min(area.y0, world.y), std::max(area.x1, world.x), std::max(area.y1, world.y)};
                }
                plazas.push_back(area);
            }
        }
        LightStill(FrameShape(shape, scene::PoseTransform(poses[object]), lift), IsName(shape) ? nameByLook : byLook);
    }
    // A plaza's two triangles share its bounds: once each.
    std::sort(plazas.begin(), plazas.end(), [](const Area &a, const Area &b) {
        return std::tie(a.x0, a.y0, a.x1, a.y1) < std::tie(b.x0, b.y0, b.x1, b.y1);
    });
    plazas.erase(std::unique(plazas.begin(), plazas.end(),
                             [](const Area &a, const Area &b) {
                                 return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
                             }),
                 plazas.end());
    AddGround(plazas, byLook[static_cast<size_t>(Look::ASPHALT)], byLook[static_cast<size_t>(Look::PAVING)], byLook[static_cast<size_t>(Look::ROAD_PAINT)]);
    for (size_t look = 0; look < static_cast<size_t>(LOOKS); look++) {
        stillCity[look] = Upload(byLook[look]);
        nameBatch[look] = Upload(nameByLook[look]);
    }
    UploadLeaves(leaves);
}

// --- What moves

// The moving shapes framed in their own space, by shape, and their hulls' corners in a buffer object for the hull
// program.
std::vector<FramedShape> movingShapes;
std::vector<bool> movingShapeFramed;
std::vector<GLuint> movingHulls;
bool hullProgramsReady = false;

// A moving object's triangles of one look this frame: its pose and where its vertices are in movingVertices (or, for
// a hull, its shape's buffer object).
struct MovingDraw {
    Matrix4 model;
    int look;
    size_t first;
    size_t count;
    GLuint hull;
};

std::vector<scene::BumpedVertex> movingVertices;
std::vector<MovingDraw> movingDraws;

// The moving objects' shining triangles this frame, in the world.
std::vector<Vector3> shiningCorners;

struct EngineLight {
    Vector3 position;
    float size;
};

std::vector<EngineLight> engines;
std::vector<Vector3> runningLights;  // pairs: port (red), starboard (green)

const FramedShape &FramedMovingShape(int shapeIndex)
{
    auto index = static_cast<size_t>(shapeIndex);
    if (!movingShapeFramed[index]) {
        movingShapes[index] = FrameShape(city.shapes[index], xodk::math::MakeIdentity(), 0.0f);
        movingShapeFramed[index] = true;
        const std::vector<scene::FramedCorner> &hull = movingShapes[index].byLook[static_cast<size_t>(Look::HULL)];
        if (!hull.empty()) {
            std::vector<scene::HullVertex> vertices;
            vertices.reserve(hull.size());
            for (const scene::FramedCorner &corner : hull)
                vertices.push_back(scene::MakeHullVertex(corner));
            glGenBuffers(1, &movingHulls[index]);
            glBindBuffer(GL_ARRAY_BUFFER, movingHulls[index]);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(scene::HullVertex)), vertices.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        }
    }
    return movingShapes[index];
}

// The moving objects at the frame, lit through their poses (hulls by the hull program as they are drawn).
void BuildMovingObjects(double frame)
{
    movingVertices.clear();
    movingDraws.clear();
    shiningCorners.clear();
    engines.clear();
    runningLights.clear();
    for (int object = 1; object < playback.ObjectCount(); object++) {
        if (!objectMoves[static_cast<size_t>(object)] || !playback.Visible(object))
            continue;
        int shapeIndex = city.shapeOfObject[static_cast<size_t>(object)];
        if (IsName(city.shapes[static_cast<size_t>(shapeIndex)]))
            continue;
        const FramedShape &framed = FramedMovingShape(shapeIndex);
        Matrix4 model = motion.Has(object) ? motion.Transform(object, frame) : playback.Transform(object);
        for (size_t look = 0; look < static_cast<size_t>(LOOKS); look++) {
            const std::vector<scene::FramedCorner> &corners = framed.byLook[look];
            if (corners.empty())
                continue;
            if (look == static_cast<size_t>(Look::HULL)) {
                if (hullProgramsReady)
                    movingDraws.push_back(MovingDraw{model, static_cast<int>(look), 0, corners.size(), movingHulls[static_cast<size_t>(shapeIndex)]});
                continue;
            }
            MovingDraw draw{model, static_cast<int>(look), movingVertices.size(), corners.size(), 0};
            for (const scene::FramedCorner &corner : corners) {
                Vector3 world = xodk::math::TransformPoint(model, corner.position);
                xodk::math::Vector4 turned = xodk::math::Transform(model, xodk::math::Vector4{corner.normal.x, corner.normal.y, corner.normal.z, 0.0f});
                Vector3 normal = xodk::math::Normalize(Vector3{turned.x, turned.y, turned.z});
                movingVertices.push_back(scene::LightFacadeCorner(corner, model, SUN, SkyLightOn(world, normal)));
            }
            movingDraws.push_back(draw);
        }
        if (!framed.byLook[static_cast<size_t>(Look::HULL)].empty() && city.shapes[static_cast<size_t>(shapeIndex)].name == "s01") {
            runningLights.push_back(xodk::math::TransformPoint(model, framed.wingTips[0]));
            runningLights.push_back(xodk::math::TransformPoint(model, framed.wingTips[1]));
        }
        if (framed.shining.empty())
            continue;
        Vector3 sum{0.0f, 0.0f, 0.0f};
        for (const Vector3 &corner : framed.shining) {
            Vector3 world = xodk::math::TransformPoint(model, corner);
            shiningCorners.push_back(world);
            sum = sum + world;
        }
        engines.push_back(EngineLight{sum / static_cast<float>(framed.shining.size()), 260.0f});
    }
}

// --- The shadow map

// The map covers the city round the point the camera looks at, FOCUS_AHEAD in front of it, FOCUS_RADIUS across each
// way (30 units a texel), moved in whole texels so its shadows do not crawl as the camera flies; past it nothing is
// shadowed (its edge texels stay at the far depth, which the clamped lookups repeat). The sun's camera stands
// SUN_DISTANCE back along its rays.
constexpr float FOCUS_AHEAD = 7000.0f;
constexpr float FOCUS_RADIUS = 15500.0f;
constexpr float SUN_DISTANCE = 100000.0f;
constexpr float SUN_DEPTH = 70000.0f;  // how far each way along the sun's rays the map's depths reach

constexpr int SHADOW_SIZE = 1024;
GLuint shadowTexture = 0;
GLuint shadowFramebuffer = 0;
Matrix4 sunView;
float sunBox[6];  // the orthographic box around the city seen from the sun: left, right, bottom, top, near, far

void CreateShadowMap()
{
    glGenTextures(1, &shadowTexture);
    glBindTexture(GL_TEXTURE_2D, shadowTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    // 16-bit depths: half the memory of 24, and a step of about two units over the map's depth, well inside the
    // polygon offset the depths are drawn with.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, SHADOW_SIZE, SHADOW_SIZE, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, nullptr);
    glGenFramebuffersEXT(1, &shadowFramebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, shadowFramebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_TEXTURE_2D, shadowTexture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT)
        xodk::debug::output::Print("U2E: the shadow map's framebuffer is not complete\n");
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void DeleteShadowMap()
{
    glDeleteFramebuffersEXT(1, &shadowFramebuffer);
    glDeleteTextures(1, &shadowTexture);
    shadowFramebuffer = 0;
    shadowTexture = 0;
}

// The view from the sun for a map around where view looks.
Matrix4 AimShadowMap(const Matrix4 &view)
{
    Matrix4 camera = xodk::math::Invert(view);
    Vector3 eye{camera.columns[3].x, camera.columns[3].y, camera.columns[3].z};
    Vector3 forward{-camera.columns[2].x, -camera.columns[2].y, -camera.columns[2].z};
    Vector3 focus = eye + forward * FOCUS_AHEAD;
    // The sun's axes across its rays; the focus in whole texels along them.
    Vector3 across = xodk::math::Normalize(xodk::math::Cross(SUN, Vector3{0.0f, 0.0f, 1.0f}));
    Vector3 up = xodk::math::Cross(across, SUN);
    float texel = 2.0f * FOCUS_RADIUS / SHADOW_SIZE;
    float alongAcross = std::round(xodk::math::Dot(focus, across) / texel) * texel;
    float alongUp = std::round(xodk::math::Dot(focus, up) / texel) * texel;
    float alongSun = xodk::math::Dot(focus, SUN);
    Vector3 snapped = across * alongAcross + up * alongUp + SUN * alongSun;
    sunBox[0] = -FOCUS_RADIUS;
    sunBox[1] = FOCUS_RADIUS;
    sunBox[2] = -FOCUS_RADIUS;
    sunBox[3] = FOCUS_RADIUS;
    sunBox[4] = SUN_DISTANCE - SUN_DEPTH;
    sunBox[5] = SUN_DISTANCE + SUN_DEPTH;
    return xodk::math::MakeLookAt(snapped + SUN * SUN_DISTANCE, snapped, Vector3{0.0f, 0.0f, 1.0f});
}

void LoadSunProjection()
{
    glOrtho(sunBox[0], sunBox[1], sunBox[2], sunBox[3], sunBox[4], sunBox[5]);
}

// The world to the shadow map's coordinates for the hull program: what UseShadowLookup puts in the texture matrix, in
// the units a vertex program gives the linear depth texture (texels across and down, 0 to 65535 along).
Matrix4 ShadowMatrix()
{
    constexpr float TEXELS = SHADOW_SIZE;
    constexpr float DEPTHS = 65535.0f;
    Matrix4 bias = xodk::math::Multiply(xodk::math::MakeScaling(Vector3{TEXELS, TEXELS, DEPTHS}),
                                        xodk::math::Multiply(xodk::math::MakeTranslation(Vector3{0.5f, 0.5f, 0.5f}),
                                                             xodk::math::MakeScaling(Vector3{0.5f, 0.5f, 0.5f})));
    Matrix4 projection = xodk::math::MakeOrthographic(sunBox[0], sunBox[1], sunBox[2], sunBox[3], sunBox[4], sunBox[5]);
    return xodk::math::Multiply(xodk::math::Multiply(bias, projection), sunView);
}

// The screen's projection: its near and far distances.
constexpr float NEAR_DISTANCE = 150.0f;
constexpr float FAR_DISTANCE = 400000.0f;

// Whether a map seen through sun (its view from the sun) reaches the box.
bool ReachedFromSun(const CellBounds &bounds, const Matrix4 &sun)
{
    float lowest[2] = {1e30f, 1e30f};
    float highest[2] = {-1e30f, -1e30f};
    for (int corner = 0; corner < 8; corner++) {
        Vector3 point{(corner & 1) != 0 ? bounds.highest.x : bounds.lowest.x, (corner & 2) != 0 ? bounds.highest.y : bounds.lowest.y,
                      (corner & 4) != 0 ? bounds.highest.z : bounds.lowest.z};
        Vector3 seen = xodk::math::TransformPoint(sun, point);
        lowest[0] = std::min(lowest[0], seen.x);
        lowest[1] = std::min(lowest[1], seen.y);
        highest[0] = std::max(highest[0], seen.x);
        highest[1] = std::max(highest[1], seen.y);
    }
    return lowest[0] < sunBox[1] && highest[0] > sunBox[0] && lowest[1] < sunBox[3] && highest[1] > sunBox[2];
}

// Finds this frame's cells in view (through view, the field of view's tangent across) and those the shadow map
// reaches (AimShadowMap first).
void FindCells(const Matrix4 &view, float tangent)
{
    float right = NEAR_DISTANCE * tangent;
    float top = right * SCREEN_HEIGHT / SCREEN_WIDTH;
    Matrix4 clip = xodk::math::Multiply(xodk::math::MakeFrustum(-right, right, -top, top, NEAR_DISTANCE, FAR_DISTANCE), view);
    // The view's six planes from the clip matrix's rows (row 3 plus or minus rows 0 to 2), inside where positive.
    auto row = [&](int index) {
        const xodk::math::Vector4 *c = clip.columns;
        float values[4][4] = {{c[0].x, c[1].x, c[2].x, c[3].x}, {c[0].y, c[1].y, c[2].y, c[3].y}, {c[0].z, c[1].z, c[2].z, c[3].z},
                              {c[0].w, c[1].w, c[2].w, c[3].w}};
        return xodk::math::Vector4{values[index][0], values[index][1], values[index][2], values[index][3]};
    };
    xodk::math::Vector4 planes[6];
    for (int axis = 0; axis < 3; axis++) {
        xodk::math::Vector4 w = row(3);
        xodk::math::Vector4 v = row(axis);
        planes[axis * 2] = xodk::math::Vector4{w.x + v.x, w.y + v.y, w.z + v.z, w.w + v.w};
        planes[axis * 2 + 1] = xodk::math::Vector4{w.x - v.x, w.y - v.y, w.z - v.z, w.w - v.w};
    }
    for (size_t cell = 0; cell < CELL_COUNT; cell++) {
        const CellBounds &bounds = cellBounds[cell];
        cellShown[cell] = false;
        cellShadowed[cell] = false;
        if (bounds.lowest.x > bounds.highest.x)
            continue;
        bool shown = true;
        for (const xodk::math::Vector4 &plane : planes) {
            // The box's corner farthest along the plane's normal.
            Vector3 corner{plane.x >= 0.0f ? bounds.highest.x : bounds.lowest.x, plane.y >= 0.0f ? bounds.highest.y : bounds.lowest.y,
                           plane.z >= 0.0f ? bounds.highest.z : bounds.lowest.z};
            if (plane.x * corner.x + plane.y * corner.y + plane.z * corner.z + plane.w < 0.0f) {
                shown = false;
                break;
            }
        }
        cellShown[cell] = shown;
        cellShadowed[cell] = ReachedFromSun(bounds, sunView);
    }
}

// Whether the batch has cells to draw this frame: shown and shadowed as asked.
bool HasCells(const CityBatch &batch, bool shadowed)
{
    for (size_t cell = 0; cell < CELL_COUNT; cell++) {
        if (cellShown[cell] && cellShadowed[cell] == shadowed && batch.starts[cell + 1] > batch.starts[cell])
            return true;
    }
    return false;
}

// Draws the batch's cells in view whose shadowing is shadowed, each run of neighbouring ones in one draw; depths only
// draws the cells the shadow map reaches, in view or not, from their positions alone.
void DrawCells(const CityBatch &batch, bool shadowed, bool depthsOnly)
{
    if (batch.count == 0)
        return;
    glBindBuffer(GL_ARRAY_BUFFER, batch.buffer);
    if (depthsOnly) {
        glEnableClientState(GL_VERTEX_ARRAY);
        glVertexPointer(3, GL_FLOAT, sizeof(scene::BumpedVertex), nullptr);
    } else {
        scene::UseBumpedArrays(nullptr);
    }
    size_t cell = 0;
    while (cell < CELL_COUNT) {
        auto wanted = [&](size_t index) {
            return depthsOnly ? cellShadowed[index] : cellShown[index] && cellShadowed[index] == shadowed;
        };
        if (!wanted(cell)) {
            cell++;
            continue;
        }
        size_t end = cell;
        while (end < CELL_COUNT && wanted(end))
            end++;
        GLint first = batch.starts[cell];
        GLsizei count = batch.starts[end] - first;
        if (count > 0) {
            glDrawArrays(GL_TRIANGLES, first, count);
            render::CountDraw(count / 3);
        }
        cell = end;
    }
    if (depthsOnly)
        glDisableClientState(GL_VERTEX_ARRAY);
    else
        scene::StopBumpedArrays();
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// The moving draws of one look (all looks when look is negative), each through its model; hulls lit by the hull
// program for the eye at eye, with the shadow map's matrix from the world shadow (none: depths only, from the sun).
void DrawMoving(const Matrix4 &view, int look, Vector3 eye, const Matrix4 *shadow)
{
    for (const MovingDraw &draw : movingDraws) {
        if (look >= 0 && draw.look != look)
            continue;
        glLoadMatrixf(xodk::math::Multiply(view, draw.model).Data());
        if (draw.hull != 0) {
            glBindBuffer(GL_ARRAY_BUFFER, draw.hull);
            if (shadow == nullptr) {
                glEnableClientState(GL_VERTEX_ARRAY);
                glVertexPointer(3, GL_FLOAT, sizeof(scene::HullVertex), nullptr);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(draw.count));
                glDisableClientState(GL_VERTEX_ARRAY);
            } else {
                scene::UseHullProgram(scene::UnitZero::SHADOW, nullptr);
                scene::PlaceHull(draw.model, SUN, eye, 0.0f, shadow);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(draw.count));
                scene::StopHullProgram();
            }
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            render::CountDraw(static_cast<int>(draw.count / 3));
            continue;
        }
        scene::UseBumpedArrays(movingVertices.data() + draw.first);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(draw.count));
        render::CountDraw(static_cast<int>(draw.count / 3));
        scene::StopBumpedArrays();
    }
    glLoadMatrixf(view.Data());
}

// The depths of everything that casts a shadow, seen from the sun (its edge texels left at the far depth, which the
// clamped lookups repeat). Finds the frame's cells too.
void RenderShadowMap(const Matrix4 &view)
{
    sunView = AimShadowMap(view);
    FindCells(view, playback.HorizontalTangent());
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, shadowFramebuffer);
    glViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glScissor(1, 1, SHADOW_SIZE - 2, SHADOW_SIZE - 2);
    glEnable(GL_SCISSOR_TEST);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    LoadSunProjection();
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(sunView.Data());
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 8.0f);
    for (size_t look = 0; look < static_cast<size_t>(LOOKS); look++) {
        // The streets and plazas only receive shadows.
        if (look == static_cast<size_t>(Look::ASPHALT) || look == static_cast<size_t>(Look::PAVING) || look == static_cast<size_t>(Look::ROAD_PAINT))
            continue;
        DrawCells(stillCity[look], true, true);
        if (nameShown)
            DrawCells(nameBatch[look], true, true);
    }
    DrawMoving(sunView, -1, Vector3{}, nullptr);
    // The leaves' shadows: their clusters' outlines, alpha tested, so the light comes through between them.
    if (leafBuffer != 0) {
        Matrix4 sun = xodk::math::Invert(sunView);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, leafTexture);
        glEnable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.5f);
        UseLeafArrays(GL_TEXTURE0, false);
        DrawLeaves(Vector3{sun.columns[3].x, sun.columns[3].y, sun.columns[3].z}, -SUN);
        StopLeafArrays(GL_TEXTURE0);
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_TEXTURE_2D);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, static_cast<GLsizei>(SCREEN_WIDTH), static_cast<GLsizei>(SCREEN_HEIGHT));
}


// --- The shadow lookup

// Unit 0: the shadow map, its coordinates from the eye position (eye-linear generation under an identity model-view)
// through the texture matrix: bias x the sun's projection x the sun's view x the inverse camera view.
void UseShadowLookup(const Matrix4 &view)
{
    static const GLfloat PLANES[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    static const GLenum COORDINATES[4] = {GL_S, GL_T, GL_R, GL_Q};
    static const GLenum GENERATIONS[4] = {GL_TEXTURE_GEN_S, GL_TEXTURE_GEN_T, GL_TEXTURE_GEN_R, GL_TEXTURE_GEN_Q};
    glActiveTexture(GL_TEXTURE0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    for (int coordinate = 0; coordinate < 4; coordinate++) {
        glTexGeni(COORDINATES[coordinate], GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        glTexGenfv(COORDINATES[coordinate], GL_EYE_PLANE, PLANES[coordinate]);
        glEnable(GENERATIONS[coordinate]);
    }
    glPopMatrix();
    Matrix4 inverseView = xodk::math::Invert(view);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glTranslatef(0.5f, 0.5f, 0.5f);
    glScalef(0.5f, 0.5f, 0.5f);
    LoadSunProjection();
    glMultMatrixf(sunView.Data());
    glMultMatrixf(inverseView.Data());
    glMatrixMode(GL_MODELVIEW);
    glBindTexture(GL_TEXTURE_2D, shadowTexture);
    glEnable(GL_TEXTURE_2D);
}

void StopShadowLookup()
{
    glActiveTexture(GL_TEXTURE0);
    glMatrixMode(GL_TEXTURE);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glDisable(GL_TEXTURE_GEN_Q);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
}

// --- The frame

GLuint glowTexture = 0;
std::vector<scene::Glow> glows;

// The ship's exhaust: where its engine was over the last frames, newest first.
constexpr int TRAIL_POINTS = 18;
Vector3 trail[TRAIL_POINTS];
int trailCount = 0;
double trailSeconds = -1.0;

// The sky: a cube round the camera with the sky's cube map, drawn after the city in the last ten-thousandth of the depth
// range (beyond anything of the city's), so only where no building or street stands (drawn first, it filled the whole
// screen under them: 3 ms of the 1.6's frame).
void DrawSky(const Matrix4 &view)
{
    Matrix4 turn = view;
    turn.columns[3] = xodk::math::Vector4{0.0f, 0.0f, 0.0f, 1.0f};
    glLoadMatrixf(turn.Data());
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthRange(0.9999, 1.0);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyTexture);
    glEnable(GL_TEXTURE_CUBE_MAP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    constexpr float SIDE = 1000.0f;
    static const int FACES[6][4][3] = {
        {{1, -1, -1}, {1, 1, -1}, {1, 1, 1}, {1, -1, 1}},     {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}},
        {{-1, 1, -1}, {-1, 1, 1}, {1, 1, 1}, {1, 1, -1}},     {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}},
        {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},     {{-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}, {1, -1, -1}},
    };
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_QUADS);
    for (const auto &face : FACES) {
        for (const auto &corner : face) {
            glTexCoord3f(static_cast<float>(corner[0]), static_cast<float>(corner[1]), static_cast<float>(corner[2]));
            glVertex3f(static_cast<float>(corner[0]) * SIDE, static_cast<float>(corner[1]) * SIDE, static_cast<float>(corner[2]) * SIDE);
        }
    }
    glEnd();
    glDisable(GL_TEXTURE_CUBE_MAP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDepthMask(GL_TRUE);
    glDepthRange(0.0, 1.0);
    glDepthFunc(GL_LESS);
}

// Whether a look mirrors the sky (its glass, or a hull's metal): the others leave unit 3 off, whose cube map lookup at
// every pixel of the streets, plazas and roofs cost the 1.6 several milliseconds a frame.
bool Reflects(int look)
{
    return look == static_cast<int>(Look::HULL) || STYLES[static_cast<size_t>(look)].reflection > 0.0f;
}

// The combiners for a look, shadowed or not: the hull's with its highlights, else the facades'; unit 3's sky on or off
// to match.
void SetUpLook(int look, bool shadowed)
{
    static const GLfloat SUN_COLOUR[4] = {SUN_LIGHT.x, SUN_LIGHT.y, SUN_LIGHT.z, 1.0f};
    glActiveTexture(GL_TEXTURE3);
    if (Reflects(look))
        glEnable(GL_TEXTURE_CUBE_MAP);
    else
        glDisable(GL_TEXTURE_CUBE_MAP);
    glActiveTexture(GL_TEXTURE0);
    if (look == static_cast<int>(Look::HULL)) {
        static const GLfloat AMBIENT[4] = {0.3f, 0.33f, 0.4f, 1.0f};
        static const GLfloat SHINE[4] = {1.0f, 0.92f, 0.78f, 1.0f};
        static const GLfloat SKY_IN_METAL[4] = {0.2f, 0.2f, 0.22f, 1.0f};
        scene::SetUpHullCombiners(scene::UnitZero::SHADOW, SUN_COLOUR, AMBIENT, SHINE, SKY_IN_METAL);
        return;
    }
    float reflection = STYLES[static_cast<size_t>(look)].reflection;
    const GLfloat glass[4] = {reflection, reflection, reflection * 1.04f, 1.0f};
    scene::SetUpFacadeCombiners(shadowed, SUN_COLOUR, Reflects(look) ? glass : nullptr);
}

// The trees' leaves: lit by their colours, shadowed (unit 0 still looks the shadow map up), hazed, alpha tested, both
// sides of each octagon.
void DrawTrees(const Matrix4 &view)
{
    if (leafBuffer == 0)
        return;
    Matrix4 camera = xodk::math::Invert(view);
    Vector3 eye{camera.columns[3].x, camera.columns[3].y, camera.columns[3].z};
    Vector3 forward{-camera.columns[2].x, -camera.columns[2].y, -camera.columns[2].z};
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, leafTexture);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    scene::SetUpFoliageCombiners();
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.5f);
    glDisable(GL_CULL_FACE);
    UseLeafArrays(GL_TEXTURE1, true);
    // The shadow map read nearest, not filtered, on the leaves: a fourth of its reads, and across leaves the texels'
    // edges do not show (filtered, the lookups took a third of the leaves' cost when a crown fills the screen).
    glActiveTexture(GL_TEXTURE0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    DrawLeaves(eye, forward);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    StopLeafArrays(GL_TEXTURE1);
    glEnable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    scene::StopBumpedSurfaces();
}

// The ship's engine light: its triangles in their own colour, unlit.
void DrawShining()
{
    if (shiningCorners.empty())
        return;
    glColor4f(1.0f, 0.82f, 0.4f, 1.0f);
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(Vector3), shiningCorners.data());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(shiningCorners.size()));
    glDisableClientState(GL_VERTEX_ARRAY);
}

// The city and what moves in it, shadowed and hazed, through view; its trees too unless trees is false.
void DrawCity(const Matrix4 &view, bool trees)
{
    glLoadMatrixf(view.Data());
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glShadeModel(GL_SMOOTH);
    glDisable(GL_LIGHTING);
    glEnable(GL_NORMALIZE);
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, HAZE_START);
    glFogf(GL_FOG_END, HAZE_END);
    glFogfv(GL_FOG_COLOR, HAZE);
    UseShadowLookup(view);
    scene::UseSkyReflection(view, skyTexture);
    Matrix4 camera = xodk::math::Invert(view);
    Vector3 eye{camera.columns[3].x, camera.columns[3].y, camera.columns[3].z};
    Matrix4 shadow = ShadowMatrix();
    for (int look = 0; look < LOOKS; look++) {
        auto index = static_cast<size_t>(look);
        bool name = nameShown && nameBatch[index].count > 0;
        bool moving = std::any_of(movingDraws.begin(), movingDraws.end(), [look](const MovingDraw &draw) {
            return draw.look == look;
        });
        bool shadowedCells = HasCells(stillCity[index], true) || (name && HasCells(nameBatch[index], true));
        bool plainCells = HasCells(stillCity[index], false) || (name && HasCells(nameBatch[index], false));
        if (!shadowedCells && !plainCells && !moving)
            continue;
        scene::BindSurface(surfaces[index]);
        if (shadowedCells || moving) {
            SetUpLook(look, true);
            DrawCells(stillCity[index], true, false);
            if (name)
                DrawCells(nameBatch[index], true, false);
            DrawMoving(view, look, eye, &shadow);
        }
        if (plainCells) {
            glActiveTexture(GL_TEXTURE0);
            glDisable(GL_TEXTURE_2D);
            SetUpLook(look, false);
            DrawCells(stillCity[index], false, false);
            if (name)
                DrawCells(nameBatch[index], false, false);
            glEnable(GL_TEXTURE_2D);
        }
    }
    scene::StopBumpedSurfaces();
    scene::StopSkyReflection();
    if (trees)
        DrawTrees(view);
    StopShadowLookup();
    DrawShining();
    glDisable(GL_NORMALIZE);
    glDisable(GL_FOG);
}

// A glow's size, at most share of the screen's half width: the ship's trail passes right by the camera chasing it,
// where its glows would spread over the whole screen, layer on layer (up to 14 ms of the 1.6's frame).
float CappedSize(float size, Vector3 world, Vector3 eye, float share)
{
    return std::min(size, xodk::math::Length(world - eye) * share * playback.HorizontalTangent());
}

// The largest share of the screen's half width a glow's core and its halo take.
constexpr float CORE_SHARE = 0.1f;
constexpr float HALO_SHARE = 0.25f;
// How far toward the sun its glare is drawn.
constexpr float SUN_GLARE_DISTANCE = 150000.0f;

// The sun's glare where the sky shows it, and the ship's engine.
void DrawGlows(const Matrix4 &view, double seconds)
{
    glows.clear();
    Matrix4 camera = xodk::math::Invert(view);
    Vector3 eye{camera.columns[3].x, camera.columns[3].y, camera.columns[3].z};
    // The glare at most half the screen's width across where the camera looks narrowly toward the sun.
    float widest = 0.5f * playback.HorizontalTangent() * SUN_GLARE_DISTANCE;
    glows.push_back(scene::Glow{eye + SUN * SUN_GLARE_DISTANCE, std::min(9000.0f, widest), 1.0f, 0.95f, 0.8f, 0.9f, 0.0f});
    glows.push_back(scene::Glow{eye + SUN * SUN_GLARE_DISTANCE, std::min(30000.0f, widest), 1.0f, 0.75f, 0.45f, 0.35f, 0.0f});
    if (!engines.empty() && seconds != trailSeconds) {
        // A jump in time (or a cut) starts the trail again.
        if (seconds < trailSeconds || seconds - trailSeconds > 0.2)
            trailCount = 0;
        for (int index = std::min(trailCount, TRAIL_POINTS - 1); index > 0; index--)
            trail[index] = trail[index - 1];
        trail[0] = engines[0].position;
        trailCount = std::min(trailCount + 1, TRAIL_POINTS);
        trailSeconds = seconds;
    }
    for (int index = 1; index < trailCount && !engines.empty(); index++) {
        float age = static_cast<float>(index) / TRAIL_POINTS;
        float fade = (1.0f - age) * (1.0f - age);
        float size = CappedSize(120.0f + 160.0f * age, trail[index], eye, CORE_SHARE);
        glows.push_back(scene::Glow{trail[index], size, 1.0f, 0.55f + 0.25f * fade, 0.3f, 0.32f * fade, 0.0f});
    }
    for (const EngineLight &engine : engines) {
        float flicker = 0.9f + 0.1f * std::sin(static_cast<float>(seconds) * 40.0f);
        float core = CappedSize(engine.size, engine.position, eye, CORE_SHARE);
        float halo = CappedSize(engine.size * 3.5f, engine.position, eye, HALO_SHARE);
        glows.push_back(scene::Glow{engine.position, core, 1.0f, 0.8f * flicker, 0.4f, 0.9f, 0.0f});
        glows.push_back(scene::Glow{engine.position, halo, 1.0f, 0.6f, 0.25f, 0.3f * flicker, 0.0f});
    }
    // The running lights blink twice a second, red to port and green to starboard.
    float blink = std::fmod(static_cast<float>(seconds) * 2.0f, 1.0f) < 0.18f ? 1.0f : 0.25f;
    for (size_t light = 0; light < runningLights.size(); light++) {
        bool port = light % 2 == 0;
        float core = CappedSize(45.0f, runningLights[light], eye, CORE_SHARE);
        float halo = CappedSize(140.0f, runningLights[light], eye, HALO_SHARE);
        glows.push_back(scene::Glow{runningLights[light], core, port ? 1.0f : 0.2f, port ? 0.15f : 1.0f, port ? 0.1f : 0.3f, blink, 0.0f});
        glows.push_back(scene::Glow{runningLights[light], halo, port ? 1.0f : 0.2f, port ? 0.15f : 1.0f, port ? 0.1f : 0.3f, 0.25f * blink, 0.0f});
    }
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    scene::DrawGlows(glows, view, glowTexture, true, 0.4f);
    glDepthFunc(GL_LESS);
}

// --- The white at both ends

bool bloomMade = false;

void MakeBloom()
{
    if (!scene::CreateLightBloom())
        xodk::debug::output::Print("U2E: no bloom\n");
    NoteMemory("bloom");
    bloomMade = true;
}

// How white the frame is at seconds into the part.
float WhiteAt(double seconds)
{
    if (seconds < ANIMATION_START)
        return 1.0f;
    if (seconds < ANIMATION_START + APPEAR_SECONDS) {
        auto shown = static_cast<float>((seconds - ANIMATION_START) / APPEAR_SECONDS);
        return 1.0f - shown * shown * (3.0f - 2.0f * shown);
    }
    if (seconds < ANIMATION_END)
        return 0.0f;
    return static_cast<float>(std::min((seconds - ANIMATION_END) / CLOSING_FADE_SECONDS, 1.0));
}

}  // namespace

namespace parts {

void StartCityFlight()
{
    lowestFree = 0;
    NoteMemory("start");
    ready = scene::LoadVisuScene("U2E", city);
    NoteMemory("scene loaded");
    if (!ready) {
        xodk::debug::output::Print("U2E: the 1993 scene is missing\n");
        return;
    }
    playback.Start(city);
    movingShapes.assign(city.shapes.size(), FramedShape{});
    movingShapeFramed.assign(city.shapes.size(), false);
    movingHulls.assign(city.shapes.size(), 0);
    hullProgramsReady = scene::CreateHullPrograms();
    if (!hullProgramsReady)
        xodk::debug::output::Print("U2E: no hull program\n");
    BuildStillCity();
    NoteMemory("city built");
    BuildSkyTexture();
    CreateShadowMap();
    glowTexture = scene::MakeGlowTexture(64);
    NoteMemory("sky and shadow map");
    surfacesMade = 0;
    PaintSurfaces();
    warmedUp = false;
    trailCount = 0;
    bloomMade = false;
}

void PrepareCityFlight()
{
    PaintSurfaces();
}

void DrawCityFlight(const demo::PartTime &time)
{
    glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    float white = WhiteAt(time.seconds);
    if (!ready)
        return;
    // The bloom's targets (a moment to allocate) and the surfaces one a frame while the screen is white; all at once if
    // the city is due. Then one frame of the city is drawn under the white, so every texture and state has been used
    // once before the city shows.
    if (!bloomMade) {
        MakeBloom();
        if (white >= 1.0f)
            return;
    }
    if (white >= 1.0f && (surfacesMade < MAKE_STEPS || warmedUp)) {
        if (demo::preparation::IsFinished(surfacesTicket))
            MakeNextSurface();
        return;
    }
    while (surfacesMade < MAKE_STEPS)
        MakeNextSurface();
    warmedUp = true;
    double frame = (time.seconds - ANIMATION_START) * demo::VGA_HZ / 2.0 + 1.0;
    playback.SeekTo(frame);
    nameShown = false;
    for (int object : nameObjects) {
        if (playback.Visible(object))
            nameShown = true;
    }
    Matrix4 view = motion.Transform(0, frame);
    BuildMovingObjects(frame);
    RenderShadowMap(view);
    // The depth only: the sky, drawn last, fills every pixel the city leaves.
    glClear(GL_DEPTH_BUFFER_BIT);
    scene::LoadScreenProjection(playback.HorizontalTangent(), NEAR_DISTANCE, FAR_DISTANCE);
    DrawCity(view, true);
    DrawSky(view);
    DrawGlows(view, time.seconds);
    // Again, small, for the bloom.
    scene::BeginBloomLight();
    // The trees are left out: their leaves stay under the threshold, and drawing them again cost more than all else.
    DrawCity(view, false);
    DrawSky(view);
    DrawGlows(view, time.seconds);
    scene::FinishBloomLight(0.8f, 0.65f);
    scene::DrawScreenTint(1.0f, 1.0f, 1.0f, white);
}

void StopCityFlight()
{
    for (size_t look = 0; look < static_cast<size_t>(LOOKS); look++) {
        glDeleteBuffers(1, &stillCity[look].buffer);
        glDeleteBuffers(1, &nameBatch[look].buffer);
        stillCity[look] = CityBatch{};
        nameBatch[look] = CityBatch{};
        if (static_cast<int>(look) < surfacesMade)
            scene::DeleteSurface(surfaces[look]);
    }
    surfacesMade = 0;
    demo::preparation::Finish(surfacesTicket);
    surfaceTexels = {};
    leafTexels = render::CompressedTexels{};
    surfacesQueued = false;
    glDeleteTextures(1, &leafTexture);
    glDeleteBuffers(1, &leafBuffer);
    leafTexture = 0;
    leafBuffer = 0;
    trees.clear();
    leafIndices.clear();
    movingVertices.clear();
    movingDraws.clear();
    movingShapes.clear();
    movingShapeFramed.clear();
    for (GLuint &buffer : movingHulls)
        glDeleteBuffers(1, &buffer);
    movingHulls.clear();
    scene::DestroyHullPrograms();
    hullProgramsReady = false;
    scene::DestroyBloom();
    DeleteShadowMap();
    glDeleteTextures(1, &skyTexture);
    glDeleteTextures(1, &glowTexture);
    skyTexture = 0;
    glowTexture = 0;
    city = scene::VisuScene{};
    motion = scene::SmoothedMotion{};
    ready = false;
}

}  // namespace parts
