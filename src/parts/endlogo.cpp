// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// ENDLOGO remastered: Future Crew's rings. The 1993 part (PSI's END/END.C, the port's endlogo.cpp) turns the screen white,
// holds it 34 ticks, then fades from white into a pre-rendered picture of two thick eight-sided steel rings lying one on
// the other, "FUTURE" raised on the faces of the one behind and "CREW" on the one in front, over 129 ticks; it holds the
// picture until the music's cue and fades it to black over 64. Here the rings are the new picture of them (picture 10,
// loaded by RAYSCRL's start so no frame waits for it): pushed in slowly, two bands of light sweeping over the brushed steel, its highlights
// blooming. Without the picture they are real geometry: octagonal rings with chamfered edges and their letters standing
// out of the faces, steel-blue and polished, reflecting a studio of soft lights (a cube map), lit by a key light that
// sweeps and a rim light, turning slowly as the camera drifts. The white flash and both fades are on the 1993 ticks.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>
#include <xodk.hpp>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/glow_targets.hpp"
#include "render/picture.hpp"
#include "render/reflection_cube.hpp"

namespace {

using xodk::math::Matrix4;
using xodk::math::Vector3;

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr float PI = std::numbers::pi_v<float>;

// --- The 1993 timing, in ticks from the part's start

constexpr double WHITE_TICKS = 34.0;    // the white screen
constexpr double FADE_IN_TICKS = 129.0; // from white into the picture
constexpr double HOLD_END_SECONDS = 7.762;  // the music's cue: the fade to black starts
constexpr double FADE_OUT_TICKS = 64.0;

// --- Meshes

struct MeshVertex {
    float position[3];
    float normal[3];
};

// Triangles in a buffer object.
struct Mesh {
    std::vector<MeshVertex> vertices;
    GLuint buffer = 0;
    GLsizei count = 0;
};

void AddTriangle(Mesh &mesh, Vector3 a, Vector3 b, Vector3 c, Vector3 normal)
{
    for (Vector3 corner : {a, b, c})
        mesh.vertices.push_back(MeshVertex{{corner.x, corner.y, corner.z}, {normal.x, normal.y, normal.z}});
}

// A quad a, b, c, d (counter-clockwise seen from where normal points) as two triangles.
void AddQuad(Mesh &mesh, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 normal)
{
    AddTriangle(mesh, a, b, c, normal);
    AddTriangle(mesh, a, c, d, normal);
}

void UploadMesh(Mesh &mesh)
{
    glGenBuffers(1, &mesh.buffer);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.buffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(MeshVertex)), mesh.vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    mesh.count = static_cast<GLsizei>(mesh.vertices.size());
    mesh.vertices.clear();
}

void DrawMesh(const Mesh &mesh)
{
    glBindBuffer(GL_ARRAY_BUFFER, mesh.buffer);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(MeshVertex), nullptr);
    glNormalPointer(GL_FLOAT, sizeof(MeshVertex), reinterpret_cast<const void *>(sizeof(float) * 3));
    glDrawArrays(GL_TRIANGLES, 0, mesh.count);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void DeleteMesh(Mesh &mesh)
{
    glDeleteBuffers(1, &mesh.buffer);
    mesh = Mesh{};
}

// --- The ring: an octagon outside, round inside, its outer edges chamfered; its axis is y

constexpr int FACETS = 8;
constexpr int STEPS_A_FACET = 4;      // the round inside's steps under each facet
constexpr float OUTER_APOTHEM = 1.3f; // from the axis to the middle of a facet
constexpr float INNER_RADIUS = 0.92f;
constexpr float HALF_HEIGHT = 0.46f;
constexpr float CHAMFER = 0.07f;
constexpr float HALF_FACET_ANGLE = PI / FACETS;

// The facet's middle direction around the axis, from +z towards +x: facet 0 faces +z when offset is 0; an offset of a
// half turns the ring so an edge between two facets faces +z.
float FacetAngle(int facet, float offset)
{
    return 2.0f * PI * (static_cast<float>(facet) + offset) / FACETS;
}

