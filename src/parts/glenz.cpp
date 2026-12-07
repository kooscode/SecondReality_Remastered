// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// GLENZ remastered: the glass polyhedra on the checkerboard. The 1993 part (PSI's GLENZ/MAIN.C, the port's glenz.cpp)
// keeps the title picture on screen, greys it and closes it between two black bars; a checkerboard floor drops in from
// the horizon and bounces still; a translucent stellated cube falls on it, squashes like jelly at each of its three
// bounces, rises and swings; the scene goes dark and comes back in red light, a large red stellated cube grows around the
// small one, both swing, the small one flies off, both shrink away and the screen fades. Here the same script runs on
// the same 70 Hz ticks (interpolated between them for 60 frames a second) in real 3D at the 1993 camera, widened to
// 16:9: the objects are coloured glass, back faces through front faces, each facet lit by a key and a fill light, a
// studio (a cube map, with two lamps that glint) reflected in it more at grazing angles; the small one is clear glass in
// milky white, green and blue panels the same in both lights, bending and tinting what is behind it (the
// room drawn small into a target and read where each face bends it), all in one pass through the register combiners
// per side, their edges fine bright lines; the floor is wet marble squares in two far-apart tones, grained, pitted and
// worn, lit per pixel through their bump map (in the combiners) under a spotlight with a lamp's sharp highlights glinting
// on the wet bumps, mirroring the glass (drawn mirrored into a target and read through the marble's slopes: sharp in the
// puddles, rough elsewhere, more at grazing angles and in wet patches), fading into the studio's fog far away, with
// soft shadows and coloured light thrown through the glass; in the red light (where the 1993 floor was gone) a wide
// red-lit floor lies lower; behind it all a studio of layered fog and faint glows, violet turning deep red; a tight
// light taken from the glass's edges (a framebuffer object, blurred a little) rims the glass, which stays sharp. The title picture it opens on keeps BEGLOGO's blizzard blowing, with mist, frost, a
// glint across the ice letters and the beast's eyes smouldering, until the bars close it.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <vector>
#include <xodk.hpp>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/frame_statistics.hpp"
#include "render/noise.hpp"
#include "render/picture.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "render/vertex_batch.hpp"
#include "scene/smoke_banks.hpp"
#include "scene/snow_storm.hpp"
#include "scene/wet_floor.hpp"