Vector3 Around(float angle, float radius, float height)
{
    return Vector3{radius * std::sin(angle), height, radius * std::cos(angle)};
}

// The point at angle on the octagon of apothem whose facet facing facetAngle holds it.
Vector3 OnOctagon(float angle, float facetAngle, float apothem, float height)
{
    return Around(angle, apothem / std::cos(angle - facetAngle), height);
}

void AddRingFacet(Mesh &mesh, int facet, float offset)
{
    float middle = FacetAngle(facet, offset);
    Vector3 outward = Around(middle, 1.0f, 0.0f);
    Vector3 up{0.0f, 1.0f, 0.0f};
    Vector3 down{0.0f, -1.0f, 0.0f};
    Vector3 chamferUp = xodk::math::Normalize(outward + up);
    Vector3 chamferDown = xodk::math::Normalize(outward + down);
    float innerTop = OUTER_APOTHEM - CHAMFER;
    float faceTop = HALF_HEIGHT - CHAMFER;
    for (int step = 0; step < STEPS_A_FACET; step++) {
        float from = middle - HALF_FACET_ANGLE + 2.0f * HALF_FACET_ANGLE * static_cast<float>(step) / STEPS_A_FACET;
        float to = middle - HALF_FACET_ANGLE + 2.0f * HALF_FACET_ANGLE * static_cast<float>(step + 1) / STEPS_A_FACET;
        // The top and bottom faces, from the round inside to the chamfer.
        AddQuad(mesh, Around(from, INNER_RADIUS, HALF_HEIGHT), OnOctagon(from, middle, innerTop, HALF_HEIGHT), OnOctagon(to, middle, innerTop, HALF_HEIGHT),
                Around(to, INNER_RADIUS, HALF_HEIGHT), up);
        AddQuad(mesh, Around(to, INNER_RADIUS, -HALF_HEIGHT), OnOctagon(to, middle, innerTop, -HALF_HEIGHT), OnOctagon(from, middle, innerTop, -HALF_HEIGHT),
                Around(from, INNER_RADIUS, -HALF_HEIGHT), down);
        // The chamfers.
        AddQuad(mesh, OnOctagon(from, middle, innerTop, HALF_HEIGHT), OnOctagon(from, middle, OUTER_APOTHEM, faceTop),
                OnOctagon(to, middle, OUTER_APOTHEM, faceTop),
                OnOctagon(to, middle, innerTop, HALF_HEIGHT), chamferUp);
        AddQuad(mesh, OnOctagon(to, middle, innerTop, -HALF_HEIGHT), OnOctagon(to, middle, OUTER_APOTHEM, -faceTop),
                OnOctagon(from, middle, OUTER_APOTHEM, -faceTop), OnOctagon(from, middle, innerTop, -HALF_HEIGHT), chamferDown);
        // The round inside, facing the axis.
        Vector3 inwardFrom = Around(from, -1.0f, 0.0f);
        Vector3 inwardTo = Around(to, -1.0f, 0.0f);
        Vector3 a = Around(from, INNER_RADIUS, -HALF_HEIGHT);
        Vector3 b = Around(from, INNER_RADIUS, HALF_HEIGHT);
        Vector3 c = Around(to, INNER_RADIUS, HALF_HEIGHT);
        Vector3 d = Around(to, INNER_RADIUS, -HALF_HEIGHT);
        for (auto [corner, normal] : {std::pair{a, inwardFrom}, std::pair{b, inwardFrom}, std::pair{c, inwardTo}, std::pair{a, inwardFrom},
                                      std::pair{c, inwardTo}, std::pair{d, inwardTo}})
            mesh.vertices.push_back(MeshVertex{{corner.x, corner.y, corner.z}, {normal.x, normal.y, normal.z}});
    }
    // The flat outer face, in a grid so the lights' highlights fall smoothly across it.
    constexpr int ACROSS = 6;
    constexpr int DOWN = 4;
    for (int row = 0; row < DOWN; row++) {
        float top = faceTop - 2.0f * faceTop * static_cast<float>(row) / DOWN;
        float bottom = faceTop - 2.0f * faceTop * static_cast<float>(row + 1) / DOWN;
        for (int column = 0; column < ACROSS; column++) {
            float from = middle - HALF_FACET_ANGLE + 2.0f * HALF_FACET_ANGLE * static_cast<float>(column) / ACROSS;
            float to = middle - HALF_FACET_ANGLE + 2.0f * HALF_FACET_ANGLE * static_cast<float>(column + 1) / ACROSS;
            AddQuad(mesh, OnOctagon(from, middle, OUTER_APOTHEM, bottom), OnOctagon(to, middle, OUTER_APOTHEM, bottom),
                    OnOctagon(to, middle, OUTER_APOTHEM, top),
                    OnOctagon(from, middle, OUTER_APOTHEM, top), outward);
        }
    }
}

void BuildRing(Mesh &mesh, float offset)
{
    for (int facet = 0; facet < FACETS; facet++)
        AddRingFacet(mesh, facet, offset);
}

// --- The letters: strokes standing out of a facet

// A letter's strokes in its own box: x from 0 to its width, y from 0 (bottom) to 1 (top), each stroke a polyline.
using Stroke = std::vector<xodk::math::Vector2>;

struct Letter {
    float width;
    std::vector<Stroke> strokes;
};

constexpr float STROKE_WIDTH = 0.2f;
constexpr float LETTER_HEIGHT = 0.55f;  // against the ring's whole height of 0.92
constexpr float LETTER_GAP = 0.1f;      // between the two letters on a facet
constexpr float LETTER_DEPTH = 0.07f;
constexpr int ARC_STEPS = 10;

// An arc of the ellipse centred at (x, y) with radii across and up, from angle from to angle to (radians, 0 to the right,
// counter-clockwise).
Stroke Arc(float x, float y, float across, float up, float from, float to)
{
    Stroke points;
    for (int step = 0; step <= ARC_STEPS; step++) {
        float angle = from + (to - from) * static_cast<float>(step) / ARC_STEPS;
        points.push_back(xodk::math::Vector2{x + across * std::cos(angle), y + up * std::sin(angle)});
    }
    return points;
}

Letter MakeLetter(char character)
{
    using V = xodk::math::Vector2;
    const float half = STROKE_WIDTH / 2.0f;
    switch (character) {
    case 'C':
        return Letter{0.78f, {Arc(0.42f, 0.5f, 0.36f - half, 0.5f - half, 0.25f * PI, 1.75f * PI)}};
    case 'R': {
        Stroke bowl = {V{half, 1.0f - half}, V{0.42f, 1.0f - half}};
        Stroke curve = Arc(0.42f, 0.74f, 0.26f, 0.26f - half, 0.5f * PI, -0.5f * PI);
        bowl.insert(bowl.end(), curve.begin(), curve.end());
        bowl.push_back(V{half, 0.48f + half});
        return Letter{0.78f, {{V{half, 0.0f}, V{half, 1.0f}}, bowl, {V{0.38f, 0.5f}, V{0.72f, 0.0f}}}};
    }
    case 'E':
        return Letter{0.66f, {{V{half, 0.0f}, V{half, 1.0f}}, {V{half, 1.0f - half}, V{0.64f, 1.0f - half}}, {V{half, 0.5f}, V{0.52f, 0.5f}},
                              {V{half, half}, V{0.64f, half}}}};
    case 'W':
        return Letter{0.98f, {{V{half, 1.0f}, V{0.25f, half}, V{0.49f, 0.7f}, V{0.73f, half}, V{0.98f - half, 1.0f}}}};
    case 'F':
        return Letter{0.62f, {{V{half, 0.0f}, V{half, 1.0f}}, {V{half, 1.0f - half}, V{0.62f, 1.0f - half}}, {V{half, 0.52f}, V{0.5f, 0.52f}}}};
    case 'U': {
        Stroke shape = {V{half, 1.0f}, V{half, 0.4f}};
        Stroke curve = Arc(0.38f, 0.4f, 0.38f - half, 0.4f - half, PI, 2.0f * PI);
        shape.insert(shape.end(), curve.begin(), curve.end());
        shape.push_back(V{0.76f - half, 1.0f});
        return Letter{0.76f, {shape}};
    }
    default:  // 'T'
        return Letter{0.74f, {{V{0.0f, 1.0f - half}, V{0.74f, 1.0f - half}}, {V{0.37f, 1.0f}, V{0.37f, 0.0f}}}};
    }
}