namespace {

using xodk::math::Vector3;

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr float TURN = 2.0f * std::numbers::pi_v<float>;

// The 1993 camera: the eye at the origin, a point (x, y, z) on the 320 x 200 screen at 160 + 256 x / z, 130 + 213 y / z.
// The same vertical view and horizon line here, the view widened to 16:9.
constexpr double VIEW_HALF_HEIGHT = 100.0 / 213.0;
constexpr double HORIZON_SHIFT = 30.0 / 213.0;  // the 1993 horizon line lay 30 lines below the screen's middle

// Where a 1993 world point lands on the screen, 0 to 1 each way from the bottom left (as SetUpCamera projects it).
void ScreenPosition(Vector3 point, float *screen)
{
    float across = point.x / point.z / static_cast<float>(VIEW_HALF_HEIGHT * SCREEN_WIDTH / SCREEN_HEIGHT);
    float down = (-point.y / point.z - static_cast<float>(HORIZON_SHIFT)) / static_cast<float>(VIEW_HALF_HEIGHT);
    screen[0] = 0.5f + 0.5f * across;
    screen[1] = 0.5f + 0.5f * down;
}

// The floor's top in the 1993 world once it has landed (the plane the objects squash against).
constexpr float FLOOR_HEIGHT = 1500.0f;

float Mix(float from, float to, float share)
{
    return from + (to - from) * share;
}

float SmoothStep(float edge0, float edge1, float value)
{
    float share = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

// --- The 1993 script

// Seconds into the part, measured on the 1993 part with the port's headless build: the picture starts to grey and
// close, the floor starts to drop, and the loop of the glass objects starts (its tick 0).
constexpr double CLOSE_START_SECONDS = 6.519;
constexpr double FLOOR_START_SECONDS = 7.177;
constexpr double LOOP_START_SECONDS = 12.927;

// The loop's ticks at which things happen.
constexpr int RISE_TICK = 710;           // the small object stops bouncing and rises to the middle
constexpr int DARK_START_TICK = 700;     // the scene fades to black over 64 ticks (here the red light starts to roll in)
constexpr int RED_LIGHT_TICK = 790;      // the red light comes on (here it has rolled in, and the floor starts to sink)
constexpr int FLOOR_SUNK_TICK = 880;     // here the floor has sunk and widened out of the objects' way
constexpr int LARGE_OBJECT_TICK = 800;   // the large object grows from here, and the small one no longer meets the floor
constexpr int SWING_TICK = 900;          // both start to swing
// The small object nests inside the large one, easing in and out over NEST_EASE_TICKS, the two moving as one.
constexpr float NEST_IN_TICK = 1250.0f;
constexpr float NEST_OUT_TICK = 1560.0f;
constexpr float NEST_EASE_TICKS = 75.0f;
constexpr float NEST_LAG_SECONDS = 0.3f;
constexpr int FLY_OFF_TICK = 1800;       // the small one flies off, the large one's swing widens
constexpr int SHRINK_TICK = 2009;        // both shrink away
constexpr int FINAL_FADE_TICK = 2069;    // the screen fades to black over 64 ticks
constexpr int LAST_TICK = 2160;

// The objects' state that builds up tick by tick (the rest is a function of the tick alone), after each tick.
struct ScriptTick {
    float height;       // the small object's height (1993 y, down) before its swing
    Vector3 smallScale;  // its size along x, y and z: jelly squashes it
    float largeScale;
};

std::vector<ScriptTick> scriptTicks;

// The floor's drop: its height (0 at the eye, 1 landed) after each tick from FLOOR_START_SECONDS.
std::vector<float> floorDrop;

// The black bars closing over the picture: how far down the top one reaches and how far up the bottom one, in 400ths
// of the screen, after each tick from CLOSE_START_SECONDS.
std::vector<float> topBar;
std::vector<float> bottomBar;

// The 1993 part's movements, tick by tick: the bounces, jelly, growth and shrinking.
void RunScript()
{
    scriptTicks.clear();
    int height = -9000;
    int fall = 0;
    int bounceTimes = 6;
    int bounceDivisor = 7;
    int jelly = 0;
    int jellySpeed = 0;
    int smallX = 120;
    int smallY = 120;
    int smallZ = 120;
    int large = 0;
    scriptTicks.push_back(ScriptTick{static_cast<float>(height), Vector3{120.0f, 120.0f, 120.0f}, 0.0f});
    for (int tick = 1; tick <= LAST_TICK; tick++) {
        if (tick > LARGE_OBJECT_TICK) {
            if (tick > SHRINK_TICK) {
                smallX = std::max(smallX - 1, 0);
                smallY = std::max(smallY - 1, 0);
                smallZ = std::max(smallZ - 1, 0);
                large = std::max(large - 1, 0);
            } else {
                large = std::min(large + 2, 180);
            }
        } else {
            if (tick < RISE_TICK) {
                fall += 31;
                height += fall / 40;
                if (height > -300) {
                    height -= fall / 40;
                    fall = -fall * bounceTimes / bounceDivisor;
                    bounceTimes += 2;
                    bounceDivisor++;
                }
                if (height > -900 && fall > 0) {
                    jelly = (height + 900) * 5 / 3;
                    jellySpeed = 0;
                }
            } else if (height > -2800) {
                height -= 16;
            } else if (height < -2800) {
                height += 16;
            }
            smallX = 120 + jelly / 30;
            smallY = smallX;
            smallZ = 120 - jelly / 30;
            int before = jelly;
            jelly += jellySpeed;
            if ((before < 0 && jelly > 0) || (before > 0 && jelly < 0))
                jellySpeed = jellySpeed * 5 / 6;
            jellySpeed -= jelly / 20;
        }
        scriptTicks.push_back(ScriptTick{static_cast<float>(height), Vector3{static_cast<float>(smallX), static_cast<float>(smallY),
                                                                             static_cast<float>(smallZ)},
                                         static_cast<float>(large)});
    }

    floorDrop.clear();
    floorDrop.push_back(0.0f);
    int drop = 0;
    int dropSpeed = 0;
    for (;;) {
        dropSpeed++;
        drop += dropSpeed;
        if (drop > 48 * 16) {
            drop -= dropSpeed;
            dropSpeed = -dropSpeed * 2 / 3;
            if (dropSpeed > -4 && dropSpeed < 4)
                break;
        }
        floorDrop.push_back(static_cast<float>(drop / 16) / 47.0f);
    }
    floorDrop.push_back(1.0f);

    topBar.clear();
    bottomBar.clear();
    topBar.push_back(0.0f);
    bottomBar.push_back(0.0f);
    int bar = 0;
    int barSpeed = 0;
    while (bar < 260) {
        barSpeed++;
        bar = std::min(bar + barSpeed / 4, 260);
        topBar.push_back(static_cast<float>(bar));
        bottomBar.push_back(static_cast<float>(125 * bar / 260));
    }
}

// A table read at a fractional tick, between its two neighbours, holding its last value past its end.
float ReadTable(const std::vector<float> &table, double tick)
{
    if (tick <= 0.0)
        return table.front();
    auto whole = static_cast<size_t>(tick);
    if (whole + 1 >= table.size())
        return table.back();
    return Mix(table[whole], table[whole + 1], static_cast<float>(tick - static_cast<double>(whole)));
}

ScriptTick ScriptAt(double tick)
{
    tick = std::clamp(tick, 0.0, static_cast<double>(LAST_TICK));
    auto whole = static_cast<size_t>(tick);
    size_t next = std::min(whole + 1, scriptTicks.size() - 1);
    auto share = static_cast<float>(tick - static_cast<double>(whole));
    const ScriptTick &first = scriptTicks[whole];
    const ScriptTick &second = scriptTicks[next];
    return ScriptTick{Mix(first.height, second.height, share), first.smallScale + share * (second.smallScale - first.smallScale),
                      Mix(first.largeScale, second.largeScale, share)};
}

// The 1993 parts' sine: 256 at a quarter of 1024.
float Sine1024(float index)
{
    return 256.0f * std::sin(index * TURN / 1024.0f);
}

// Where the two objects are at a tick (1993 world: x right, y down, z away from the eye at the origin).
struct Placement {
    Vector3 smallCentre;
    Vector3 largeCentre;
};

Placement PlaceObjects(double tick, float height)
{
    auto frame = static_cast<float>(tick);
    Vector3 smallSwing{0.0f, 0.0f, 0.0f};
    Vector3 largeSwing{0.0f, 0.0f, 0.0f};
    if (frame > SWING_TICK) {
        float since = frame - SWING_TICK;
        float reach = std::min(since, 50.0f);
        // Wider than 1993's swing across and down, so the small object leaves the large one and comes back through its
        // glass again and again rather than staying inside it; the same rhythm.
        constexpr float WIDER_ACROSS = 3.0f;
        constexpr float WIDER_DOWN = 2.5f;
        smallSwing = Vector3{WIDER_ACROSS * Sine1024(since * 3.0f) * reach / 10.0f, WIDER_DOWN * Sine1024(since * 5.0f) * reach / 10.0f,
                             (Sine1024(since * 4.0f) / 2.0f + 128.0f) * reach / 16.0f};
        if (frame > FLY_OFF_TICK) {
            float wide = std::min(frame - FLY_OFF_TICK + 64.0f, 1024.0f);
            largeSwing = Vector3{-Sine1024(wide * 6.0f) * wide / 40.0f, -Sine1024(wide * 7.0f) * wide / 40.0f,
                                 (Sine1024(wide * 8.0f) + 128.0f) * wide / 40.0f};
            float away = std::max(FLY_OFF_TICK - frame, -99.0f);
            smallSwing.y -= away * away / 2.0f;
        } else {
            largeSwing = Vector3{-Sine1024(since * 6.0f), -Sine1024(since * 7.0f), Sine1024(since * 8.0f) + 128.0f};
        }
    }
    Vector3 centre{0.0f, height + 1500.0f, 7500.0f};
    Placement placement{centre + smallSwing, centre + largeSwing};
    // For a few seconds the small object eases into the middle of the large one and spins there while the two drift
    // round together, the small one trailing a little behind the large one's path (where it was NEST_LAG_SECONDS ago),
    // then eases back out into its swing.
    float nested = SmoothStep(NEST_IN_TICK, NEST_IN_TICK + NEST_EASE_TICKS, frame) *
                   (1.0f - SmoothStep(NEST_OUT_TICK - NEST_EASE_TICKS, NEST_OUT_TICK, frame));
    if (nested > 0.0f) {
        auto drift = [](float phase) {
            return Vector3{1500.0f * std::sin(phase * 1.1f), 450.0f * std::sin(phase * 1.6f), -600.0f * std::sin(phase * 0.8f)};
        };
        float phase = (frame - NEST_IN_TICK) / demo::VGA_HZ;
        Vector3 largeMiddle = placement.largeCentre;
        placement.largeCentre += nested * drift(phase);
        Vector3 trailing = largeMiddle + drift(phase - NEST_LAG_SECONDS);
        placement.smallCentre += nested * (trailing - placement.smallCentre);
    }
    return placement;
}

// The share of full light at a tick: always full. The 1993 final fade to black (FINAL_FADE_TICK) is a white flash into
// TUNNELI here (DrawFlashOut), the user's wish; the 1993 fade into the dark and back in red light is a red light and fog
// rolling in over the floor (RednessAt).
float LightAt(double)
{
    return 1.0f;
}

// How far the red light and its fog have rolled in at a tick (0 none, 1 all), over the 1993 fade into the dark and
// back in red.
float RednessAt(double tick)
{
    return SmoothStep(static_cast<float>(DARK_START_TICK), static_cast<float>(RED_LIGHT_TICK), static_cast<float>(tick));
}

// How far the floor has sunk and widened out of the objects' way at a tick (0 the board, 1 the red light's floor), in
// the red fog as the large object grows (where the 1993 floor was gone), before either reaches it.
float SinkingAt(double tick)
{
    return SmoothStep(static_cast<float>(RED_LIGHT_TICK), static_cast<float>(FLOOR_SUNK_TICK), static_cast<float>(tick));
}

// --- The glass objects

// The 1993 objects: a cube with a pyramid on each face (a stellated cube), its corners at +-1 and its tips at +-1.7
// (small) or +-1.75 (large), in 24 triangles.
constexpr int OBJECT_POINTS = 14;
constexpr int OBJECT_FACES = 24;

constexpr std::array<std::array<uint8_t, 3>, OBJECT_FACES> OBJECT_TRIANGLES = {{
    {0, 1, 8},  {1, 2, 8},  {2, 3, 8},  {3, 0, 8},  {2, 1, 10}, {1, 5, 10}, {5, 6, 10}, {6, 2, 10},
    {2, 6, 12}, {6, 7, 12}, {7, 3, 12}, {3, 2, 12}, {0, 3, 11}, {3, 7, 11}, {7, 4, 11}, {4, 0, 11},
    {5, 1, 13}, {1, 0, 13}, {0, 4, 13}, {4, 5, 13}, {5, 4, 9},  {4, 7, 9},  {7, 6, 9},  {6, 5, 9},
}};

std::array<Vector3, OBJECT_POINTS> MakeObjectPoints(float corner, float tip)
{
    return {{
        {-corner, -corner, -corner}, {corner, -corner, -corner}, {corner, corner, -corner}, {-corner, corner, -corner},
        {-corner, -corner, corner},  {corner, -corner, corner},  {corner, corner, corner},  {-corner, corner, corner},
        {0.0f, 0.0f, -tip},          {0.0f, 0.0f, tip},          {tip, 0.0f, 0.0f},         {-tip, 0.0f, 0.0f},
        {0.0f, tip, 0.0f},           {0.0f, -tip, 0.0f},
    }};
}

const std::array<Vector3, OBJECT_POINTS> SMALL_POINTS = MakeObjectPoints(5000.0f, 8500.0f);
const std::array<Vector3, OBJECT_POINTS> LARGE_POINTS = MakeObjectPoints(5940.0f, 10395.0f);

// Each edge of the objects once, as two point indices.
std::vector<std::array<uint8_t, 2>> objectEdges;

void FindEdges()
{
    objectEdges.clear();
    for (const std::array<uint8_t, 3> &triangle : OBJECT_TRIANGLES) {
        for (int corner = 0; corner < 3; corner++) {
            uint8_t first = std::min(triangle[corner], triangle[(corner + 1) % 3]);
            uint8_t second = std::max(triangle[corner], triangle[(corner + 1) % 3]);
            std::array<uint8_t, 2> edge{first, second};
            if (std::find(objectEdges.begin(), objectEdges.end(), edge) == objectEdges.end())
                objectEdges.push_back(edge);
        }
    }
}

// The 1993 rotation of the objects, angles in tenths of a degree: turnX about the vertical axis and the horizontal one
// in turn, as the 1993 matrix composed them.
struct Rotation {
    Vector3 rows[3];
};

Rotation MakeRotation(float turnX, float turnY)
{
    float first = turnY * TURN / 3600.0f;
    float second = turnX * TURN / 3600.0f;
    float sinFirst = std::sin(first);
    float cosFirst = std::cos(first);
    float sinSecond = std::sin(second);
    float cosSecond = std::cos(second);
    return Rotation{{
        Vector3{cosSecond, sinFirst * sinSecond, -cosFirst * sinSecond},
        Vector3{0.0f, cosFirst, sinFirst},
        Vector3{sinSecond, -cosSecond * sinFirst, cosFirst * cosSecond},
    }};
}

// One object as drawn this frame: its points in the 1993 world, and its look.
struct GlassObject {
    std::array<Vector3, OBJECT_POINTS> points;
    Vector3 centre;
    float radius;
    Vector3 tints[3];      // the faces' colours, in turn round the object's 24 faces
    float tintOpacity[3];  // how much more each colour's faces cover than the opacities below
    int tintCount;
    float ambient;         // the light a facet has turned away from both lights
    float backOpacity;     // the far side seen through the glass
    float frontOpacity;    // the near side, face on
    float grazingOpacity;  // the near side seen edge on (the Fresnel rise in between)
    float emission;        // the glass's own glow, coloured by its faces, as if lit from inside
    float refraction;      // how much of what is behind the near side is replaced by its bent, tinted image
    Vector3 edgeColour;
    float edgeTint;        // how much of each face's tint its edges take on top of edgeColour
    Vector3 filter;        // what its near side passes of what is seen through it, a channel each (white for clear)
    float edgeGlow;        // how much brighter the edges are in the glow than on the screen
};

// Places points: turned, scaled along the world's axes (the jelly), moved to centre; flattened against the floor at
// floorLimit (1993 y; none when it is the largest float).
void PlacePoints(GlassObject &object, const std::array<Vector3, OBJECT_POINTS> &model, const Rotation &rotation, Vector3 scale,
                 float floorLimit)
{
    for (int index = 0; index < OBJECT_POINTS; index++) {
        Vector3 point = model[static_cast<size_t>(index)];
        Vector3 turned{xodk::math::Dot(rotation.rows[0], point), xodk::math::Dot(rotation.rows[1], point),
                       xodk::math::Dot(rotation.rows[2], point)};
        Vector3 placed{turned.x * scale.x / 512.0f + object.centre.x, turned.y * scale.y / 512.0f + object.centre.y,
                       turned.z * scale.z / 512.0f + object.centre.z};
        placed.y = std::min(placed.y, floorLimit);
        object.points[static_cast<size_t>(index)] = placed;
    }
}

struct GlassVertex {
    float position[3];
    float normal[3];
    float body[4];    // the glass's own colour (by its opacity and glow), alpha how much it covers (the primary colour)
    float shine[4];   // the studio's reflection in it: Fresnel weight times a tint (the secondary colour)
    float behind[4];  // where what is behind it is read, bent by its face: the screen position times depth, and depth
};

struct LineVertex {
    float position[3];
    float colour[4];
};

// The glass's triangles this frame by layer, and its edges.
std::vector<GlassVertex> backFaces;
std::vector<GlassVertex> frontFaces;
std::vector<LineVertex> edgeLines;

// Toward the key light (above, a little left and behind the objects, in the 1993 world: y down, z away from the eye, so
// the faces toward the eye stay clear) and toward a weaker fill from the right at the objects' height, so every facet of
// the glass has its own shade.
const Vector3 TOWARD_KEY_LIGHT = xodk::math::Normalize(Vector3{-0.35f, -0.85f, 0.4f});
const Vector3 TOWARD_FILL_LIGHT = xodk::math::Normalize(Vector3{0.75f, 0.0f, -0.65f});

// How far a face of the glass bends what is seen through it (a share of the screen per unit of the face's slope).
constexpr float REFRACTION_SHIFT = 0.035f;

Vector3 Mirror(Vector3 point, float floorHeight)
{
    return Vector3{point.x, 2.0f * floorHeight - point.y, point.z};
}

// Adds object's faces to the layers, mirrored in the floor when mirrored, dimmed by light, and the edges of its near
// faces (their colour times edgeGain). Faces are back or front as the eye sees them; the near faces of glass that
// refracts (not in the mirror) cover what is behind them by its refracted share more.
void AddObjectFaces(const GlassObject &object, bool mirrored, float floorHeight, float light, float edgeGain)
{
    backFaces.clear();
    frontFaces.clear();
    edgeLines.clear();
    for (int face = 0; face < OBJECT_FACES; face++) {
        const std::array<uint8_t, 3> &triangle = OBJECT_TRIANGLES[static_cast<size_t>(face)];
        Vector3 corners[3];
        for (int corner = 0; corner < 3; corner++)
            corners[corner] = object.points[triangle[static_cast<size_t>(corner)]];
        Vector3 normal = xodk::math::Cross(corners[1] - corners[0], corners[2] - corners[0]);
        float length = xodk::math::Length(normal);
        if (length < 1.0f)
            continue;
        normal = normal / length;
        // Turned to point out of the object, whichever way the triangle winds.
        if (xodk::math::Dot(normal, corners[0] - object.centre) < 0.0f)
            normal = -normal;
        float shade = object.ambient + 0.8f * std::max(xodk::math::Dot(normal, TOWARD_KEY_LIGHT), 0.0f) +
                      0.2f * std::max(xodk::math::Dot(normal, TOWARD_FILL_LIGHT), 0.0f);
        if (mirrored) {
            for (Vector3 &corner : corners)
                corner = Mirror(corner, floorHeight);
            normal.y = -normal.y;
        }
        Vector3 middle = (corners[0] + corners[1] + corners[2]) / 3.0f;
        bool front = xodk::math::Dot(normal, middle) < 0.0f;
        Vector3 tint = object.tints[face % object.tintCount];
        float extraOpacity = object.tintOpacity[face % object.tintCount];
        // The reflection keeps some of the glass's colour, as coloured glass tints what it mirrors.
        Vector3 reflectionTint = Vector3{0.6f, 0.6f, 0.6f} + 0.4f * tint;
        float refracted = front && !mirrored ? object.refraction : 0.0f;
        for (const Vector3 &corner : corners) {
            Vector3 view = xodk::math::Normalize(corner);
            float facing = std::fabs(xodk::math::Dot(view, normal));
            float fresnel = (1.0f - facing) * (1.0f - facing);
            float opacity = extraOpacity +
                            (front ? object.frontOpacity + (object.grazingOpacity - object.frontOpacity) * fresnel : object.backOpacity);
            float lit = (front ? shade : 0.5f * shade) * light;
            float body = lit * (opacity + object.emission);
            Vector3 shine = (front ? (0.12f + 0.95f * fresnel) * light : 0.0f) * reflectionTint;
            // The face bends what is behind it across the screen along its slope (y up on the screen, down in the world).
            float screen[2];
            ScreenPosition(corner, screen);
            screen[0] += normal.x * REFRACTION_SHIFT;
            screen[1] -= normal.y * REFRACTION_SHIFT;
            GlassVertex vertex{{corner.x, corner.y, corner.z},
                               {normal.x, normal.y, normal.z},
                               {tint.x * body, tint.y * body, tint.z * body, std::min(opacity + refracted, 1.0f)},
                               {shine.x, shine.y, shine.z, 1.0f},
                               {screen[0] * corner.z, screen[1] * corner.z, 0.0f, corner.z}};
            (front ? frontFaces : backFaces).push_back(vertex);
        }
        if (front) {
            Vector3 edge = (object.edgeColour + object.edgeTint * tint) * (light * edgeGain);
            for (int corner = 0; corner < 3; corner++) {
                for (const Vector3 &end : {corners[corner], corners[(corner + 1) % 3]})
                    edgeLines.push_back(LineVertex{{end.x, end.y, end.z}, {edge.x, edge.y, edge.z, 1.0f}});
            }
        }
    }
}

// --- The studio the glass reflects

constexpr int STUDIO_SIZE = 128;

// The colour seen along direction (GL eye space: x right, y up, the eye looking down -z): a dark room with a soft glow
// overhead, the floor's colour below, a warm soft box above and behind the eye and a cool one to the right. Every light
// is soft-edged: the large flat faces of the glass mirror a wide piece of the room, and a hard-edged light shows in
// them as a stripe.
Vector3 StudioColour(Vector3 direction, float redness)
{
    Vector3 view = xodk::math::Normalize(direction);
    auto blend = [redness](Vector3 white, Vector3 red) {
        return white + redness * (red - white);
    };
    Vector3 room = blend(Vector3{0.03f, 0.03f, 0.06f}, Vector3{0.05f, 0.012f, 0.015f});
    Vector3 floor = blend(Vector3{0.14f, 0.1f, 0.16f}, Vector3{0.16f, 0.03f, 0.04f});
    // Where the soft boxes and lamps hang.
    static const Vector3 KEY_BOX = xodk::math::Normalize(Vector3{-0.5f, 0.6f, 0.62f});
    static const Vector3 FILL_BOX = xodk::math::Normalize(Vector3{0.75f, 0.25f, 0.6f});
    static const Vector3 KEY_LAMP = xodk::math::Normalize(Vector3{-0.35f, 0.75f, 0.55f});
    static const Vector3 SIDE_LAMP = xodk::math::Normalize(Vector3{0.8f, 0.45f, 0.4f});

    float up = std::max(view.y, 0.0f);
    Vector3 colour = room + up * up * 2.0f * room;
    colour += SmoothStep(0.0f, -0.4f, view.y) * floor;
    Vector3 key = blend(Vector3{1.0f, 0.96f, 0.9f}, Vector3{1.0f, 0.78f, 0.7f});
    Vector3 fill = blend(Vector3{0.45f, 0.65f, 1.0f}, Vector3{0.9f, 0.35f, 0.3f});
    float keyBox = SmoothStep(0.78f, 0.97f, xodk::math::Dot(view, KEY_BOX));
    float fillBox = SmoothStep(0.75f, 0.95f, xodk::math::Dot(view, FILL_BOX));
    colour += 0.95f * keyBox * keyBox * key;
    colour += 0.45f * fillBox * fillBox * fill;
    // Two small bright lamps, which the facets catch as glints as they turn.
    float keyLamp = SmoothStep(0.97f, 0.994f, xodk::math::Dot(view, KEY_LAMP));
    float sideLamp = SmoothStep(0.975f, 0.995f, xodk::math::Dot(view, SIDE_LAMP));
    colour += 1.5f * keyLamp * Vector3{1.0f, 1.0f, 1.0f} + 1.2f * sideLamp * key;
    return colour;
}

// The direction of texel (u, v) (-1 to 1 across the face) of each cube face, as the cube map lays its faces out.
Vector3 CubeFaceDirection(int face, float u, float v)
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

// The studio's six faces' RGB texels, one after another. Any thread.
std::vector<uint8_t> MakeStudioTexels(float redness)
{
    constexpr size_t FACE_BYTES = STUDIO_SIZE * STUDIO_SIZE * 3;
    std::vector<uint8_t> texels(FACE_BYTES * 6);
    for (int face = 0; face < 6; face++) {
        for (int y = 0; y < STUDIO_SIZE; y++) {
            for (int x = 0; x < STUDIO_SIZE; x++) {
                float u = (static_cast<float>(x) + 0.5f) / STUDIO_SIZE * 2.0f - 1.0f;
                float v = (static_cast<float>(y) + 0.5f) / STUDIO_SIZE * 2.0f - 1.0f;
                Vector3 colour = StudioColour(CubeFaceDirection(face, u, v), redness);
                uint8_t *texel = &texels[static_cast<size_t>(face) * FACE_BYTES + static_cast<size_t>((y * STUDIO_SIZE + x) * 3)];
                texel[0] = static_cast<uint8_t>(std::clamp(colour.x, 0.0f, 1.0f) * 255.0f);
                texel[1] = static_cast<uint8_t>(std::clamp(colour.y, 0.0f, 1.0f) * 255.0f);
                texel[2] = static_cast<uint8_t>(std::clamp(colour.z, 0.0f, 1.0f) * 255.0f);
            }
        }
    }
    return texels;
}

GLuint UploadStudio(const std::vector<uint8_t> &texels)
{
    constexpr size_t FACE_BYTES = STUDIO_SIZE * STUDIO_SIZE * 3;
    GLuint cube = 0;
    glGenTextures(1, &cube);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
    for (int face = 0; face < 6; face++) {
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>(face), 0, GL_RGB, STUDIO_SIZE, STUDIO_SIZE, 0, GL_RGB,
                     GL_UNSIGNED_BYTE, &texels[static_cast<size_t>(face) * FACE_BYTES]);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return cube;
}

// --- The floor

// The checkerboard's top in the 1993 world once landed, as wide as the 1993 picture showed it: ten squares across,
// nine deep.
constexpr float FLOOR_HALF_WIDTH = 5000.0f;
constexpr float FLOOR_NEAR = 4300.0f;
constexpr float FLOOR_FAR = 13300.0f;
constexpr float SQUARE = 1000.0f;

// In the red light (where the 1993 floor was gone) the board has sunk lower, out of the objects' way, and widened into a
// floor of the same squares reaching into the haze.
constexpr float RED_FLOOR_HEIGHT = 5200.0f;
constexpr float RED_FLOOR_HALF_WIDTH = 40000.0f;
constexpr float RED_FLOOR_NEAR = 6000.0f;
constexpr float RED_FLOOR_FAR = 80000.0f;
constexpr float FLOOR_THICKNESS = 260.0f;

// The floor's grid: fine enough that the reflection's screen coordinates, worked out at its corners, stay true between
// them.
constexpr int FLOOR_COLUMNS = 40;
constexpr int FLOOR_ROWS = 36;

// The stone's textures: two by two squares, each MARBLE_SIZE / 2 texels across: wet marble, pale lilac and near-black
// plum (the 1993 floor's two tones, far apart).
constexpr int MARBLE_SIZE = 512;
constexpr scene::StoneColours MARBLE{{0.86f, 0.78f, 0.94f}, {0.42f, 0.32f, 0.52f}, {0.06f, 0.035f, 0.08f}, {0.45f, 0.34f, 0.55f},
                                     {0.03f, 0.025f, 0.035f}, 0.72f, 0.95f};

// The reflection of the glass, drawn near the screen's width (the wet stone mirrors it sharply) and read under the
// floor; half its height, as the floor seen at a slant squeezes it up and down.
constexpr int REFLECTION_WIDTH = 1024;
constexpr int REFLECTION_HEIGHT = 256;

// What is behind the small object, drawn as small (the glass softens it) for the glass to refract.
constexpr int BEHIND_WIDTH = 512;
constexpr int BEHIND_HEIGHT = 256;

// How the floor is laid and lit: the board in white light, the floor in red light, or a blend of the two.
struct FloorLook {
    float halfWidth;
    float near;
    float far;
    float rowCrowding;    // the power the rows' spacing follows: above 1 closer together near the eye
    Vector3 spotCentre;   // the spotlight's middle on the floor (x and z), and its reach (in y)
    float spotFloor;      // the light outside the spot
    Vector3 spotColour;
    Vector3 lamp;         // where the light the stone shines with hangs (1993 world)
    Vector3 shine;        // the lamp's highlights' colour
    Vector3 haze;         // the fog's colour, and where it starts and is whole (distance from the eye)
    float hazeStart;
    float hazeEnd;
};

constexpr FloorLook BOARD_LOOK{FLOOR_HALF_WIDTH, FLOOR_NEAR, FLOOR_FAR, 1.0f, Vector3{0.0f, 5200.0f, 8200.0f}, 0.42f,
                               Vector3{1.0f, 0.97f, 1.0f}, Vector3{-2500.0f, -2500.0f, 30000.0f}, Vector3{1.0f, 0.95f, 1.0f},
                               Vector3{0.15f, 0.11f, 0.2f}, 5000.0f, 13600.0f};
// The red light's haze.
constexpr Vector3 RED_HAZE{0.16f, 0.025f, 0.04f};

constexpr FloorLook RED_LOOK{RED_FLOOR_HALF_WIDTH, RED_FLOOR_NEAR, RED_FLOOR_FAR, 2.0f, Vector3{0.0f, 14000.0f, 9000.0f}, 0.14f,
                             Vector3{1.0f, 0.42f, 0.45f}, Vector3{0.0f, -4000.0f, 70000.0f}, Vector3{1.0f, 0.45f, 0.4f},
                             RED_HAZE, 9000.0f, 70000.0f};

// The floor's layout between the board's and the red light's by sinking, its light (the spot, the lamp, the shine and
// the haze) by redness; the haze thicker while the floor sinks, so its widening edges stay in it.
FloorLook BlendLooks(float redness, float sinking)
{
    FloorLook look{};
    look.halfWidth = Mix(BOARD_LOOK.halfWidth, RED_LOOK.halfWidth, sinking);
    look.near = Mix(BOARD_LOOK.near, RED_LOOK.near, sinking);
    look.far = Mix(BOARD_LOOK.far, RED_LOOK.far, sinking);
    look.rowCrowding = Mix(BOARD_LOOK.rowCrowding, RED_LOOK.rowCrowding, sinking);
    look.spotCentre = BOARD_LOOK.spotCentre + redness * (RED_LOOK.spotCentre - BOARD_LOOK.spotCentre);
    look.spotFloor = Mix(BOARD_LOOK.spotFloor, RED_LOOK.spotFloor, redness);
    look.spotColour = BOARD_LOOK.spotColour + redness * (RED_LOOK.spotColour - BOARD_LOOK.spotColour);
    look.lamp = BOARD_LOOK.lamp + redness * (RED_LOOK.lamp - BOARD_LOOK.lamp);
    look.shine = BOARD_LOOK.shine + redness * (RED_LOOK.shine - BOARD_LOOK.shine);
    look.haze = BOARD_LOOK.haze + redness * (RED_LOOK.haze - BOARD_LOOK.haze);
    look.hazeStart = Mix(BOARD_LOOK.hazeStart, RED_LOOK.hazeStart, redness) * (1.0f - 0.5f * std::sin(sinking * std::numbers::pi_v<float>));
    look.hazeEnd = Mix(BOARD_LOOK.hazeEnd, RED_LOOK.hazeEnd, redness) * (1.0f - 0.6f * std::sin(sinking * std::numbers::pi_v<float>));
    return look;
}

// The spotlight's light on the floor at x, z under look (halved, for the combiners' doubling).
Vector3 SpotLight(const FloorLook &look, float x, float z)
{
    float dx = (x - look.spotCentre.x) / look.spotCentre.y;
    float dz = (z - look.spotCentre.z) / look.spotCentre.y;
    float spot = look.spotFloor + (1.0f - look.spotFloor) * std::exp(-(dx * dx + dz * dz) * 1.6f);
    return 0.5f * spot * look.spotColour;
}

std::vector<scene::WetFloorVertex> floorTop;
std::vector<uint16_t> floorIndices;
std::vector<LineVertex> floorFront;

// The floor's top in a buffer object, and the redness, sinking and height it was laid out for (rebuilt only when they
// change).
GLuint floorBuffer = 0;
float floorBuiltRedness = -1.0f;
float floorBuiltSinking = -1.0f;
float floorBuiltHeight = -1.0f;

// How deep (a share of the floor's length) the edge of the red light is as it sweeps from the far end to the near one.
constexpr float RED_SWEEP_EDGE = 0.35f;

// The floor's top at height as a grid, laid out as sinking says (BlendLooks), the board's squares staying where they
// are: the spotlight's pool, white or red as the red light has swept over it from the far end (redness), the Fresnel
// share the stone mirrors (more at grazing angles and in wet patches), the half-way vector for its highlights; on the
// board before it sinks, its front edge, dark below.
void BuildFloor(float redness, float sinking, float height)
{
    if (floorBuiltRedness == redness && floorBuiltSinking == sinking && floorBuiltHeight == height)
        return;
    floorBuiltRedness = redness;
    floorBuiltSinking = sinking;
    floorBuiltHeight = height;
    FloorLook look = BlendLooks(redness, sinking);
    floorTop.clear();
    for (int row = 0; row <= FLOOR_ROWS; row++) {
        float share = static_cast<float>(row) / FLOOR_ROWS;
        float z = Mix(look.near, look.far, std::pow(share, look.rowCrowding));
        float swept = std::clamp((redness * (1.0f + RED_SWEEP_EDGE) - (1.0f - share)) / RED_SWEEP_EDGE, 0.0f, 1.0f);
        swept = SmoothStep(0.0f, 1.0f, swept);
        for (int column = 0; column <= FLOOR_COLUMNS; column++) {
            float x = Mix(-look.halfWidth, look.halfWidth, static_cast<float>(column) / FLOOR_COLUMNS);
            Vector3 point{x, height, z};
            Vector3 lamp = BOARD_LOOK.lamp + swept * (RED_LOOK.lamp - BOARD_LOOK.lamp);
            Vector3 whiteLight = SpotLight(BOARD_LOOK, x, z);
            Vector3 light = whiteLight + swept * (SpotLight(RED_LOOK, x, z) - whiteLight);
            Vector3 toEye = xodk::math::Normalize(-point);
            Vector3 toLamp = xodk::math::Normalize(lamp - point);
            Vector3 halfway = xodk::math::Normalize(toEye + toLamp);
            float facing = std::fabs(toEye.y);
            float grazing = 1.0f - facing;
            // Wet patches across the floor, larger than a square, mirror more; drier ones less.
            float wetness = 0.55f + 0.45f * SmoothStep(0.35f, 0.65f, render::TiledNoise(static_cast<int>(x / 160.0f + 4096.0f) % 256,
                                                                                         static_cast<int>(z / 160.0f) % 256, 256, 67));
            float fresnel = (0.45f + 0.55f * grazing * grazing) * wetness;
            scene::WetFloorVertex vertex{};
            vertex.position[0] = x;
            vertex.position[1] = height;
            vertex.position[2] = z;
            vertex.stone[0] = (x + FLOOR_HALF_WIDTH) / (2.0f * SQUARE);
            vertex.stone[1] = (z - FLOOR_NEAR) / (2.0f * SQUARE);
            ScreenPosition(point, vertex.screen);
            vertex.light[0] = light.x;
            vertex.light[1] = light.y;
            vertex.light[2] = light.z;
            vertex.light[3] = fresnel;
            scene::SetHalfway(vertex, halfway);
            floorTop.push_back(vertex);
        }
    }
    if (floorIndices.empty()) {
        for (int row = 0; row < FLOOR_ROWS; row++) {
            for (int column = 0; column < FLOOR_COLUMNS; column++) {
                auto corner = static_cast<uint16_t>(row * (FLOOR_COLUMNS + 1) + column);
                floorIndices.insert(floorIndices.end(), {corner, static_cast<uint16_t>(corner + 1),
                                                         static_cast<uint16_t>(corner + FLOOR_COLUMNS + 2), corner,
                                                         static_cast<uint16_t>(corner + FLOOR_COLUMNS + 2),
                                                         static_cast<uint16_t>(corner + FLOOR_COLUMNS + 1)});
            }
        }
    }
    if (floorBuffer == 0)
        glGenBuffers(1, &floorBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, floorBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(floorTop.size() * sizeof(scene::WetFloorVertex)), floorTop.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    floorFront.clear();
    if (sinking > 0.0f)
        return;
    const float edge[4][2] = {{-FLOOR_HALF_WIDTH, height}, {FLOOR_HALF_WIDTH, height}, {FLOOR_HALF_WIDTH, height + FLOOR_THICKNESS},
                              {-FLOOR_HALF_WIDTH, height + FLOOR_THICKNESS}};
    for (int corner = 0; corner < 4; corner++) {
        float level = corner < 2 ? 0.16f : 0.0f;
        floorFront.push_back(LineVertex{{edge[corner][0], edge[corner][1], FLOOR_NEAR}, {0.62f * level, 0.5f * level, 0.7f * level, 1.0f}});
    }
}

// --- The title picture

// The title picture (03, render::LoadPicture) as BEGLOGO leaves it: its full height, 16:9 across, drifted 3.5 percent
// closer about the middle (beglogo.cpp), so the cut between the two parts does not show.
constexpr int TITLE_PICTURE = 3;
constexpr float BEGLOGO_LAST_ZOOM = 1.035f;

const render::Picture *title = nullptr;
GLuint softDot = 0;       // a soft round dot: the snow's flakes, the eyes' glow, the shadows
GLuint smokeTexture = 0;  // a cloud: the title's mist and frost, the red light's smoke

// A screen-space quad (1280 x 720, y down), its colours from top to bottom.
void DrawScreenQuad(float left, float top, float right, float bottom, const float *topColour, const float *bottomColour)
{
    glBegin(GL_QUADS);
    glColor4fv(topColour);
    glVertex2f(left, top);
    glVertex2f(right, top);
    glColor4fv(bottomColour);
    glVertex2f(right, bottom);
    glVertex2f(left, bottom);
    glEnd();
}

// The picture's corners in its texture at zoom (BEGLOGO_LAST_ZOOM and on): its full height, 16:9 across, about the
// middle.
struct PictureView {
    float left;
    float top;
    float right;
    float bottom;
};

PictureView ViewAt(float zoom)
{
    float aspect = static_cast<float>(title->width) / static_cast<float>(title->height);
    float across = static_cast<float>(SCREEN_WIDTH) / SCREEN_HEIGHT / aspect / zoom;
    float down = 1.0f / zoom;
    return PictureView{0.5f - across / 2.0f, 0.5f - down / 2.0f, 0.5f + across / 2.0f, 0.5f + down / 2.0f};
}

// Where a point of the picture (u, v: 0 to 1 from its top left) is on the screen.
void PictureToScreen(const PictureView &view, float u, float v, float &x, float &y)
{
    x = (u - view.left) / (view.right - view.left) * SCREEN_WIDTH;
    y = (v - view.top) / (view.bottom - view.top) * SCREEN_HEIGHT;
}

// --- The title's weather

// BEGLOGO's blizzard (scene/snow_storm.hpp) blows on over the title until the bars have closed it, thickening from
// BEGLOGO's share into a full blizzard (dimming the picture a little so the flakes stand out), its time running on from BEGLOGO's (which lasts BEGLOGO_SECONDS); cold mist
// drifts low across the ice, frost creeps in from the corners, a glint sweeps along the ice letters now and then and the
// beast's eyes smoulder; the view keeps drifting closer, slowing from BEGLOGO's pace.
constexpr float BEGLOGO_SECONDS = 2.2972f;
constexpr float BEGLOGO_BLIZZARD = 0.6f;
constexpr float BLIZZARD = 1.8f;         // the flakes at full storm, a share of the troll's snow
constexpr float BLIZZARD_GLOOM = 0.22f;  // how much the storm dims the picture
constexpr std::array<scene::SnowDepth, 3> SNOW_DEPTHS = {scene::FAR_SNOW, scene::MID_SNOW, scene::NEAR_SNOW};
// The beast's eyes in the redrawn picture (0 to 1 from its top left), measured on assets/art/03_title_second_reality.jpeg.
constexpr float EYES[2][2] = {{0.4735f, 0.303f}, {0.502f, 0.29f}};
// The letters' rows in the picture, top and bottom: SECOND, then REALITY.
constexpr float LETTER_ROWS[2][2] = {{0.07f, 0.33f}, {0.71f, 0.88f}};
constexpr float GLINT_PERIOD = 2.8f;  // seconds between glints

// BEGLOGO's drift closer (3.5 percent over its seconds) carried on, slowing to a stop.
float TitleZoom(float seconds)
{
    constexpr float SLOWING = 2.0f;
    constexpr float RATE = (BEGLOGO_LAST_ZOOM - 1.0f) / BEGLOGO_SECONDS;
    return BEGLOGO_LAST_ZOOM + RATE * SLOWING * (1.0f - std::exp(-seconds / SLOWING));
}

// A quad of the bound texture from x0, y0 to x1, y1 on the screen, coloured.
void DrawSprite(float x0, float y0, float x1, float y1, float red, float green, float blue, float alpha)
{
    glColor4f(red, green, blue, alpha);
    render::DrawTexturedQuad(x0, y0, x1, y1, 0.0f, 0.0f, 1.0f, 1.0f);
}

// The glint: the picture added again through a slanted band of light moving across the letters' rows.
void DrawGlint(const PictureView &view, float seconds, float strength)
{
    float cycle = std::fmod(seconds + 0.9f, GLINT_PERIOD) / 1.1f;
    if (cycle >= 1.0f || strength <= 0.0f)
        return;
    constexpr float WIDTH = 0.07f;  // the band's half width, a share of the picture
    constexpr float SLANT = 0.18f;  // how far the band leans across the rows
    float centre = -0.25f + 1.5f * cycle;
    float peak = 0.45f * strength * std::sin(std::numbers::pi_v<float> * cycle);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, title->texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBlendFunc(GL_ONE, GL_ONE);
    glBegin(GL_QUADS);
    for (const float *row : LETTER_ROWS) {
        for (int side = 0; side < 2; side++) {
            // Each half of the band: from its edge (dark) to its middle (bright), leaning with the rows' height.
            float inner = centre;
            float outer = centre + (side == 0 ? -WIDTH : WIDTH);
            const float corners[4][3] = {{outer, row[0], 0.0f}, {inner, row[0], 1.0f}, {inner, row[1], 1.0f}, {outer, row[1], 0.0f}};
            for (const float *corner : corners) {
                float u = corner[0] + SLANT * (corner[1] - row[0]);
                float x = 0.0f;
                float y = 0.0f;
                PictureToScreen(view, u, corner[1], x, y);
                glColor4f(peak * corner[2] * 0.8f, peak * corner[2] * 0.9f, peak * corner[2], 1.0f);
                glTexCoord2f(u, corner[1]);
                glVertex2f(x, y);
            }
        }
    }
    glEnd();
}

// Everything but the snow, as strong as strength (0 to 1, gone as the picture greys).
void DrawTitleSpice(const PictureView &view, float seconds, float strength)
{
    if (strength <= 0.0f)
        return;
    glEnable(GL_BLEND);
    DrawGlint(view, seconds, strength);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    if (smokeTexture != 0) {
        glBindTexture(GL_TEXTURE_2D, smokeTexture);
        // Cold mist drifting low across the ice with the wind, and a thinner band higher up.
        for (int puff = 0; puff < 5; puff++) {
            auto index = static_cast<float>(puff);
            float width = 520.0f + 140.0f * index;
            float x = std::fmod(1900.0f - (seconds * (55.0f + 12.0f * index) + 410.0f * index), 1900.0f) - 600.0f;
            float y = puff < 3 ? 470.0f + 60.0f * index : 230.0f + 90.0f * (index - 3.0f);
            float swell = 1.0f + 0.1f * std::sin(seconds * 0.7f + index);
            DrawSprite(x, y, x + width * swell, y + width * 0.45f * swell, 0.8f, 0.9f, 1.0f, (puff < 3 ? 0.28f : 0.16f) * strength);
        }
        // Frost creeping in from the corners as the cold deepens.
        float frost = 0.12f + 0.25f * SmoothStep(0.0f, 5.0f, seconds);
        float reach = 260.0f + 160.0f * SmoothStep(0.0f, 6.0f, seconds);
        const float corners[4][2] = {{0.0f, 0.0f}, {SCREEN_WIDTH, 0.0f}, {0.0f, SCREEN_HEIGHT}, {SCREEN_WIDTH, SCREEN_HEIGHT}};
        for (const float *corner : corners)
            DrawSprite(corner[0] - reach, corner[1] - reach, corner[0] + reach, corner[1] + reach, 0.85f, 0.93f, 1.0f, frost * strength);
    }
    if (softDot != 0) {
        // The beast's eyes smouldering: a wide red glow and a hot core, breathing.
        glBindTexture(GL_TEXTURE_2D, softDot);
        float breath = 0.75f + 0.25f * std::sin(seconds * 2.3f);
        for (const float *eye : EYES) {
            float x = 0.0f;
            float y = 0.0f;
            PictureToScreen(view, eye[0], eye[1], x, y);
            float wide = 30.0f * breath;
            float core = 9.0f;
            DrawSprite(x - wide, y - wide, x + wide, y + wide, 1.0f, 0.22f, 0.08f, 0.55f * breath * strength);
            DrawSprite(x - core, y - core, x + core, y + core, 1.0f, 0.75f, 0.45f, 0.8f * breath * strength);
        }
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

// The picture as the part takes it over from BEGLOGO, seconds into the part, greyed by grey (0 to 1) toward the 1993
// grey of 30/63, its weather over it, and the black bars closing over it (in 400ths of the screen), their inner edges
// soft.
void DrawPicture(float seconds, float grey, float topReach, float bottomReach)
{
    constexpr float GREY = 30.0f / 63.0f;
    float level = 1.0f - grey + grey * GREY;
    glClearColor(level, level, level, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    if (title != nullptr && title->texture != 0) {
        PictureView view = ViewAt(TitleZoom(seconds));
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, title->texture);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glColor4f(1.0f - grey, 1.0f - grey, 1.0f - grey, 1.0f);
        render::DrawTexturedQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, view.left, view.top, view.right, view.bottom);
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        const float greyColour[4] = {grey * GREY, grey * GREY, grey * GREY, 1.0f};
        DrawScreenQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, greyColour, greyColour);
        glDisable(GL_BLEND);
        DrawTitleSpice(view, seconds, 1.0f - grey);
    }
    if (softDot != 0) {
        float gathering = SmoothStep(0.0f, 4.0f, seconds);
        // The storm's gloom: the bright ice dims a little as the blizzard thickens, so the flakes stand out.
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const float gloom[4] = {0.02f, 0.04f, 0.08f, BLIZZARD_GLOOM * gathering * (1.0f - grey)};
        DrawScreenQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, gloom, gloom);
        glDisable(GL_BLEND);
        float storm = BEGLOGO_BLIZZARD + (BLIZZARD - BEGLOGO_BLIZZARD) * gathering;
        for (const scene::SnowDepth &depth : SNOW_DEPTHS)
            scene::DrawSnowDepth(softDot, depth, BEGLOGO_SECONDS + seconds, storm, 1.0f + 0.4f * gathering);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    constexpr float SOFT = 24.0f;
    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float topEdge = topReach * SCREEN_HEIGHT / 400.0f;
    float bottomEdge = SCREEN_HEIGHT - bottomReach * SCREEN_HEIGHT / 400.0f;
    if (topReach > 0.0f) {
        DrawScreenQuad(0.0f, 0.0f, SCREEN_WIDTH, topEdge, black, black);
        DrawScreenQuad(0.0f, topEdge, SCREEN_WIDTH, topEdge + SOFT, black, clear);
    }
    if (bottomReach > 0.0f) {
        DrawScreenQuad(0.0f, bottomEdge, SCREEN_WIDTH, SCREEN_HEIGHT, black, black);
        DrawScreenQuad(0.0f, bottomEdge - SOFT, SCREEN_WIDTH, bottomEdge, clear, black);
    }
    glDisable(GL_BLEND);
}

// --- The glow

// The glass's edges are drawn again into a texture, blurred a little across and down, and added over the screen: a
// tight light round them. Power-of-two sides keep the targets swizzled, which the NV2A draws into.
constexpr int GLOW_WIDTH = 512;
constexpr int GLOW_HEIGHT = 256;

struct GlowTarget {
    GLuint texture = 0;
    GLuint framebuffer = 0;
};

GlowTarget glowTargets[2];

bool MakeGlowTarget(GlowTarget &target)
{
    glGenTextures(1, &target.texture);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLOW_WIDTH, GLOW_HEIGHT, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffersEXT(1, &target.framebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, target.framebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, target.texture, 0);
    GLenum status = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE_EXT) {
        xodk::debug::output::Print("glenz: glow target incomplete (0x%04X)\n", status);
        return false;
    }
    return true;
}

void DeleteGlowTarget(GlowTarget &target)
{
    glDeleteFramebuffersEXT(1, &target.framebuffer);
    glDeleteTextures(1, &target.texture);
    target = GlowTarget{};
}

// Draws texture over the whole viewport (0 to 1 both ways), moved by offset texels.
void DrawTextureOver(GLuint texture, float offsetX, float offsetY)
{
    glBindTexture(GL_TEXTURE_2D, texture);
    glBegin(GL_QUADS);
    glTexCoord2f(offsetX, offsetY);
    glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f + offsetX, offsetY);
    glVertex2f(1.0f, 0.0f);
    glTexCoord2f(1.0f + offsetX, 1.0f + offsetY);
    glVertex2f(1.0f, 1.0f);
    glTexCoord2f(offsetX, 1.0f + offsetY);
    glVertex2f(0.0f, 1.0f);
    glEnd();
}

void BeginFlat(GLuint framebuffer, int width, int height)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, framebuffer);
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