// A box standing on the facet over the segment from to to (in the facet's plane: across, up), STROKE_WIDTH wide, its
// ends squared off half a width beyond, so polylines join without gaps.
void AddStrokeSegment(Mesh &mesh, Vector3 origin, Vector3 across, Vector3 up, Vector3 outward, xodk::math::Vector2 from, xodk::math::Vector2 to)
{
    float dx = to.x - from.x;
    float dy = to.y - from.y;
    float length = std::sqrt(dx * dx + dy * dy);
    if (length < 1e-5f)
        return;
    float alongX = dx / length;
    float alongY = dy / length;
    float half = STROKE_WIDTH / 2.0f;
    // The four corners in the letter's box, counter-clockwise.
    xodk::math::Vector2 corners[4] = {
        {from.x - alongX * half + alongY * half, from.y - alongY * half - alongX * half},
        {to.x + alongX * half + alongY * half, to.y + alongY * half - alongX * half},
        {to.x + alongX * half - alongY * half, to.y + alongY * half + alongX * half},
        {from.x - alongX * half - alongY * half, from.y - alongY * half + alongX * half},
    };
    Vector3 base[4];
    Vector3 raised[4];
    for (int corner = 0; corner < 4; corner++) {
        base[corner] = origin + across * (corners[corner].x * LETTER_HEIGHT) + up * (corners[corner].y * LETTER_HEIGHT);
        raised[corner] = base[corner] + outward * LETTER_DEPTH;
    }
    AddQuad(mesh, raised[0], raised[1], raised[2], raised[3], outward);
    for (int side = 0; side < 4; side++) {
        int next = (side + 1) % 4;
        xodk::math::Vector2 edge{corners[next].x - corners[side].x, corners[next].y - corners[side].y};
        Vector3 normal = xodk::math::Normalize(across * edge.y - up * edge.x);
        AddQuad(mesh, base[side], base[next], raised[next], raised[side], normal);
    }
}

// The facet offset of a ring carrying word: its letters go two to a facet, the middle pair (or the edge between the two
// middle pairs) facing +z.
float FacetOffsetFor(const char *word)
{
    size_t pairs = (std::char_traits<char>::length(word) + 1) / 2;
    return pairs % 2 == 0 ? 0.5f : 0.0f;
}

// The word's letters two to a facet, centred on +z, read left to right from outside, as the 1993 rings carried them.
void BuildLetters(Mesh &mesh, const char *word)
{
    int count = static_cast<int>(std::char_traits<char>::length(word));
    int pairs = (count + 1) / 2;
    for (int pair = 0; pair < pairs; pair++) {
        float angle = 2.0f * PI / FACETS * (static_cast<float>(pair) - static_cast<float>(pairs - 1) / 2.0f);
        Vector3 outward = Around(angle, 1.0f, 0.0f);
        Vector3 across{std::cos(angle), 0.0f, -std::sin(angle)};
        Vector3 up{0.0f, 1.0f, 0.0f};
        Letter first = MakeLetter(word[pair * 2]);
        bool hasSecond = pair * 2 + 1 < count;
        Letter second = hasSecond ? MakeLetter(word[pair * 2 + 1]) : Letter{0.0f, {}};
        float width = (first.width + (hasSecond ? LETTER_GAP + second.width : 0.0f)) * LETTER_HEIGHT;
        Vector3 origin = outward * OUTER_APOTHEM - across * (width / 2.0f) - up * (LETTER_HEIGHT / 2.0f);
        for (const Letter *letter : {&first, &second}) {
            for (const Stroke &stroke : letter->strokes) {
                for (size_t point = 0; point + 1 < stroke.size(); point++)
                    AddStrokeSegment(mesh, origin, across, up, outward, stroke[point], stroke[point + 1]);
            }
            origin = origin + across * ((first.width + LETTER_GAP) * LETTER_HEIGHT);
        }
    }
}