// Blurs from into to along (stepX, stepY) texels: the binomial weights 6, 15, 20, 15, 6 (the outermost 1s left out, the
// rest scaled to sum to one), each side's 6 and 15 read in one bilinear tap between them, added by blending: three
// taps where seven texel reads would take seven.
void BlurGlow(const GlowTarget &from, const GlowTarget &to, float stepX, float stepY)
{
    constexpr float SIDE_OFFSET = 1.0f + 6.0f / 21.0f;
    static const float OFFSETS[3] = {-SIDE_OFFSET, 0.0f, SIDE_OFFSET};
    static const float WEIGHTS[3] = {21.0f / 62, 20.0f / 62, 21.0f / 62};
    BeginFlat(to.framebuffer, GLOW_WIDTH, GLOW_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int tap = 0; tap < 3; tap++) {
        glColor4f(WEIGHTS[tap], WEIGHTS[tap], WEIGHTS[tap], 1.0f);
        DrawTextureOver(from.texture, OFFSETS[tap] * stepX, OFFSETS[tap] * stepY);
    }
    glDisable(GL_BLEND);
}

// --- The smoke

// Smoke rolls in low over the floor from the left and the right with the red light (scene/smoke_banks.hpp), lit deep
// red, added over the room behind the glass.
constexpr Vector3 SMOKE_COLOUR{0.42f, 0.04f, 0.035f};