// --- The studio the rings reflect

// Soft light panels in a dark blue-grey room: a wide one above, one at the left, a warm strip behind on the right, and
// a faint floor.
Vector3 Studio(Vector3 direction)
{
    float height = direction.y;
    Vector3 colour = Vector3{0.10f, 0.12f, 0.16f} + Vector3{0.06f, 0.08f, 0.12f} * std::max(height, 0.0f);
    if (height < 0.0f)
        colour = Vector3{0.08f, 0.085f, 0.1f} + Vector3{0.22f, 0.24f, 0.28f} * std::max(direction.z, 0.0f) * (1.0f + height);
    auto panel = [&](Vector3 centre, float size, Vector3 light) {
        float closeness = xodk::math::Dot(direction, xodk::math::Normalize(centre));
        float edge = std::clamp((closeness - (1.0f - size)) / (size * 0.35f), 0.0f, 1.0f);
        colour += light * (edge * edge * (3.0f - 2.0f * edge));
    };
    panel(Vector3{-0.2f, 1.0f, 0.4f}, 0.22f, Vector3{0.95f, 0.98f, 1.0f});
    panel(Vector3{-1.0f, 0.35f, 0.6f}, 0.08f, Vector3{0.8f, 0.85f, 0.95f});
    panel(Vector3{1.0f, 0.15f, -0.5f}, 0.05f, Vector3{1.0f, 0.7f, 0.4f});
    panel(Vector3{0.25f, 0.35f, 1.0f}, 0.16f, Vector3{0.75f, 0.8f, 0.9f});
    // A bright horizon band, as a studio's cyclorama.
    colour += Vector3{0.25f, 0.3f, 0.4f} * std::exp(-height * height * 60.0f);
    return colour;
}

// --- The scene

constexpr float FIELD_OF_VIEW = 0.62f;  // vertical, radians

struct Ring {
    const char *word;
    Mesh body;
    Mesh letters;
};

Ring rings[2] = {{"FUTURE", {}, {}}, {"CREW", {}, {}}};
GLuint studioCube = 0;
render::Afterglow glow;
bool glowReady = false;

Matrix4 ViewAt(float seconds)
{
    float drift = seconds / 8.7f;
    Vector3 eye{0.35f - 0.7f * drift, 0.2f + 0.25f * drift, 6.5f - 0.45f * drift};
    return xodk::math::MakeLookAt(eye, Vector3{0.12f, -0.02f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f});
}

// Where each ring lies at seconds: FUTURE behind and above on the right, tipped towards the viewer and to the left;
// CREW in front on the left, its top towards the viewer; both turning slowly about their axes.
Matrix4 RingPlacement(int ring, float seconds)
{
    using namespace xodk::math;
    if (ring == 0) {
        Matrix4 turn = MakeRotationY(-0.18f + 0.05f * seconds);
        Matrix4 tip = MakeRotationZ(-0.34f) * MakeRotationX(0.3f);
        return MakeTranslation(Vector3{0.95f, 0.6f, -1.0f}) * tip * turn;
    }
    Matrix4 turn = MakeRotationY(0.05f - 0.04f * seconds);
    Matrix4 tip = MakeRotationZ(0.06f) * MakeRotationX(0.36f);
    return MakeTranslation(Vector3{-0.75f, -0.45f, 0.3f}) * tip * turn;
}