// The smoke on the screen, drawn small and added over it (scene::BeginSmallSmoke).
constexpr int SMOKE_TARGET_WIDTH = 512;
constexpr int SMOKE_TARGET_HEIGHT = 256;
render::RenderTarget smokeTarget;

// The smoke over the floor at floorHeight, amount (0 to 1) of it rolled in from the sides, seconds into the loop (its
// drift), dimmed by light. Drawn over what is there, not depth tested.
void DrawSmoke(float floorHeight, float amount, float seconds, float light)
{
    scene::DrawSmokeBanks(smokeTexture, scene::SmokeLayout{1.0f, 7000.0f, 3200.0f}, floorHeight, amount, amount, seconds, SMOKE_COLOUR * light,
                          SMOKE_COLOUR * light);
}

// --- Drawing the scene

void SetUpCamera(int width, int height)
{
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    constexpr double NEAR = 200.0;
    double right = VIEW_HALF_HEIGHT * SCREEN_WIDTH / SCREEN_HEIGHT * NEAR;
    glFrustum(-right, right, (-VIEW_HALF_HEIGHT + HORIZON_SHIFT) * NEAR, (VIEW_HALF_HEIGHT + HORIZON_SHIFT) * NEAR, NEAR, 60000.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    // The 1993 world has y down and z away from the eye.
    glScalef(1.0f, -1.0f, -1.0f);
}

// The studio behind the scene: a deep purple nebula, drawn small into backdropTarget each frame (soft, gathered in 32
// bits a channel, so its faint gradients do not band on the 16-bit screen) and stretched over the screen: dark
// overhead, lighter towards the horizon where it is the floor's own haze (so the chessboard fades into it with no edge),
// clouds at three depths drifting and slowly turning, each nearer layer faster, glowing cores breathing within them and
// dark lanes of dust drifting across; all of it purple and magenta in the white light, deep red as the red light rolls
// in. Faint stars twinkle over it on the screen (DrawStars).
constexpr int BACKDROP_WIDTH = 512;
constexpr int BACKDROP_HEIGHT = 256;
render::RenderTarget backdropTarget;

// A quad of the bound texture from x0, y0 to x1, y1 showing its middle turned by turn (radians) and scale times its
// size, so a cloud seems to roll as turn changes.
void DrawTurnedQuad(float x0, float y0, float x1, float y1, float turn, float scale)
{
    float cosine = 0.5f * scale * std::cos(turn);
    float sine = 0.5f * scale * std::sin(turn);
    const float corners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    glBegin(GL_QUADS);
    for (const float *corner : corners) {
        glTexCoord2f(0.5f + corner[0] * cosine - corner[1] * sine, 0.5f + corner[0] * sine + corner[1] * cosine);
        glVertex2f(corner[0] < 0.0f ? x0 : x1, corner[1] < 0.0f ? y0 : y1);
    }
    glEnd();
}

// The nebula's colour at the horizon (haze, the floor's fog colour), redness of the way to the red light's, seconds
// into the loop.
void DrawStudioFog(Vector3 haze, float redness, float seconds)
{
    float horizonLine = SCREEN_HEIGHT * 0.65f;
    auto shade = [redness](Vector3 purple, Vector3 red) {
        return purple + redness * (red - purple);
    };
    Vector3 overhead = shade(Vector3{0.025f, 0.006f, 0.045f}, Vector3{0.035f, 0.004f, 0.008f});
    const float top[4] = {overhead.x, overhead.y, overhead.z, 1.0f};
    const float middle[4] = {(overhead.x + haze.x) * 0.5f, (overhead.y + haze.y) * 0.5f, (overhead.z + haze.z) * 0.5f, 1.0f};
    const float horizon[4] = {haze.x, haze.y, haze.z, 1.0f};
    DrawScreenQuad(0.0f, 0.0f, SCREEN_WIDTH, horizonLine * 0.55f, top, middle);
    DrawScreenQuad(0.0f, horizonLine * 0.55f, SCREEN_WIDTH, horizonLine, middle, horizon);
    DrawScreenQuad(0.0f, horizonLine, SCREEN_WIDTH, SCREEN_HEIGHT, horizon, middle);
    if (smokeTexture == 0 || softDot == 0)
        return;
    glEnable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    // The clouds: three depths, the far ones small and slow, the near ones large and quicker, each turning.
    glBindTexture(GL_TEXTURE_2D, smokeTexture);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    const Vector3 cloudHues[3][2] = {{{0.42f, 0.16f, 0.7f}, {0.6f, 0.08f, 0.1f}},
                                     {{0.7f, 0.2f, 0.75f}, {0.85f, 0.15f, 0.12f}},
                                     {{0.35f, 0.25f, 0.85f}, {0.7f, 0.1f, 0.2f}}};
    for (int depth = 0; depth < 3; depth++) {
        auto layer = static_cast<float>(depth);
        Vector3 hue = shade(cloudHues[depth][0], cloudHues[depth][1]);
        float size = 360.0f + 220.0f * layer;
        float speed = 5.0f + 8.0f * layer;
        for (int cloud = 0; cloud < 5; cloud++) {
            auto index = static_cast<float>(cloud);
            float span = SCREEN_WIDTH + size;
            float x = std::fmod(index * span / 5.0f + seconds * speed + 10.0f * span, span) - size;
            float y = horizonLine * (0.1f + 0.17f * index) - size * 0.3f + 30.0f * std::sin(seconds * 0.12f + index * 1.7f + layer);
            float turn = seconds * (0.04f + 0.02f * layer) * (cloud % 2 == 0 ? 1.0f : -1.0f) + index * 1.3f + layer;
            float swell = 1.0f + 0.12f * std::sin(seconds * 0.2f + index + layer * 2.0f);
            glColor4f(hue.x, hue.y, hue.z, 0.24f - 0.04f * layer);
            DrawTurnedQuad(x, y, x + size * 1.6f * swell, y + size * swell, turn, 1.6f);
        }
    }
    // Dark lanes of dust drifting across the clouds.
    glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
    for (int lane = 0; lane < 3; lane++) {
        auto index = static_cast<float>(lane);
        float width = 700.0f + 200.0f * index;
        float span = SCREEN_WIDTH + width;
        float x = std::fmod(index * span / 3.0f - seconds * (7.0f + 4.0f * index) + 10.0f * span, span) - width;
        float y = 60.0f + 120.0f * index;
        glColor4f(0.0f, 0.0f, 0.0f, 0.45f);
        DrawTurnedQuad(x, y, x + width, y + width * 0.3f, seconds * 0.03f + index * 2.0f, 1.3f);
    }
    // Glowing cores within the clouds, breathing.
    glBindTexture(GL_TEXTURE_2D, softDot);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    Vector3 coreHue = shade(Vector3{0.95f, 0.6f, 1.0f}, Vector3{1.0f, 0.45f, 0.3f});
    for (int core = 0; core < 4; core++) {
        auto index = static_cast<float>(core);
        float x = SCREEN_WIDTH * (0.12f + 0.25f * index) + 120.0f * std::sin(seconds * 0.05f + 2.3f * index);
        float y = horizonLine * (0.2f + 0.15f * static_cast<float>(core % 3)) + 40.0f * std::sin(seconds * 0.07f + index);
        float radius = 90.0f + 40.0f * static_cast<float>(core % 2);
        float strength = 0.3f + 0.12f * std::sin(seconds * 0.6f + 1.9f * index);
        glColor4f(coreHue.x, coreHue.y, coreHue.z, strength);
        render::DrawTexturedQuad(x - radius * 1.6f, y - radius, x + radius * 1.6f, y + radius, 0.0f, 0.0f, 1.0f, 1.0f);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

// Faint stars twinkling over the nebula above the horizon, fewer in the red light (redness), seconds into the loop: two
// pixels square each, added.
constexpr int NEBULA_STARS = 160;

float StarRandom(int star, int which)
{
    uint32_t value = static_cast<uint32_t>(star) * 2654435761u + static_cast<uint32_t>(which) * 40503u + 977u;
    value ^= value >> 15;
    value *= 2246822519u;
    value ^= value >> 13;
    return static_cast<float>(value & 0xFFFF) / 65535.0f;
}

void DrawStars(float redness, float seconds)
{
    float horizonLine = SCREEN_HEIGHT * 0.65f;
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int star = 0; star < NEBULA_STARS; star++) {
        float twinkle = 0.6f + 0.4f * std::sin(seconds * (1.0f + 2.0f * StarRandom(star, 3)) + 6.3f * StarRandom(star, 4));
        float height = StarRandom(star, 2);
        float level = (0.1f + 0.25f * StarRandom(star, 5)) * twinkle * (1.0f - 0.6f * redness) * (1.0f - height);
        float x = SCREEN_WIDTH * StarRandom(star, 1);
        float y = horizonLine * 0.9f * height;
        render::SetBatchColour(level * 0.9f, level * 0.85f, level, 1.0f);
        render::AddBatchVertex(x, y, 0.0f, 0.0f);
        render::AddBatchVertex(x + 2.0f, y, 0.0f, 0.0f);
        render::AddBatchVertex(x + 2.0f, y + 2.0f, 0.0f, 0.0f);
        render::AddBatchVertex(x, y + 2.0f, 0.0f, 0.0f);
    }
    render::DrawBatch(GL_QUADS, 0);
    glDisable(GL_BLEND);
}

// Draws the studio into backdropTarget for this frame (haze the floor's fog colour, redness of the way to the red
// light, seconds into the loop).
void DrawStudioTarget(Vector3 haze, float redness, float seconds)
{
    if (backdropTarget.framebuffer == 0)
        return;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, backdropTarget.framebuffer);
    glViewport(0, 0, BACKDROP_WIDTH, BACKDROP_HEIGHT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    DrawStudioFog(haze, redness, seconds);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
}

// The studio (DrawStudioTarget) stretched over a viewport of width x height, its stars over it (redness of the way to
// the red light, seconds into the loop). When behindDrawn, it goes behind what is drawn already (at the far end of the
// depth range, depth tested, the floor's pixels not filled a second time); else over everything.
void DrawBackdrop(int width, int height, bool behindDrawn, float redness, float seconds)
{
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    if (behindDrawn) {
        // Just short of the far plane, so the quad is not clipped at it: the depth 0.999995.
        glTranslatef(0.0f, 0.0f, -0.99999f);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, backdropTarget.texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    // The target's rows run from the bottom of the view up; this projection runs down.
    render::DrawTexturedQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f, 1.0f, 1.0f, 0.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
    DrawStars(redness, seconds);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
}

void DrawLines(const std::vector<LineVertex> &vertices, float width)
{
    if (vertices.empty())
        return;
    glLineWidth(width);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(LineVertex), vertices.data()->position);
    glColorPointer(4, GL_FLOAT, sizeof(LineVertex), vertices.data()->colour);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(vertices.size()));
    render::CountDraw(0);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glLineWidth(1.0f);
}

// The floor's top in one pass (marble, bump-lit, the reflection under it, the haze), writing depth pushed back a little
// so the objects squashed flat on it stay in front (on the screen); then the board's front edge.
void DrawFloor(const FloorLook &look, const scene::WetStone &marble, GLuint reflection, float light, bool intoTarget)
{
    // A target has no depth buffer; nothing is drawn under the floor there.
    if (intoTarget)
        glDisable(GL_DEPTH_TEST);
    else
        glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 8.0f);
    scene::DrawWetFloor(marble, reflection, floorBuffer, static_cast<GLuint>(floorTop.size()), floorIndices,
                        scene::WetFloorLight{look.shine * light, look.haze * light, look.hazeStart, look.hazeEnd});
    if (!floorFront.empty()) {
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(3, GL_FLOAT, sizeof(LineVertex), floorFront.data()->position);
        glColorPointer(4, GL_FLOAT, sizeof(LineVertex), floorFront.data()->colour);
        glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(floorFront.size()));
        render::CountDraw(2);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
}


// A soft shadow under an object and the light its glass throws around it, on the floor at height.
void DrawShadow(const GlassObject &object, float floorHeight, Vector3 glassLight)
{
    float above = std::max(floorHeight - (object.centre.y + object.radius * 0.6f), 0.0f);
    float strength = 0.75f * std::clamp(1.0f - above / 9000.0f, 0.0f, 1.0f);
    float size = object.radius * (1.15f + above / 6000.0f);
    if (strength <= 0.0f)
        return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, softDot);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    auto quad = [&](float radius) {
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 0.0f);
        glVertex3f(object.centre.x - radius, floorHeight, object.centre.z - radius);
        glTexCoord2f(1.0f, 0.0f);
        glVertex3f(object.centre.x + radius, floorHeight, object.centre.z - radius);
        glTexCoord2f(1.0f, 1.0f);
        glVertex3f(object.centre.x + radius, floorHeight, object.centre.z + radius);
        glTexCoord2f(0.0f, 1.0f);
        glVertex3f(object.centre.x - radius, floorHeight, object.centre.z + radius);
        glEnd();
    };
    glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.0f, 0.0f, 0.0f, strength);
    quad(size);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glColor4f(glassLight.x, glassLight.y, glassLight.z, strength * 0.5f);
    quad(size * 0.55f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// Draws the glass in one pass: body, refraction and the studio's reflection, through the combiners.
void DrawGlassVertices(const std::vector<GlassVertex> &vertices)
{
    if (vertices.empty())
        return;
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(GlassVertex), vertices.data()->position);
    glNormalPointer(GL_FLOAT, sizeof(GlassVertex), vertices.data()->normal);
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glColorPointer(4, GL_FLOAT, sizeof(GlassVertex), vertices.data()->body);
    glSecondaryColorPointer(3, GL_FLOAT, sizeof(GlassVertex), vertices.data()->shine);
    glClientActiveTexture(GL_TEXTURE1);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(4, GL_FLOAT, sizeof(GlassVertex), vertices.data()->behind);
    glClientActiveTexture(GL_TEXTURE0);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
    render::CountDraw(static_cast<int>(vertices.size() / 3));
    glClientActiveTexture(GL_TEXTURE1);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glClientActiveTexture(GL_TEXTURE0);
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

// Unit 0 reads the studio along each vertex's reflected view (GL_REFLECTION_MAP coordinates into the cube map).
void BeginStudio(GLuint studio)
{
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_CUBE_MAP);
    glBindTexture(GL_TEXTURE_CUBE_MAP, studio);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    for (GLenum coordinate : {GL_S, GL_T, GL_R})
        glTexGeni(coordinate, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glEnable(GL_TEXTURE_GEN_R);
}

void EndStudio()
{
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glDisable(GL_TEXTURE_CUBE_MAP);
}

// The glass in one pass through the register combiners, for blending as GL_ONE, GL_ONE_MINUS_SRC_ALPHA:
//   colour = behind (unit 1, read where the face bends it) x primary x 4 x refraction (the refracted scene, tinted by
//            the face) + studio x secondary (the tinted Fresnel reflection) + primary (the body and its glow),
//   alpha = the primary's (how much the face covers what is behind it, its refracted share included).
// refraction is 0 where nothing is refracted (far faces, the mirror image, glass that does not refract): then unit 1
// is off and stage 0 reads nothing, which spares the GPU the behind texture's reads over all that glass.
void BeginGlassCombiners(float refraction)
{
    const GLfloat refractionShare[4] = {refraction, refraction, refraction, 1.0f};
    glActiveTexture(GL_TEXTURE1);
    if (refraction > 0.0f)
        glEnable(GL_TEXTURE_2D);
    else
        glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, refractionShare);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 3);
    // 0: behind x primary x 4 into spare 1; alpha the primary's into spare 0.
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, refraction > 0.0f ? GL_TEXTURE1_ARB : GL_ZERO, GL_UNSIGNED_IDENTITY_NV,
                      GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_SCALE_BY_FOUR_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // 1: spare 1 x refraction + studio x secondary.
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_D_NV, GL_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // 2: + primary.
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_C_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glEnable(GL_REGISTER_COMBINERS_NV);
}