// The lights; the key light sweeps slowly from the left to above, so its glint runs over the letters.
void SetUpLights(float seconds)
{
    float sweep = std::clamp(seconds / 8.0f, 0.0f, 1.0f);
    const GLfloat key[4] = {-0.9f + 0.9f * sweep, 0.9f, 0.7f - 0.2f * sweep, 0.0f};
    const GLfloat rim[4] = {0.9f, 0.3f, -0.6f, 0.0f};
    const GLfloat fill[4] = {0.3f, 0.1f, 1.0f, 0.0f};
    const GLfloat fillColour[4] = {0.35f, 0.38f, 0.45f, 1.0f};
    const GLfloat noSpecular[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const GLfloat keyColour[4] = {1.0f, 0.98f, 0.95f, 1.0f};
    const GLfloat rimColour[4] = {0.55f, 0.6f, 0.8f, 1.0f};
    const GLfloat ambient[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_LIGHT1);
    glLightfv(GL_LIGHT0, GL_POSITION, key);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, keyColour);
    glLightfv(GL_LIGHT0, GL_SPECULAR, keyColour);
    glLightfv(GL_LIGHT0, GL_AMBIENT, ambient);
    glLightfv(GL_LIGHT1, GL_POSITION, rim);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, rimColour);
    glLightfv(GL_LIGHT1, GL_SPECULAR, rimColour);
    glLightfv(GL_LIGHT1, GL_AMBIENT, ambient);
    glEnable(GL_LIGHT2);
    glLightfv(GL_LIGHT2, GL_POSITION, fill);
    glLightfv(GL_LIGHT2, GL_DIFFUSE, fillColour);
    glLightfv(GL_LIGHT2, GL_SPECULAR, noSpecular);
    glLightfv(GL_LIGHT2, GL_AMBIENT, ambient);
    const GLfloat sceneAmbient[4] = {0.12f, 0.13f, 0.16f, 1.0f};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, sceneAmbient);
}

void TurnOffLights()
{
    glDisable(GL_LIGHT0);
    glDisable(GL_LIGHT1);
    glDisable(GL_LIGHT2);
    glDisable(GL_LIGHTING);
}

// A material: diffuse colour, specular level and sharpness, and how much of the studio it mirrors.
struct Material {
    float diffuse[4];
    float specular;
    float shininess;
    float reflectivity;
};

constexpr Material STEEL = {{0.42f, 0.52f, 0.66f, 1.0f}, 0.7f, 28.0f, 0.3f};
constexpr Material POLISHED = {{0.42f, 0.47f, 0.58f, 1.0f}, 1.0f, 36.0f, 0.55f};

void UseMaterial(const Material &material)
{
    const GLfloat specular[4] = {material.specular, material.specular, material.specular, 1.0f};
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, material.diffuse);
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, material.diffuse);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, specular);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, material.shininess);
    const GLfloat mix[4] = {material.reflectivity, material.reflectivity, material.reflectivity, 1.0f};
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, mix);
}

void SetUpProjection()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    double top = 0.5 * std::tan(FIELD_OF_VIEW / 2.0f);
    double right = top * SCREEN_WIDTH / SCREEN_HEIGHT;
    glFrustum(-right, right, -top, top, 0.5, 50.0);
    glMatrixMode(GL_MODELVIEW);
}

// The rings, lit and mirroring the studio: each pixel the studio's colour mixed into the lit one by the material's
// reflectivity (GL_COMBINE's interpolate, the constant colour the share).
void DrawRings(const Matrix4 &view, float seconds)
{
    glLoadMatrixf(view.Data());
    SetUpLights(seconds);
    render::BeginReflection(studioCube, view);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_CONSTANT);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_COLOR);
    for (int ring = 0; ring < 2; ring++) {
        Matrix4 model = view * RingPlacement(ring, seconds);
        glLoadMatrixf(model.Data());
        UseMaterial(STEEL);
        DrawMesh(rings[ring].body);
        UseMaterial(POLISHED);
        DrawMesh(rings[ring].letters);
    }
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    render::EndReflection();
    TurnOffLights();
}