// Which side of an object to draw: its far faces, its near faces with their reflections and edges, or both.
enum class GlassSide : uint8_t {
    BACK,
    FRONT,
    BOTH,
};

// Where and how a pass draws the glass: mirrored in the floor (at floorHeight), into a target (which has no depth
// buffer) or on the screen, dimmed by light, reflecting studio, and refracting behind (a texture that is not the target
// drawn into).
struct GlassPass {
    bool mirrored;
    bool intoTarget;
    float floorHeight;
    float light;
    GLuint studio;
    GLuint behind;
};

// Multiplies what is behind vertices' faces by filter: coloured glass tinting what is seen through it.
void FilterThroughFaces(const std::vector<GlassVertex> &vertices, Vector3 filter)
{
    if (vertices.empty())
        return;
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_ZERO, GL_SRC_COLOR);
    glColor4f(filter.x, filter.y, filter.z, 1.0f);
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(GlassVertex), vertices.data()->position);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
    render::CountDraw(static_cast<int>(vertices.size() / 3));
    glDisableClientState(GL_VERTEX_ARRAY);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

// Draws one side of object over what is there (depth tested on the screen, never written).
void DrawGlass(const GlassObject &object, GlassSide side, const GlassPass &pass)
{
    AddObjectFaces(object, pass.mirrored, pass.floorHeight, pass.light, 1.0f);
    if (pass.intoTarget)
        glDisable(GL_DEPTH_TEST);
    else
        glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glShadeModel(GL_SMOOTH);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    if (side != GlassSide::BACK && !pass.mirrored && object.filter.x + object.filter.y + object.filter.z < 3.0f)
        FilterThroughFaces(frontFaces, object.filter);
    glActiveTexture(GL_TEXTURE1);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, pass.behind);
    BeginStudio(pass.studio);
    if (side != GlassSide::FRONT) {
        BeginGlassCombiners(0.0f);
        DrawGlassVertices(backFaces);
    }
    if (side != GlassSide::BACK) {
        BeginGlassCombiners(pass.mirrored ? 0.0f : object.refraction);
        DrawGlassVertices(frontFaces);
    }
    glDisable(GL_REGISTER_COMBINERS_NV);
    EndStudio();
    glActiveTexture(GL_TEXTURE1);
    glDisable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    if (side != GlassSide::BACK) {
        glBlendFunc(GL_ONE, GL_ONE);
        DrawLines(edgeLines, 1.0f);
    }
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

// Whether the small object is inside the large one (then drawn between the large one's far and near sides).
bool SmallInsideLarge(const GlassObject &small, const GlassObject &large)
{
    float apart = xodk::math::Length(small.centre - large.centre);
    return apart + small.radius * 0.5f < large.radius;
}

// The objects in an order that keeps the glass in front over the glass behind: when the small one is inside the large
// one, the large one's far side, the small one, then the large one's near side; else the farther one first.
void DrawObjects(const GlassObject *small, const GlassObject *large, const GlassPass &pass)
{
    if (small != nullptr && large != nullptr) {
        if (SmallInsideLarge(*small, *large)) {
            DrawGlass(*large, GlassSide::BACK, pass);
            DrawGlass(*small, GlassSide::BOTH, pass);
            DrawGlass(*large, GlassSide::FRONT, pass);
            return;
        }
        if (small->centre.z > large->centre.z)
            std::swap(small, large);
        DrawGlass(*large, GlassSide::BOTH, pass);
        DrawGlass(*small, GlassSide::BOTH, pass);
        return;
    }
    if (small != nullptr)
        DrawGlass(*small, GlassSide::BOTH, pass);
    if (large != nullptr)
        DrawGlass(*large, GlassSide::BOTH, pass);
}

// What DrawObjects draws before the small object: the large one's far side when the small one is inside it, all of it
// when it is farther.
void DrawBehindSmall(const GlassObject &small, const GlassObject *large, const GlassPass &pass)
{
    if (large == nullptr)
        return;
    if (SmallInsideLarge(small, *large))
        DrawGlass(*large, GlassSide::BACK, pass);
    else if (large->centre.z > small.centre.z)
        DrawGlass(*large, GlassSide::BOTH, pass);
}

// The glow's sources into the first glow target, over black: each object's edges only. Nothing of its faces: blurred
// over them it would soften the glass, which stays sharp.
void DrawGlowSources(const GlassObject *small, const GlassObject *large, float light)
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, glowTargets[0].framebuffer);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    SetUpCamera(GLOW_WIDTH, GLOW_HEIGHT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (const GlassObject *object : {small, large}) {
        if (object == nullptr)
            continue;
        AddObjectFaces(*object, false, FLOOR_HEIGHT, light, object->edgeGlow);
        DrawLines(edgeLines, 1.0f);
    }
    glDisable(GL_BLEND);
}

// The part of the screen (0 to 1 each way from the bottom left) the glow of objects can reach: their points' box,
// widened by the blur's reach; the whole screen when a point is not in front of the eye.
struct ScreenBox {
    float left = 0.0f;
    float bottom = 0.0f;
    float right = 1.0f;
    float top = 1.0f;
};

ScreenBox GlowBox(std::initializer_list<const GlassObject *> objects)
{
    // The blur spreads a few texels of the glow's target each way, its bilinear upscaling one more.
    constexpr float REACH_X = 5.0f / GLOW_WIDTH;
    constexpr float REACH_Y = 5.0f / GLOW_HEIGHT;
    ScreenBox box{1.0f, 1.0f, 0.0f, 0.0f};
    for (const GlassObject *object : objects) {
        if (object == nullptr)
            continue;
        for (const Vector3 &point : object->points) {
            if (point.z < 100.0f)
                return ScreenBox{};
            float screen[2];
            ScreenPosition(point, screen);
            box.left = std::min(box.left, screen[0]);
            box.right = std::max(box.right, screen[0]);
            box.bottom = std::min(box.bottom, screen[1]);
            box.top = std::max(box.top, screen[1]);
        }
    }
    box.left = std::clamp(box.left - REACH_X, 0.0f, 1.0f);
    box.right = std::clamp(box.right + REACH_X, 0.0f, 1.0f);
    box.bottom = std::clamp(box.bottom - REACH_Y, 0.0f, 1.0f);
    box.top = std::clamp(box.top + REACH_Y, 0.0f, 1.0f);
    return box;
}

// Blurs the glow and adds it over box of the screen (outside it the glow is black, and adding black costs the same
// fill as adding light); with smoke (a texture of the screen's smoke, scene::BeginSmallSmoke), adds that in the same
// pass, over the whole screen.
void ComposeGlow(float strength, const ScreenBox &box, GLuint smoke)
{
    constexpr float STEP_X = 1.0f / GLOW_WIDTH;
    constexpr float STEP_Y = 1.0f / GLOW_HEIGHT;
    BlurGlow(glowTargets[0], glowTargets[1], STEP_X, 0.0f);
    BlurGlow(glowTargets[1], glowTargets[0], 0.0f, STEP_Y);
    BeginFlat(0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glColor4f(strength, strength, strength, 1.0f);
    if (smoke != 0) {
        // Unit 1 adds the smoke to the glow (times strength) from unit 0.
        glActiveTexture(GL_TEXTURE1);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, smoke);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, glowTargets[0].texture);
        const float corners[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
        glBegin(GL_QUADS);
        for (const float *corner : corners) {
            glMultiTexCoord2f(GL_TEXTURE0, corner[0], corner[1]);
            glMultiTexCoord2f(GL_TEXTURE1, corner[0], corner[1]);
            glVertex2f(corner[0], corner[1]);
        }
        glEnd();
        glActiveTexture(GL_TEXTURE1);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glDisable(GL_TEXTURE_2D);
        glActiveTexture(GL_TEXTURE0);
    } else if (box.right > box.left && box.top > box.bottom) {
        glBindTexture(GL_TEXTURE_2D, glowTargets[0].texture);
        glBegin(GL_QUADS);
        glTexCoord2f(box.left, box.bottom);
        glVertex2f(box.left, box.bottom);
        glTexCoord2f(box.right, box.bottom);
        glVertex2f(box.right, box.bottom);
        glTexCoord2f(box.right, box.top);
        glVertex2f(box.right, box.top);
        glTexCoord2f(box.left, box.top);
        glVertex2f(box.left, box.top);
        glEnd();
    }
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// Darkens the whole screen to light (the 1993 palette fades).
void DrawFade(float light)
{
    if (light >= 1.0f)
        return;
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f - light};
    DrawScreenQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, black, black);
    glDisable(GL_BLEND);
}

// The flash into TUNNELI: the screen brightens to white over the part's last FLASH_OUT_SECONDS, where the 1993 screen
// faded to black; TUNNELI fades out of the white.
constexpr double FLASH_OUT_SECONDS = 0.3;

void DrawFlashOut(double secondsLeft)
{
    if (secondsLeft >= FLASH_OUT_SECONDS)
        return;
    auto rise = static_cast<float>(1.0 - std::max(secondsLeft, 0.0) / FLASH_OUT_SECONDS);
    float level = rise * rise;
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    const float white[4] = {level, level, level * 0.95f, 1.0f};
    DrawScreenQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, white, white);
    glDisable(GL_BLEND);
}

// Leaves the GL as the next part expects it.
void RestoreState()
{
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_TEXTURE_CUBE_MAP);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_DEPTH_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

// --- Preparing the textures

scene::WetStone marbleTextures;
// The studio from the white light to the red in steps, so the glass's reflections change with the red light's roll-in.
constexpr int STUDIO_STEPS = 5;
GLuint studioTextures[STUDIO_STEPS] = {};
// What the preparation works out ahead (demo/preparation.hpp), until it is made textures; its last step.
scene::WetStoneTexels marbleTexels;
std::array<std::vector<uint8_t>, STUDIO_STEPS> studioTexels;
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;
bool glowReady = false;
render::RenderTarget reflectionTarget;

render::RenderTarget behindTarget;     // the room and the glass behind the small object, for it to refract
render::RenderTarget redBehindTarget;  // the same, smaller, in the red light

// The glass seen in the wet floor is drawn this much brighter, as the clear glass alone mirrors faintly.
constexpr float REFLECTED_GLASS_GAIN = 2.5f;

// The glow round the glass's edges, added over the scene.
constexpr float GLOW_STRENGTH = 1.2f;

// Both objects' own faint light (a share of their light), and how much brighter their edges are in the glow than on the
// screen: a tight light round the sharp lines.
constexpr float GLASS_EMISSION = 0.05f;
constexpr float EDGE_GLOW = 2.0f;

// The small object's glass, the same in the white light and the red: clear glass in milky white (soft, a little more
// covering, so they turn red inside the red object), green and blue panels, in turn round its 24 faces (so each of its
// points shows all three), with a faint light of its own, bending and tinting what is behind it, its rims brighter
// where it is seen edge on; its edges fine lines in its panels' colours, haloed in the glow.
void LookOfSmall(GlassObject &object)
{
    object.tints[0] = Vector3{0.8f, 0.82f, 0.86f};
    object.tints[1] = Vector3{0.12f, 1.0f, 0.25f};
    object.tints[2] = Vector3{0.12f, 0.3f, 1.0f};
    object.tintCount = 3;
    object.tintOpacity[0] = 0.07f;
    object.tintOpacity[1] = 0.0f;
    object.tintOpacity[2] = 0.0f;
    object.ambient = 0.45f;
    object.backOpacity = 0.05f;
    object.frontOpacity = 0.083f;
    object.grazingOpacity = 0.35f;
    object.emission = GLASS_EMISSION;
    object.refraction = 0.45f;
    object.edgeColour = Vector3{0.05f, 0.05f, 0.06f};
    object.edgeTint = 0.3f;
    object.filter = Vector3{1.0f, 1.0f, 1.0f};
    object.edgeGlow = EDGE_GLOW;
}