// The rings again into the glow target: black, with only the lights' highlights, which then bloom.
void DrawHighlights(const Matrix4 &view, float seconds)
{
    glLoadMatrixf(view.Data());
    SetUpLights(seconds);
    const GLfloat black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, black);
    for (int ring = 0; ring < 2; ring++) {
        Matrix4 model = view * RingPlacement(ring, seconds);
        glLoadMatrixf(model.Data());
        const GLfloat bodyShine[4] = {0.35f, 0.35f, 0.4f, 1.0f};
        const GLfloat letterShine[4] = {0.8f, 0.8f, 0.85f, 1.0f};
        glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, black);
        glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, black);
        glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, bodyShine);
        glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 40.0f);
        DrawMesh(rings[ring].body);
        glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, letterShine);
        glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 60.0f);
        DrawMesh(rings[ring].letters);
    }
    TurnOffLights();
}

// A dim glow of blue behind the rings, brightest in the middle.
void DrawBackdrop()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(-1.0, 1.0, -1.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    constexpr int SEGMENTS = 32;
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(0.07f, 0.09f, 0.14f, 1.0f);
    glVertex2f(0.1f, 0.05f);
    glColor4f(0.0f, 0.0f, 0.0f, 1.0f);
    for (int segment = 0; segment <= SEGMENTS; segment++) {
        float angle = 2.0f * PI * static_cast<float>(segment) / SEGMENTS;
        glVertex2f(0.1f + 1.3f * std::cos(angle), 0.05f + 1.6f * std::sin(angle));
    }
    glEnd();
    glDepthMask(GL_TRUE);
}

// A full-screen quad of colour over the frame, alpha its share.
void DrawVeil(float red, float green, float blue, float alpha)
{
    if (alpha <= 0.0f)
        return;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(red, green, blue, std::min(alpha, 1.0f));
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(1.0f, 0.0f);
    glVertex2f(1.0f, 1.0f);
    glVertex2f(0.0f, 1.0f);
    glEnd();
    glDisable(GL_BLEND);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// From white into the rings, then (at the music's cue) to black, on the 1993 ticks.
void DrawFades(const demo::PartTime &time)
{
    double white = 1.0 - (time.ticks - WHITE_TICKS) / FADE_IN_TICKS;
    DrawVeil(1.0f, 1.0f, 1.0f, static_cast<float>(white));
    double dark = (time.seconds - HOLD_END_SECONDS) * demo::VGA_HZ / FADE_OUT_TICKS;
    DrawVeil(0.0f, 0.0f, 0.0f, static_cast<float>(dark));
}

// --- The rings as the new picture: a slow push in, light sweeping over the steel, the highlights blooming

constexpr int RINGS_PICTURE = 10;
constexpr int SWEEP_COLUMNS = 32;
constexpr int SWEEP_ROWS = 8;

GLuint pictureTexture = 0;

// How bright the sweeping light is at (x, y) (0 to 1 across and down the screen) at seconds: two soft bands crossing
// the picture diagonally, one after the other.
float SweepAt(float x, float y, float seconds)
{
    float across = x + 0.45f * y;
    float light = 0.0f;
    const float starts[2] = {2.3f, 5.0f};
    for (float start : starts) {
        float position = -0.4f + (seconds - start) / 2.6f * 2.2f;
        float distance = (across - position) / 0.13f;
        light += std::exp(-distance * distance);
    }
    return light;
}

// Draws the picture over the whole screen at seconds, pushed in slowly; each vertex of its grid coloured by colourAt.
template <typename ColourAt>
void DrawPictureGrid(float seconds, ColourAt colourAt)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 1.0, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    float zoom = 1.0f + 0.06f * seconds / 8.7f;
    glTranslatef(0.5f - 0.01f * seconds / 8.7f, 0.5f, 0.0f);
    glScalef(zoom, zoom, 1.0f);
    glTranslatef(-0.5f, -0.5f, 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, pictureTexture);
    for (int row = 0; row < SWEEP_ROWS; row++) {
        glBegin(GL_TRIANGLE_STRIP);
        for (int column = 0; column <= SWEEP_COLUMNS; column++) {
            for (int edge = 0; edge < 2; edge++) {
                float x = static_cast<float>(column) / SWEEP_COLUMNS;
                float y = static_cast<float>(row + edge) / SWEEP_ROWS;
                float level = colourAt(x, y);
                glColor4f(level, level, level, 1.0f);
                glTexCoord2f(x, y);
                glVertex2f(x, y);
            }
        }
        glEnd();
    }
}

void DrawPicture(float seconds)
{
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    DrawPictureGrid(seconds, [](float, float) {
        return 1.0f;
    });
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    DrawPictureGrid(seconds, [seconds](float x, float y) {
        return 0.75f * SweepAt(x, y, seconds);
    });
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The picture's bright parts and the sweep into the glow target: (texel - 0.6) x 2 through GL_COMBINE's subtract, as
// XODK's gl_envmap sample keeps its bright parts.
void DrawPictureHighlights(float seconds)
{
    static const GLfloat THRESHOLD[4] = {0.6f, 0.6f, 0.6f, 1.0f};
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_SUBTRACT);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_CONSTANT);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, THRESHOLD);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 2.0f);
    DrawPictureGrid(seconds, [](float, float) {
        return 1.0f;
    });
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    DrawPictureGrid(seconds, [seconds](float x, float y) {
        return 0.6f * SweepAt(x, y, seconds);
    });
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// The studio's reflection, worked out ahead by the preparation's worker (demo/preparation.hpp), until it is a cube map.
constexpr int STUDIO_SIZE = 128;
std::vector<uint8_t> studioTexels;
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;

}  // namespace

namespace parts {

void PrepareEndLogo()
{
    if (prepared)
        return;
    prepared = true;
    preparedTicket = demo::preparation::RunInBackground([] {
        studioTexels = render::MakeReflectionCubeTexels(STUDIO_SIZE, Studio);
    });
}

void StartEndLogo()
{
    for (Ring &ring : rings) {
        BuildRing(ring.body, FacetOffsetFor(ring.word));
        UploadMesh(ring.body);
        BuildLetters(ring.letters, ring.word);
        UploadMesh(ring.letters);
    }
    PrepareEndLogo();
    demo::preparation::Finish(preparedTicket);
    studioCube = render::UploadReflectionCube(STUDIO_SIZE, studioTexels);
    studioTexels = std::vector<uint8_t>();
    glowReady = render::CreateAfterglow(glow, 256, 128, true);
    pictureTexture = render::LoadPicture(RINGS_PICTURE).texture;
}

void DrawEndLogo(const demo::PartTime &time)
{
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (time.ticks < WHITE_TICKS) {
        DrawVeil(1.0f, 1.0f, 1.0f, 1.0f);
        return;
    }
    auto seconds = static_cast<float>(time.seconds);
    if (pictureTexture != 0) {
        DrawPicture(seconds);
        if (glowReady) {
            render::BeginAfterglow(glow);
            DrawPictureHighlights(seconds);
            render::FinishAfterglow(glow, 1.6f, 1.0f);
        }
        DrawFades(time);
        return;
    }
    Matrix4 view = ViewAt(seconds);
    DrawBackdrop();
    SetUpProjection();
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_NORMALIZE);
    DrawRings(view, seconds);
    if (glowReady) {
        render::BeginAfterglow(glow);
        SetUpProjection();
        glEnable(GL_DEPTH_TEST);
        DrawHighlights(view, seconds);
        render::FinishAfterglow(glow, 1.5f, 1.4f);
    }
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_NORMALIZE);
    DrawFades(time);
}

void StopEndLogo()
{
    prepared = false;
    for (Ring &ring : rings) {
        DeleteMesh(ring.body);
        DeleteMesh(ring.letters);
    }
    glDeleteTextures(1, &studioCube);
    studioCube = 0;
    if (glowReady)
        render::DeleteAfterglow(glow);
    glowReady = false;
    render::ReleasePicture(RINGS_PICTURE);
    pictureTexture = 0;
}

}  // namespace parts