// The large object's red glass: dim and clear, with the small one's faint light of its own.
void LookOfLarge(GlassObject &object)
{
    object.tints[0] = Vector3{0.8f, 0.08f, 0.05f};
    object.tints[1] = Vector3{0.58f, 0.03f, 0.04f};
    object.tints[2] = object.tints[0];
    object.tintCount = 2;
    object.tintOpacity[0] = 0.0f;
    object.tintOpacity[1] = 0.0f;
    object.tintOpacity[2] = 0.0f;
    object.ambient = 0.2f;
    object.backOpacity = 0.3f;
    object.frontOpacity = 0.29f;
    object.grazingOpacity = 0.5f;
    object.emission = GLASS_EMISSION;
    object.refraction = 0.0f;
    object.edgeColour = Vector3{0.3f, 0.08f, 0.06f};
    object.edgeTint = 0.0f;
    object.filter = Vector3{1.0f, 0.45f, 0.4f};
    object.edgeGlow = EDGE_GLOW;
}

// The light the small object's glass throws on the floor, a mix of its three colours.
const Vector3 SMALL_GLASS_LIGHT{0.55f, 0.6f, 0.75f};

// The room into a viewport of width x height: the backdrop, the floor (if any), the shadows on it and the smoke over it
// (as much as redness has rolled in, drifting by seconds into the loop). On the screen with smokeForGlow the smoke is
// left in smokeTarget for ComposeGlow to add instead; true when it was.
bool DrawRoom(float redness, const FloorLook *floor, float floorHeight, float light, const GlassObject *small, const GlassObject *large, int width,
              int height, bool intoTarget, float seconds, bool smokeForGlow)
{
    // On the screen the backdrop goes in after the floor, behind it: targets have no depth buffer.
    bool backdropBehind = !intoTarget && floor != nullptr;
    if (!backdropBehind)
        DrawBackdrop(width, height, false, redness, seconds);
    SetUpCamera(width, height);
    if (floor == nullptr)
        return false;
    DrawFloor(*floor, marbleTextures, reflectionTarget.texture, light, intoTarget);
    if (backdropBehind) {
        DrawBackdrop(width, height, true, redness, seconds);
        SetUpCamera(width, height);
    }
    glDisable(GL_DEPTH_TEST);
    if (small != nullptr)
        DrawShadow(*small, floorHeight, SMALL_GLASS_LIGHT);
    if (large != nullptr)
        DrawShadow(*large, floorHeight, Vector3{1.0f, 0.15f, 0.08f});
    if (redness <= 0.0f)
        return false;
    // On the screen the smoke is drawn small; a target is small already.
    if (intoTarget || smokeTarget.framebuffer == 0) {
        DrawSmoke(floorHeight, redness, seconds, light);
        return false;
    }
    scene::BeginSmallSmoke(smokeTarget);
    SetUpCamera(SMOKE_TARGET_WIDTH, SMOKE_TARGET_HEIGHT);
    DrawSmoke(floorHeight, redness, seconds, light);
    if (smokeForGlow) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
        SetUpCamera(width, height);
        return true;
    }
    scene::AddSmallSmoke(smokeTarget, width, height);
    SetUpCamera(width, height);
    return false;
}

void DrawScene(double tick, float floorDropShare, bool loopRunning)
{
    float light = loopRunning ? LightAt(tick) : 1.0f;
    float redness = loopRunning ? RednessAt(tick) : 0.0f;
    float sinking = loopRunning ? SinkingAt(tick) : 0.0f;
    auto seconds = static_cast<float>(tick / demo::VGA_HZ);
    float floorHeight = Mix(FLOOR_HEIGHT * floorDropShare, RED_FLOOR_HEIGHT, sinking);

    GlassObject small{};
    GlassObject large{};
    bool smallShown = false;
    bool largeShown = false;
    if (loopRunning) {
        ScriptTick script = ScriptAt(tick);
        Placement placement = PlaceObjects(tick, script.height);
        auto frame = static_cast<float>(tick);
        smallShown = script.smallScale.x > 4.0f;
        largeShown = frame > LARGE_OBJECT_TICK && script.largeScale > 4.0f;
        small.centre = placement.smallCentre;
        small.radius = 8500.0f * script.smallScale.x / 512.0f;
        PlacePoints(small, SMALL_POINTS, MakeRotation(32.0f * frame, 7.0f * frame), script.smallScale,
                    frame < LARGE_OBJECT_TICK ? floorHeight : std::numeric_limits<float>::max());
        LookOfSmall(small);
        large.centre = placement.largeCentre;
        large.radius = 10395.0f * script.largeScale / 512.0f;
        PlacePoints(large, LARGE_POINTS, MakeRotation(-32.0f * frame / 3.0f, -7.0f * frame / 3.0f),
                    Vector3{script.largeScale, script.largeScale, script.largeScale}, std::numeric_limits<float>::max());
        LookOfLarge(large);
    }
    const GlassObject *smallObject = smallShown ? &small : nullptr;
    const GlassObject *largeObject = largeShown ? &large : nullptr;
    GLuint studio = studioTextures[static_cast<int>(redness * (STUDIO_STEPS - 1) + 0.5f)];

    FloorLook look = BlendLooks(redness, sinking);
    const FloorLook *floor = floorDropShare > 0.0f ? &look : nullptr;
    if (floor != nullptr)
        BuildFloor(redness, sinking, floorHeight);
    DrawStudioTarget(look.haze * light, redness, seconds);

    // In the red light the small object is inside the large one, which fills the screen: what it refracts is drawn
    // smaller there, as the frame has no time to spare.
    const render::RenderTarget &behind = redness > 0.5f ? redBehindTarget : behindTarget;

    // The glass mirrored in the floor, into the reflection's target.
    if (floor != nullptr && reflectionTarget.framebuffer != 0) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, reflectionTarget.framebuffer);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        SetUpCamera(REFLECTION_WIDTH, REFLECTION_HEIGHT);
        DrawObjects(smallObject, largeObject, GlassPass{true, true, floorHeight, light * REFLECTED_GLASS_GAIN, studio, behind.texture});
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    }
    // What is behind the small object, into the target it refracts.
    if (smallObject != nullptr && behind.framebuffer != 0) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, behind.framebuffer);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        DrawRoom(redness, floor, floorHeight, light, smallObject, largeObject, behind.width, behind.height, true, seconds, false);
        DrawBehindSmall(small, largeObject, GlassPass{false, true, floorHeight, light, studio, reflectionTarget.texture});
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    }

    // The backdrop covers the whole screen: only the depth needs clearing.
    glClear(GL_DEPTH_BUFFER_BIT);
    // The smoke is added with the glow, in one pass over the screen rather than two (over the glass rather than behind
    // it, which its faint low banks hardly show): a second full-screen pass does not fit the red light's frame.
    bool glowDrawn = glowReady && (smallObject != nullptr || largeObject != nullptr);
    bool smokeLeft = DrawRoom(redness, floor, floorHeight, light, smallObject, largeObject, SCREEN_WIDTH, SCREEN_HEIGHT, false, seconds, glowDrawn);
    DrawObjects(smallObject, largeObject, GlassPass{false, false, floorHeight, light, studio, behind.texture});
    if (glowDrawn) {
        DrawGlowSources(smallObject, largeObject, light);
        ComposeGlow(GLOW_STRENGTH, GlowBox({smallObject, largeObject}), smokeLeft ? smokeTarget.texture : 0);
    }
    DrawFade(light);
}

// The render targets and the smoke, a moment each to allocate: one a frame while the title picture still stands, so
// no frame of it is held long enough to show.
constexpr int TARGET_STEPS = 4;
int targetsMade = 0;

void MakeNextTarget()
{
    if (targetsMade >= TARGET_STEPS)
        return;
    if (targetsMade == 0) {
        reflectionTarget = render::CreateRenderTarget(REFLECTION_WIDTH, REFLECTION_HEIGHT);
    } else if (targetsMade == 1) {
        behindTarget = render::CreateRenderTarget(BEHIND_WIDTH, BEHIND_HEIGHT);
        redBehindTarget = render::CreateRenderTarget(BEHIND_WIDTH / 2, BEHIND_HEIGHT / 2);
        backdropTarget = render::CreateRenderTarget(BACKDROP_WIDTH, BACKDROP_HEIGHT);
        smokeTarget = render::CreateRenderTarget(SMOKE_TARGET_WIDTH, SMOKE_TARGET_HEIGHT);
    } else if (targetsMade == 2) {
        smokeTexture = scene::MakeSmokeTexture();
    } else {
        glowReady = MakeGlowTarget(glowTargets[0]) && MakeGlowTarget(glowTargets[1]);
    }
    targetsMade++;
    RestoreState();
}

}  // namespace

namespace parts {

void PrepareGlenz()
{
    if (prepared)
        return;
    prepared = true;
    demo::preparation::RunInBackground([] {
        marbleTexels = scene::MakeWetStoneTexels(MARBLE, MARBLE_SIZE);
        for (int step = 0; step < STUDIO_STEPS; step++)
            studioTexels[static_cast<size_t>(step)] = MakeStudioTexels(static_cast<float>(step) / (STUDIO_STEPS - 1));
    });
    demo::preparation::RunBetweenFrames([] {
        marbleTextures = scene::UploadWetStone(marbleTexels);
        marbleTexels = scene::WetStoneTexels{};
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        for (int step = 0; step < STUDIO_STEPS; step++) {
            studioTextures[step] = UploadStudio(studioTexels[static_cast<size_t>(step)]);
            studioTexels[static_cast<size_t>(step)] = std::vector<uint8_t>();
        }
    });
}

void StartGlenz()
{
    PrepareGlenz();
    demo::preparation::Finish(preparedTicket);
    RunScript();
    FindEdges();
    title = &render::LoadPicture(TITLE_PICTURE);
    floorBuiltHeight = -1.0f;
    softDot = render::MakeSoftDotTexture(64);
    targetsMade = 0;
    RestoreState();
}

void DrawGlenz(const demo::PartTime &time)
{
    if (time.seconds < FLOOR_START_SECONDS) {
        MakeNextTarget();
        double closing = (time.seconds - CLOSE_START_SECONDS) * demo::VGA_HZ;
        float grey = closing > 0.0 ? std::min(static_cast<float>(closing), 32.0f) / 32.0f : 0.0f;
        DrawPicture(static_cast<float>(time.seconds), grey, ReadTable(topBar, closing), ReadTable(bottomBar, closing));
        RestoreState();
        return;
    }
    while (targetsMade < TARGET_STEPS)
        MakeNextTarget();
    double dropTick = (time.seconds - FLOOR_START_SECONDS) * demo::VGA_HZ;
    double loopTick = (time.seconds - LOOP_START_SECONDS) * demo::VGA_HZ;
    DrawScene(loopTick, ReadTable(floorDrop, dropTick), loopTick >= 0.0);
    DrawFlashOut(time.length - time.seconds);
    RestoreState();
}

void StopGlenz()
{
    prepared = false;
    render::ReleasePicture(TITLE_PICTURE);
    title = nullptr;
    scene::DeleteWetStone(marbleTextures);
    render::FreeRenderTarget(reflectionTarget);
    render::FreeRenderTarget(behindTarget);
    render::FreeRenderTarget(redBehindTarget);
    render::FreeRenderTarget(backdropTarget);
    render::FreeRenderTarget(smokeTarget);
    glDeleteBuffers(1, &floorBuffer);
    floorBuffer = 0;
    floorBuiltHeight = -1.0f;
    glDeleteTextures(STUDIO_STEPS, studioTextures);
    glDeleteTextures(1, &softDot);
    glDeleteTextures(1, &smokeTexture);
    smokeTexture = 0;
    for (GLuint &studio : studioTextures)
        studio = 0;
    softDot = 0;
    if (glowReady) {
        DeleteGlowTarget(glowTargets[0]);
        DeleteGlowTarget(glowTargets[1]);
    }
    glowReady = false;
}

}  // namespace parts
