// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// MNTSCRL remastered: the forest scroller. The 1993 part (TRUG's FOREST/READ2.PAS, the port's mntscrl.cpp) fades in a
// tree, then the misty hills behind it, and scrolls the text of O2.SCI ("another way to scroll") over the hills: a
// window of 237 x 31 font pixels, one column further every 3 VGA ticks, each font pixel written to the screen pixels
// that precomputed lists (MNT_POS1-3.BIN) give it, so the text lies along the hills from the far top right to the near
// bottom left, behind the tree, so close that only parts of letters show. Here the text, made smooth from its 3-bit
// levels, lies on a road over the hills seen from afar, so whole words read, crossing the screen from edge to edge at a
// nearly even size, moving continuously with a glow and the tree's soft shadow over it; behind it the 1993 hills (the
// old tree's pixels and shadows filled in) with fine drifting cloud detail under a moon's glow; fireflies drift in
// front; the redrawn tree (picture 05, its background keyed out) sways in the wind over it all, its leaves fluttering,
// with moonlight streaming through it.

#include <GL/gl.h>
#include <GL/glext.h>
#include <xodk.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/compressed_texture.hpp"
#include "render/noise.hpp"
#include "render/picture.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr int FOREST_PICTURE = 5;

// The soft round dot: the moon's glow, the fireflies and the light the shafts start from.
GLuint dotTexture = 0;

float Ease(double seconds, double start, double end)
{
    double share = std::clamp((seconds - start) / (end - start), 0.0, 1.0);
    return static_cast<float>(share * share * (3.0 - 2.0 * share));
}

// --- The 1993 script, in seconds into the part (measured on the 1993 demo: the port's headless build)

constexpr double TREE_FADE = 64.0 / demo::VGA_HZ;
constexpr double SCROLL_START = 0.914;
constexpr double HILLS_IN = 2.725;
constexpr double FADE_OUT = 28.151;
constexpr double FADE_OUT_LENGTH = 64.0 / demo::VGA_HZ;
// One column of the text every 3 ticks; at the start the window shows the text's first 133 columns from its column 104.
constexpr double COLUMNS_A_SECOND = demo::VGA_HZ / 3.0;
constexpr float FIRST_WINDOW_COLUMN = 104.0f;

// --- The 1993 text window: 237 columns (one more every 3 ticks) of 31 rows

constexpr int WINDOW_ROWS = 31;

// --- The text (O2.SCI: a 10-byte header and a 768-byte palette, then 640 x 31 pixels of 0 to 7)

constexpr int TEXT_COLUMNS = 640;
constexpr int TEXT_WIDTH = 2048;
constexpr int TEXT_HEIGHT = 128;
constexpr float TEXT_SCALE = static_cast<float>(TEXT_WIDTH) / TEXT_COLUMNS;

GLuint textTexture = 0;
GLuint textGlowTexture = 0;
std::vector<uint8_t> textAlpha;      // the text's texels, made by the preparation until they are its texture
std::vector<uint8_t> textGlowAlpha;  // the glow's

GLuint MakeAlphaTexture(const std::vector<uint8_t> &alpha, int width, int height)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, width, height, 0, GL_ALPHA, GL_UNSIGNED_BYTE, alpha.data());
    return texture;
}

// The text 3.2 times larger: its levels interpolated, then sharpened again around their middle, so the letters keep
// smooth edges; a blurred half-size copy is its glow, close around the letters. Into textAlpha and textGlowAlpha, for
// UploadText.
bool MakeTextTexels()
{
    const std::vector<uint8_t> &file = demo::LoadDataFile("O2.SCI");
    constexpr size_t PIXELS = 778;
    if (file.size() < PIXELS + TEXT_COLUMNS * WINDOW_ROWS)
        return false;
    auto level = [&file](int x, int y) {
        if (x < 0 || x >= TEXT_COLUMNS || y < 0 || y >= WINDOW_ROWS)
            return 0.0f;
        return static_cast<float>(std::min<uint8_t>(file[PIXELS + static_cast<size_t>(y * TEXT_COLUMNS + x)], 7)) / 7.0f;
    };
    std::vector<uint8_t> alpha(static_cast<size_t>(TEXT_WIDTH * TEXT_HEIGHT), 0);
    for (int y = 0; y < TEXT_HEIGHT; y++) {
        float row = (static_cast<float>(y) + 0.5f) / TEXT_SCALE - 0.5f;
        auto top = static_cast<int>(std::floor(row));
        float down = row - static_cast<float>(top);
        for (int x = 0; x < TEXT_WIDTH; x++) {
            float column = (static_cast<float>(x) + 0.5f) / TEXT_SCALE - 0.5f;
            auto left = static_cast<int>(std::floor(column));
            float across = column - static_cast<float>(left);
            float upper = level(left, top) + (level(left + 1, top) - level(left, top)) * across;
            float lower = level(left, top + 1) + (level(left + 1, top + 1) - level(left, top + 1)) * across;
            float value = std::clamp((upper + (lower - upper) * down - 0.3f) / 0.3f, 0.0f, 1.0f);
            alpha[static_cast<size_t>(y * TEXT_WIDTH + x)] = static_cast<uint8_t>(255.0f * value * value * (3.0f - 2.0f * value));
        }
    }
    // A transparent first and last column: the clamped texture shows nothing before the text's start or after its end.
    for (int y = 0; y < TEXT_HEIGHT; y++) {
        alpha[static_cast<size_t>(y * TEXT_WIDTH)] = 0;
        alpha[static_cast<size_t>(y * TEXT_WIDTH + TEXT_WIDTH - 1)] = 0;
    }
    constexpr int GLOW_REDUCTION = 2;
    constexpr int GLOW_WIDTH = TEXT_WIDTH / GLOW_REDUCTION;
    constexpr int GLOW_HEIGHT = TEXT_HEIGHT / GLOW_REDUCTION;
    std::vector<float> glow(static_cast<size_t>(GLOW_WIDTH * GLOW_HEIGHT), 0.0f);
    for (int y = 0; y < TEXT_HEIGHT; y++) {
        for (int x = 0; x < TEXT_WIDTH; x++) {
            float share = alpha[static_cast<size_t>(y * TEXT_WIDTH + x)] / (255.0f * GLOW_REDUCTION * GLOW_REDUCTION);
            glow[static_cast<size_t>((y / GLOW_REDUCTION) * GLOW_WIDTH + x / GLOW_REDUCTION)] += share;
        }
    }
    for (int pass = 0; pass < 4; pass++) {
        std::vector<float> source = glow;
        for (int y = 0; y < GLOW_HEIGHT; y++) {
            for (int x = 0; x < GLOW_WIDTH; x++) {
                float sum = 0.0f;
                for (int offset = -1; offset <= 1; offset++) {
                    sum += source[static_cast<size_t>(y * GLOW_WIDTH + std::clamp(x + offset, 0, GLOW_WIDTH - 1))];
                    sum += source[static_cast<size_t>(std::clamp(y + offset, 0, GLOW_HEIGHT - 1) * GLOW_WIDTH + x)];
                }
                glow[static_cast<size_t>(y * GLOW_WIDTH + x)] = sum / 6.0f;
            }
        }
    }
    std::vector<uint8_t> glowAlpha(glow.size());
    for (size_t index = 0; index < glow.size(); index++)
        glowAlpha[index] = static_cast<uint8_t>(std::min(1.0f, glow[index] * 1.1f) * 255.0f);
    textAlpha = std::move(alpha);
    textGlowAlpha = std::move(glowAlpha);
    return true;
}

void UploadText()
{
    constexpr int GLOW_REDUCTION = 2;
    textTexture = MakeAlphaTexture(textAlpha, TEXT_WIDTH, TEXT_HEIGHT);
    textGlowTexture = MakeAlphaTexture(textGlowAlpha, TEXT_WIDTH / GLOW_REDUCTION, TEXT_HEIGHT / GLOW_REDUCTION);
    textAlpha = std::vector<uint8_t>();
    textGlowAlpha = std::vector<uint8_t>();
}

// --- The road the text lies on: a straight ribbon over rolling ground, seen from high and far with a long lens, so it
// shrinks only a little from its near end to its far one. It crosses the screen from off its bottom left to off its top
// right, under the tree's leaves, so the text scrolls in from outside the screen and out of it again. Where 1993 laid its
// text along the hills with precomputed address lists, so close that only parts of letters showed, the remaster lays it
// farther away, so whole words read. In world units: the camera CAMERA_HEIGHT above the ground looking across the road,
// pitched down PITCH_DEGREES.

constexpr float CAMERA_HEIGHT = 40.0f;
constexpr float PITCH_DEGREES = 55.0f;
constexpr float FIELD_OF_VIEW_DEGREES = 10.0f;
// The letters' size against the road's first make (the user's wish): the road this times as wide (their height) and
// its inverse in text columns to each of the window's (their width).
constexpr float LETTER_SIZE = 0.9f * 1.25f * 0.9f;
constexpr float ROAD_HALF_WIDTH = 2.0f * LETTER_SIZE;
// Text columns to each of the window's: the letters' shape on the road.
constexpr double TEXT_DENSITY = 1.0 / LETTER_SIZE;
// The road's near end on the ground, and its heading: this many degrees from straight across into the distance.
constexpr float ROAD_START_X = -11.5f;
constexpr float ROAD_START_DEPTH = 21.5f;
constexpr float ROAD_HEADING_DEGREES = 50.0f;
// The road turned this much on the screen about its middle, anticlockwise (negative: clockwise), then moved by
// ROAD_SHIFT pixels (right, down) so it runs under the leaves.
constexpr float ROAD_TURN_DEGREES = -10.0f;
constexpr float ROAD_SHIFT_X = 185.0f;
constexpr float ROAD_SHIFT_Y = 280.0f;

// The text's mesh: window columns from well before 1993's near end to a little past the 1993 text's first column (104),
// every MESH_STEP columns, and MESH_ROWS rows across, fine enough that the letters bend smoothly over the ground. Both
// ends are off the screen, so the text's first letters come in from outside it, as the rest do.
constexpr int MESH_FIRST_COLUMN = -70;
constexpr int MESH_LAST_COLUMN = 142;
constexpr int MESH_STEP = 2;
constexpr int MESH_COLUMNS = (MESH_LAST_COLUMN - MESH_FIRST_COLUMN) / MESH_STEP + 1;
constexpr int MESH_ROWS = 13;
// The road's length: as long as its window columns are, each as long as a font pixel is wide, so the letters keep their
// shape on the ground.
constexpr float ROAD_LENGTH = static_cast<float>(MESH_LAST_COLUMN - MESH_FIRST_COLUMN) * 2.0f * ROAD_HALF_WIDTH / (WINDOW_ROWS - 1) *
                              static_cast<float>(TEXT_DENSITY);

struct WorldPoint {
    float x;
    float y;
    float z;
};

// The ground's height at a distance along the road from its near end and across it (world units): long swells that
// cross the road at a slant, with smaller rises over them, so the letters climb and dip as they scroll.
float GroundHeight(float along, float across)
{
    return 0.8f * std::sin(0.38f * along + 0.12f * across + 0.6f) + 0.5f * std::sin(0.85f * along - 0.22f * across + 2.2f) +
           0.14f * std::sin(1.7f * along + 0.45f * across + 4.0f);
}

// The highest the ground rises above its middle (and sinks below it).
constexpr float GROUND_RELIEF = 1.44f;

// The road's middle at share (0 near, 1 far) of its length, on flat ground.
WorldPoint RoadAt(float share)
{
    const float heading = ROAD_HEADING_DEGREES * std::numbers::pi_v<float> / 180.0f;
    return WorldPoint{ROAD_START_X + ROAD_LENGTH * std::cos(heading) * share, 0.0f, -(ROAD_START_DEPTH + ROAD_LENGTH * std::sin(heading) * share)};
}

void Project(const WorldPoint &point, float *x, float *y)
{
    const float pitch = PITCH_DEGREES * std::numbers::pi_v<float> / 180.0f;
    const float focal = SCREEN_HEIGHT / 2.0f / std::tan(FIELD_OF_VIEW_DEGREES * std::numbers::pi_v<float> / 360.0f);
    float up = point.y - CAMERA_HEIGHT;
    float ahead = -point.z;
    float viewUp = up * std::cos(pitch) + ahead * std::sin(pitch);
    float viewAhead = ahead * std::cos(pitch) - up * std::sin(pitch);
    *x = SCREEN_WIDTH / 2.0f + focal * point.x / viewAhead;
    *y = SCREEN_HEIGHT / 2.0f - focal * viewUp / viewAhead;
}

// How bright the moon makes the ground at a point, 1 on flat ground at the road's middle height: its slopes lit from the
// moon's side (the top right, far and high) and turned away from it, and its hollows darker than its crests. The slopes
// are lit as if SHADING_RELIEF times as steep, so the gentle swells the letters can still be read over show clearly.
float GroundLight(float along, float across)
{
    constexpr float STEP = 0.05f;
    constexpr float SHADING_RELIEF = 1.5f;
    float riseAlong = SHADING_RELIEF * (GroundHeight(along + STEP, across) - GroundHeight(along - STEP, across)) / (2.0f * STEP);
    float riseAcross = SHADING_RELIEF * (GroundHeight(along, across + STEP) - GroundHeight(along, across - STEP)) / (2.0f * STEP);
    const float heading = ROAD_HEADING_DEGREES * std::numbers::pi_v<float> / 180.0f;
    // The road's direction in x and z, and the direction across it (positive across: the letters' tops).
    float alongX = std::cos(heading);
    float alongZ = -std::sin(heading);
    float acrossX = -std::sin(heading);
    float acrossZ = -std::cos(heading);
    float normalX = -(riseAlong * alongX + riseAcross * acrossX);
    float normalZ = -(riseAlong * alongZ + riseAcross * acrossZ);
    float normalLength = std::sqrt(normalX * normalX + 1.0f + normalZ * normalZ);
    constexpr std::array<float, 3> MOON = {0.62f, 0.5f, -0.6f};
    const float moonLength = std::sqrt(MOON[0] * MOON[0] + MOON[1] * MOON[1] + MOON[2] * MOON[2]);
    float facing = (normalX * MOON[0] + MOON[1] + normalZ * MOON[2]) / (normalLength * moonLength);
    float flat = MOON[1] / moonLength;
    float slope = 0.3f + 0.7f * std::max(0.0f, facing) / flat;
    float hollow = 1.0f + 0.22f * GroundHeight(along, across) / GROUND_RELIEF;
    return slope * hollow;
}

// Where a point of the ground lies on the screen: column along the road (in window columns), across it in world units.
void GroundPointAt(double column, float across, float *x, float *y)
{
    auto share = static_cast<float>((column - MESH_FIRST_COLUMN) / (MESH_LAST_COLUMN - MESH_FIRST_COLUMN));
    WorldPoint middle = RoadAt(share);
    const float heading = ROAD_HEADING_DEGREES * std::numbers::pi_v<float> / 180.0f;
    float height = GroundHeight(share * ROAD_LENGTH, across);
    Project(WorldPoint{middle.x - across * std::sin(heading), height, middle.z - across * std::cos(heading)}, x, y);
    float pivotX = 0.0f;
    float pivotY = 0.0f;
    Project(RoadAt(0.5f), &pivotX, &pivotY);
    // Anticlockwise on a screen whose y runs down: a negative angle.
    const float turn = -ROAD_TURN_DEGREES * std::numbers::pi_v<float> / 180.0f;
    float dx = *x - pivotX;
    float dy = *y - pivotY;
    *x = pivotX + dx * std::cos(turn) - dy * std::sin(turn) + ROAD_SHIFT_X;
    *y = pivotY + dx * std::sin(turn) + dy * std::cos(turn) + ROAD_SHIFT_Y;
}

// Across the road in world units at window row (row 0, the letters' tops, on its left, so the text reads from near to far).
float AcrossAt(double row)
{
    return static_cast<float>(1.0 - 2.0 * row / (WINDOW_ROWS - 1)) * ROAD_HALF_WIDTH;
}

// Along the road in world units at window column.
float AlongAt(double column)
{
    return static_cast<float>((column - MESH_FIRST_COLUMN) / (MESH_LAST_COLUMN - MESH_FIRST_COLUMN)) * ROAD_LENGTH;
}

// A point of the text's mesh: where it is, the text's texture coordinates there at the scroll's start, and its colours
// for the one pass that draws the text (DrawScroller): the letters' colour and opacity (primary) and the colour of the
// light they give the hills around them (secondary), lit and hazed as the ground there is.
struct MeshVertex {
    float position[2];
    float texture[2];
    uint8_t letters[4];
    uint8_t glow[4];
};

std::vector<MeshVertex> textMesh;
std::vector<uint16_t> textIndices;

// The indices of a grid of columns x rows points, stored column after column, as triangles.
std::vector<uint16_t> MakeGridIndices(int columns, int rows)
{
    std::vector<uint16_t> indices;
    for (int column = 0; column + 1 < columns; column++) {
        for (int row = 0; row + 1 < rows; row++) {
            auto corner = static_cast<uint16_t>(column * rows + row);
            auto next = static_cast<uint16_t>(corner + rows);
            const std::array<uint16_t, 6> triangles = {corner, static_cast<uint16_t>(corner + 1), static_cast<uint16_t>(next + 1), corner,
                                                       static_cast<uint16_t>(next + 1), next};
            indices.insert(indices.end(), triangles.begin(), triangles.end());
        }
    }
    return indices;
}

uint8_t ToByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// The text once drew in three passes: the light the letters give the hills around them (a soft violet glow, added);
// the letters over it, a muted violet and translucent so the hills' light and shade show through them as they did in
// 1993 (the text's colours were the hills' own, brightened); and their sheen (added). One pass gives the same: with
// the letters' opacity a, the glow g and the letters' and sheen's colours c and s, the screen becomes
// screen x (1 - a) + g x (1 - a) + (c x 0.62 + s x 0.2) x letters, which blending by (1, 1 - a) does.
constexpr float GLOW_COLOUR[3] = {0.5f, 0.3f, 0.85f};
constexpr float GLOW_STRENGTH = 0.22f;
constexpr float LETTER_COLOUR[3] = {0.5f, 0.36f, 0.74f};
constexpr float LETTER_STRENGTH = 0.62f;
constexpr float SHEEN_COLOUR[3] = {0.3f, 0.18f, 0.45f};
constexpr float SHEEN_STRENGTH = 0.2f;

void MakeTextMesh()
{
    textMesh.assign(static_cast<size_t>(MESH_COLUMNS * MESH_ROWS), MeshVertex{});
    for (int column = 0; column < MESH_COLUMNS; column++) {
        for (int row = 0; row < MESH_ROWS; row++) {
            auto index = static_cast<size_t>(column * MESH_ROWS + row);
            MeshVertex &vertex = textMesh[index];
            double windowColumn = MESH_FIRST_COLUMN + column * MESH_STEP;
            double windowRow = static_cast<double>(row) * (WINDOW_ROWS - 1) / (MESH_ROWS - 1);
            GroundPointAt(windowColumn, AcrossAt(windowRow), &vertex.position[0], &vertex.position[1]);
            vertex.texture[0] = static_cast<float>(((windowColumn - FIRST_WINDOW_COLUMN) * TEXT_DENSITY + 0.5) * TEXT_SCALE / TEXT_WIDTH);
            vertex.texture[1] = static_cast<float>((windowRow + 0.5) * TEXT_SCALE / TEXT_HEIGHT);
            // A little haze towards the far end; at the near end the text is brightest.
            float distance = static_cast<float>(column) / (MESH_COLUMNS - 1);
            float haze = 1.0f - 0.3f * Ease(distance, 0.3, 1.0);
            // Weaker on the letters than on the ground, so they stay readable in the hollows and violet on the crests.
            float light = std::min(1.2f, 0.35f + 0.65f * GroundLight(AlongAt(windowColumn), AcrossAt(windowRow)));
            for (size_t channel = 0; channel < 3; channel++) {
                float letters = LETTER_STRENGTH * std::min(1.0f, LETTER_COLOUR[channel] * light)
                                + SHEEN_STRENGTH * std::min(1.0f, SHEEN_COLOUR[channel] * light);
                vertex.letters[channel] = ToByte(letters * haze);
                vertex.glow[channel] = ToByte(GLOW_STRENGTH * std::min(1.0f, GLOW_COLOUR[channel] * light) * haze);
            }
            vertex.letters[3] = ToByte(LETTER_STRENGTH * haze);
            vertex.glow[3] = 255;
        }
    }
    textIndices = MakeGridIndices(MESH_COLUMNS, MESH_ROWS);
}

// The register combiners for the text's pass: unit 0 the glow, unit 1 the letters, the constant colour the
// visibility. Stage 0 takes letters x primary and glow x secondary, stage 1 scales both by the visibility, stage 2 lays
// the glow under the letters' opacity and adds them.
void SetTextCombiners(float visibility)
{
    const GLfloat shown[4] = {visibility, visibility, visibility, visibility};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 3);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, shown);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER1_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER1_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
}

// The text at scroll: window column w shows text column (w - 104) * TEXT_DENSITY + scroll, 1993's start where the
// 1993 text started (the scroll a texture matrix's shift). The letters lie on the ground: lit and shaded as it is.
void DrawScroller(double scroll, float visibility)
{
    auto shift = static_cast<float>(scroll * TEXT_SCALE / TEXT_WIDTH);
    const std::array<GLuint, 2> units = {textGlowTexture, textTexture};
    for (int unit = 1; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glClientActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, units[static_cast<size_t>(unit)]);
        glEnable(GL_TEXTURE_2D);
        glMatrixMode(GL_TEXTURE);
        glLoadIdentity();
        glTranslatef(shift, 0.0f, 0.0f);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, sizeof(MeshVertex), textMesh.data()->texture);
    }
    glMatrixMode(GL_MODELVIEW);
    SetTextCombiners(visibility);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(MeshVertex), textMesh.data()->position);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(MeshVertex), textMesh.data()->letters);
    glSecondaryColorPointer(3, GL_UNSIGNED_BYTE, sizeof(MeshVertex), textMesh.data()->glow);
    glDrawRangeElements(GL_TRIANGLES, 0, static_cast<GLuint>(textMesh.size() - 1), static_cast<GLsizei>(textIndices.size()), GL_UNSIGNED_SHORT,
                        textIndices.data());
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_BLEND);
    glDisable(GL_REGISTER_COMBINERS_NV);
    for (int unit = 1; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glClientActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glMatrixMode(GL_TEXTURE);
        glLoadIdentity();
        glDisable(GL_TEXTURE_2D);
    }
    glMatrixMode(GL_MODELVIEW);
}

// --- The hills (MNT_HBACK.BIN: a 10-byte header, a 768-byte palette, 320 x 200 pixels; colours 0 to 31 are the hills,
// the others the 1993 tree)

constexpr int HILLS_TEXTURE_WIDTH = 512;
constexpr int HILLS_TEXTURE_HEIGHT = 256;

GLuint hillsTexture = 0;
render::CompressedTexels hillsTexels;  // made by the preparation until they are hillsTexture

render::CompressedTexels MakeHills()
{
    const std::vector<uint8_t> &file = demo::LoadDataFile("MNT_HBACK.BIN");
    constexpr size_t PALETTE = 10;
    constexpr size_t PIXELS = 778;
    if (file.size() < PIXELS + 64000)
        return {};
    // Colour 1 is the sky, reached from the top edge, and the old tree's shadows on the hills, not reached: the redrawn
    // tree casts its own (DrawLeafShadows, over the text), so those are filled in with the tree.
    constexpr uint8_t DARKEST = 1;
    std::vector<uint8_t> sky(64000, 0);
    std::vector<size_t> pending;
    for (size_t x = 0; x < 320; x++) {
        if (file[PIXELS + x] == DARKEST) {
            sky[x] = 1;
            pending.push_back(x);
        }
    }
    while (!pending.empty()) {
        size_t index = pending.back();
        pending.pop_back();
        size_t x = index % 320;
        const std::array<size_t, 4> neighbours = {x > 0 ? index - 1 : index, x < 319 ? index + 1 : index, index >= 320 ? index - 320 : index,
                                                  index + 320 < 64000 ? index + 320 : index};
        for (size_t neighbour : neighbours) {
            if (sky[neighbour] == 0 && file[PIXELS + neighbour] == DARKEST) {
                sky[neighbour] = 1;
                pending.push_back(neighbour);
            }
        }
    }
    // A shadow pixel's surroundings: within REACH pixels of it.
    auto near = [](const std::vector<uint8_t> &marks, int x, int y, int reach) {
        for (int dy = -reach; dy <= reach; dy++) {
            for (int dx = -reach; dx <= reach; dx++) {
                int nx = x + dx;
                int ny = y + dy;
                if (nx >= 0 && nx < 320 && ny >= 0 && ny < 200 && marks[static_cast<size_t>(ny * 320 + nx)] != 0)
                    return true;
            }
        }
        return false;
    };
    // The old tree's shadows: colour 1 away from the sky (lone pixels of it at the hills' edge are sky, kept dark), and
    // the dark rims (colours up to SHADOW_RIM) painted around them and around the tree.
    constexpr uint8_t SHADOW_RIM = 12;
    std::vector<uint8_t> shadow(64000, 0);
    for (int y = 0; y < 200; y++) {
        for (int x = 0; x < 320; x++) {
            auto index = static_cast<size_t>(y * 320 + x);
            uint8_t colour = file[PIXELS + index];
            if (colour >= 32 || (colour == DARKEST && sky[index] == 0 && !near(sky, x, y, 3)))
                shadow[index] = 1;
        }
    }
    std::vector<uint8_t> rim(64000, 0);
    for (int y = 0; y < 200; y++) {
        for (int x = 0; x < 320; x++) {
            auto index = static_cast<size_t>(y * 320 + x);
            uint8_t colour = file[PIXELS + index];
            if (colour > DARKEST && colour <= SHADOW_RIM && near(shadow, x, y, 3))
                rim[index] = 1;
        }
    }
    // Colours in 1/1024ths of the palette's 0 to 63, filled and smoothed in whole numbers: done in floats, the console
    // left the fill's colours NaN (2026-12-06), which the host does not.
    constexpr int32_t UNIT = 1024;
    std::vector<std::array<int32_t, 3>> colours(64000);
    std::vector<uint8_t> known(64000, 0);
    for (size_t index = 0; index < 64000; index++) {
        uint8_t colour = file[PIXELS + index];
        if (colour >= 32 || shadow[index] != 0 || rim[index] != 0)
            continue;
        for (size_t channel = 0; channel < 3; channel++)
            colours[index][channel] = file[PALETTE + colour * 3 + channel] * UNIT;
        known[index] = 1;
    }
    std::vector<uint8_t> original = known;
    // The tree's and its shadows' pixels filled in from the hills around them, ring after ring inward.
    for (int pass = 0; pass < 200; pass++) {
        std::vector<uint8_t> nowKnown = known;
        bool missing = false;
        for (int y = 0; y < 200; y++) {
            for (int x = 0; x < 320; x++) {
                auto index = static_cast<size_t>(y * 320 + x);
                if (known[index] != 0)
                    continue;
                std::array<int32_t, 3> sum{};
                int32_t count = 0;
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = x + dx;
                        int ny = y + dy;
                        if (nx < 0 || nx >= 320 || ny < 0 || ny >= 200 || known[static_cast<size_t>(ny * 320 + nx)] == 0)
                            continue;
                        for (size_t channel = 0; channel < 3; channel++)
                            sum[channel] += colours[static_cast<size_t>(ny * 320 + nx)][channel];
                        count++;
                    }
                }
                if (count == 0) {
                    missing = true;
                    continue;
                }
                for (size_t channel = 0; channel < 3; channel++)
                    colours[index][channel] = sum[channel] / count;
                nowKnown[index] = 1;
            }
        }
        known = std::move(nowKnown);
        if (!missing)
            break;
    }
    // Then smoothed: each filled pixel the average of its four neighbours, again and again, so the fill has no facets.
    for (int pass = 0; pass < 60; pass++) {
        for (int y = 1; y < 199; y++) {
            for (int x = 1; x < 319; x++) {
                auto index = static_cast<size_t>(y * 320 + x);
                if (original[index] != 0)
                    continue;
                for (size_t channel = 0; channel < 3; channel++) {
                    colours[index][channel] =
                        (colours[index - 1][channel] + colours[index + 1][channel] + colours[index - 320][channel] + colours[index + 320][channel] + 2) / 4;
                }
            }
        }
    }
    std::vector<uint8_t> rgba(static_cast<size_t>(HILLS_TEXTURE_WIDTH * HILLS_TEXTURE_HEIGHT * 4));
    for (int y = 0; y < HILLS_TEXTURE_HEIGHT; y++) {
        float row = std::clamp((static_cast<float>(y) + 0.5f) * 200.0f / HILLS_TEXTURE_HEIGHT - 0.5f, 0.0f, 199.0f);
        auto top = static_cast<int>(row);
        int bottom = std::min(top + 1, 199);
        float down = row - static_cast<float>(top);
        for (int x = 0; x < HILLS_TEXTURE_WIDTH; x++) {
            float column = std::clamp((static_cast<float>(x) + 0.5f) * 320.0f / HILLS_TEXTURE_WIDTH - 0.5f, 0.0f, 319.0f);
            auto left = static_cast<int>(column);
            int right = std::min(left + 1, 319);
            float across = column - static_cast<float>(left);
            for (size_t channel = 0; channel < 3; channel++) {
                auto at = [&colours, channel](int px, int py) {
                    return static_cast<float>(colours[static_cast<size_t>(py * 320 + px)][channel]) / (63.0f * UNIT);
                };
                float upper = at(left, top) + (at(right, top) - at(left, top)) * across;
                float lower = at(left, bottom) + (at(right, bottom) - at(left, bottom)) * across;
                rgba[static_cast<size_t>((y * HILLS_TEXTURE_WIDTH + x) * 4) + channel] =
                    static_cast<uint8_t>(std::clamp(upper + (lower - upper) * down, 0.0f, 1.0f) * 255.0f);
            }
            rgba[static_cast<size_t>((y * HILLS_TEXTURE_WIDTH + x) * 4 + 3)] = 255;
        }
    }
    return render::CompressMipmapped(std::move(rgba), HILLS_TEXTURE_WIDTH, HILLS_TEXTURE_HEIGHT, false);
}

// --- The clouds' detail: the 1993 hills are 320 x 200, soft at 720p; a layer of noise drifting slowly over them,
// multiplied in at twice its value (grey leaves the hills as they are), gives them a moving grain (the ground's relief
// below adds a finer one)

constexpr int CLOUD_SIZE = 256;

GLuint cloudTexture = 0;
std::vector<uint8_t> cloudLuminance;  // made by the preparation until it is cloudTexture

std::vector<uint8_t> MakeCloudTexels()
{
    std::vector<uint8_t> luminance(static_cast<size_t>(CLOUD_SIZE * CLOUD_SIZE));
    for (int y = 0; y < CLOUD_SIZE; y++) {
        for (int x = 0; x < CLOUD_SIZE; x++) {
            float value = 0.5f + (render::TiledNoise(x, y, CLOUD_SIZE, 41) - 0.5f) * 0.85f;
            luminance[static_cast<size_t>(y * CLOUD_SIZE + x)] = static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f);
        }
    }
    return luminance;
}

GLuint MakeCloudTexture(const std::vector<uint8_t> &luminance)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, CLOUD_SIZE, CLOUD_SIZE, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, luminance.data());
    return texture;
}

// The moon's glow over the hills' top left: its middle and radius, its colour.
constexpr float MOON_GLOW_X = 260.0f;
constexpr float MOON_GLOW_Y = 90.0f;
constexpr float MOON_GLOW_RADIUS = 520.0f;
constexpr float MOON_GLOW_COLOUR[3] = {0.35f, 0.45f, 0.8f};
constexpr float MOON_GLOW_STRENGTH = 0.24f;

// The hills at visibility, a little darkened for the moonlit night, with the clouds' detail multiplied in (twice the
// colour) and the moon's glow added: one opaque pass over the whole screen, the hills, clouds and glow on texture units
// 0 to 2, put together in the register combiners.
void DrawHillsWithClouds(double seconds, float visibility)
{
    auto time = static_cast<float>(seconds);
    float brightness = 0.72f * visibility;
    float glow = MOON_GLOW_STRENGTH * visibility;
    const std::array<GLuint, 3> units = {hillsTexture, cloudTexture, dotTexture};
    for (int unit = 2; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, units[static_cast<size_t>(unit)]);
    }
    const GLfloat dim[4] = {brightness, brightness, brightness, 1.0f};
    const GLfloat moon[4] = {MOON_GLOW_COLOUR[0] * glow, MOON_GLOW_COLOUR[1] * glow, MOON_GLOW_COLOUR[2] * glow, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 3);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, dim);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, moon);
    struct Stage {
        GLenum a;
        GLenum aComponent;
        GLenum b;
        GLenum c;
        GLenum cComponent;
        GLenum d;
        GLenum scale;
    };
    // The hills dimmed; times the clouds, doubled; plus the glow's alpha times its colour.
    const std::array<Stage, 3> stages = {Stage{GL_TEXTURE0_ARB, GL_RGB, GL_CONSTANT_COLOR0_NV, GL_ZERO, GL_RGB, GL_ZERO, GL_NONE},
                                         Stage{GL_SPARE0_NV, GL_RGB, GL_TEXTURE1_ARB, GL_ZERO, GL_RGB, GL_ZERO, GL_SCALE_BY_TWO_NV},
                                         Stage{GL_SPARE0_NV, GL_RGB, GL_ZERO, GL_TEXTURE2_ARB, GL_ALPHA, GL_CONSTANT_COLOR1_NV, GL_NONE}};
    for (size_t index = 0; index < stages.size(); index++) {
        const Stage &stage = stages[index];
        GLenum combiner = GL_COMBINER0_NV + static_cast<GLenum>(index);
        // The third stage's B is 1 (zero inverted): spare0 x 1 + glow.
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_A_NV, stage.a, GL_UNSIGNED_IDENTITY_NV, stage.aComponent);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_B_NV, stage.b, index == 2 ? GL_UNSIGNED_INVERT_NV : GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_C_NV, stage.c, GL_UNSIGNED_IDENTITY_NV, stage.cComponent);
        glCombinerInputNV(combiner, GL_RGB, GL_VARIABLE_D_NV, stage.d, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerOutputNV(combiner, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, stage.scale, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    // The clouds wide and slow; stretched across, as clouds seen at a slant are. The glow's texture over its square.
    const float corners[4][2] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
    glBegin(GL_QUADS);
    for (const auto &corner : corners) {
        float x = SCREEN_WIDTH * corner[0];
        float y = SCREEN_HEIGHT * corner[1];
        glMultiTexCoord2f(GL_TEXTURE0, corner[0], corner[1]);
        glMultiTexCoord2f(GL_TEXTURE1, time * 0.004f + 2.2f * corner[0], 2.6f * corner[1]);
        glMultiTexCoord2f(GL_TEXTURE2, (x - MOON_GLOW_X + MOON_GLOW_RADIUS) / (2.0f * MOON_GLOW_RADIUS),
                          (y - MOON_GLOW_Y + MOON_GLOW_RADIUS) / (2.0f * MOON_GLOW_RADIUS));
        glVertex2f(x, y);
    }
    glEnd();
    glDisable(GL_REGISTER_COMBINERS_NV);
    for (int unit = 2; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisable(GL_TEXTURE_2D);
    }
}

// --- The ground's relief: the rolling ground under the road over a wide band around it (past the screen's edges), its
// moonlight and shade and a fine grain of mist drifting over it (the cloud texture laid on the ground, so it follows the
// swells) multiplied into the hills as the clouds' detail is (twice the colour: 0.5 grey leaves them as they are), a
// little darker on the whole, so the hills around show the same swells the letters ride over

constexpr int GROUND_FIRST_COLUMN = MESH_FIRST_COLUMN - 60;
constexpr int GROUND_LAST_COLUMN = MESH_LAST_COLUMN + 60;
constexpr int GROUND_STEP = 4;
constexpr int GROUND_COLUMNS = (GROUND_LAST_COLUMN - GROUND_FIRST_COLUMN) / GROUND_STEP + 1;
constexpr int GROUND_ROWS = 25;
// How far the band reaches to each side of the road's middle, in road half widths.
constexpr float GROUND_REACH = 6.0f;
// The mist's grain: cloud texture repeats per world unit.
constexpr float GROUND_GRAIN = 0.45f;

struct GroundVertex {
    float position[2];
    float texture[2];
    float colour[4];
};

std::vector<GroundVertex> groundMesh;
std::vector<uint16_t> groundIndices;

void MakeGroundMesh()
{
    groundMesh.assign(static_cast<size_t>(GROUND_COLUMNS * GROUND_ROWS), GroundVertex{});
    for (int column = 0; column < GROUND_COLUMNS; column++) {
        double windowColumn = GROUND_FIRST_COLUMN + column * GROUND_STEP;
        for (int row = 0; row < GROUND_ROWS; row++) {
            auto index = static_cast<size_t>(column * GROUND_ROWS + row);
            GroundVertex &vertex = groundMesh[index];
            float across = (2.0f * static_cast<float>(row) / (GROUND_ROWS - 1) - 1.0f) * GROUND_REACH * ROAD_HALF_WIDTH;
            GroundPointAt(windowColumn, across, &vertex.position[0], &vertex.position[1]);
            // The grain's place, drifting by a texture matrix's shift (DrawGround).
            vertex.texture[0] = AlongAt(windowColumn) * GROUND_GRAIN;
            vertex.texture[1] = across * GROUND_GRAIN * 1.6f;
            float shade = std::clamp(0.48f * GroundLight(AlongAt(windowColumn), across), 0.0f, 1.0f);
            vertex.colour[0] = shade;
            vertex.colour[1] = shade;
            vertex.colour[2] = shade;
            vertex.colour[3] = 1.0f;
        }
    }
    groundIndices = MakeGridIndices(GROUND_COLUMNS, GROUND_ROWS);
}

void DrawGround(double seconds)
{
    auto drift = static_cast<float>(seconds) * 0.05f;
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glTranslatef(-drift, 0.3f * drift, 0.0f);
    glMatrixMode(GL_MODELVIEW);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, cloudTexture);
    // The grain times the light, doubled, so the grain's middle grey and a light of 0.5 leave the hills as they are.
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 2.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(GroundVertex), groundMesh.data()->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(GroundVertex), groundMesh.data()->texture);
    glColorPointer(4, GL_FLOAT, sizeof(GroundVertex), groundMesh.data()->colour);
    glDrawRangeElements(GL_TRIANGLES, 0, static_cast<GLuint>(groundMesh.size() - 1), static_cast<GLsizei>(groundIndices.size()), GL_UNSIGNED_SHORT,
                        groundIndices.data());
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- Light: the fireflies (the moon's glow is in the hills' pass)

void DrawSpot(float x, float y, float radius, float red, float green, float blue, float alpha)
{
    glColor4f(red, green, blue, alpha);
    render::DrawTexturedQuad(x - radius, y - radius, x + radius, y + radius, 0.0f, 0.0f, 1.0f, 1.0f);
}

constexpr int FIREFLIES = 28;

void DrawLights(double seconds, float visibility)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, dotTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    auto time = static_cast<float>(seconds);
    for (int index = 0; index < FIREFLIES; index++) {
        auto seed = static_cast<float>(index);
        float x = std::fmod(97.0f * seed * seed + 211.0f * seed, SCREEN_WIDTH) + 60.0f * std::sin(time * (0.21f + 0.013f * seed) + seed);
        float y = 300.0f + std::fmod(53.0f * seed * seed + 37.0f * seed, 400.0f) + 40.0f * std::sin(time * (0.17f + 0.011f * seed) + 2.0f * seed);
        float blink = std::max(0.0f, std::sin(time * (0.9f + 0.07f * seed) + 3.0f * seed));
        float glow = blink * blink * visibility;
        DrawSpot(x, y, 26.0f, 0.75f, 1.0f, 0.35f, 0.35f * glow);
        DrawSpot(x, y, 5.0f, 1.0f, 1.0f, 0.7f, 0.9f * glow);
    }
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The tree: picture 05, its background keyed out by the build (the 1993 one brings its own alpha)

// The tree over the screen, swaying about its foot at the bottom right: drawn as a grid whose points bend in the wind,
// the more the farther they are from the trunk, so the branches swing in a slow sway and the leaves at their ends
// flutter in a quicker, smaller one.
constexpr int TREE_COLUMNS = 32;
constexpr int TREE_ROWS = 18;

// The wind at a moment: the branches' slow sway with its gusts, the same for every point of the tree.
float SwayAt(float time)
{
    float sway = 26.0f * std::sin(time * 0.55f) + 11.0f * std::sin(time * 1.3f + 1.0f);
    float gust = 7.0f * std::sin(time * 0.23f + 2.0f) * std::sin(time * 0.9f);
    return sway + gust;
}

// Where a point of the picture (x, y on the screen) is blown to at time, by the sway SwayAt gives for it.
void BendInWind(float x, float y, float time, float sway, float *bentX, float *bentY)
{
    float fromFootX = (SCREEN_WIDTH - x) / SCREEN_WIDTH;
    float fromFootY = (SCREEN_HEIGHT - y) / SCREEN_HEIGHT;
    float reach = std::min(1.0f, std::sqrt(fromFootX * fromFootX + fromFootY * fromFootY));
    float bend = reach * std::sqrt(reach);
    float flutterX = 4.5f * std::sin(time * 3.1f + x * 0.021f + y * 0.017f);
    float flutterY = 3.5f * std::sin(time * 2.6f + x * 0.019f - y * 0.023f);
    // The sway turns about the foot: across at the top of the tree, down at its far left.
    *bentX = x + bend * (sway * fromFootY + flutterX * reach);
    *bentY = y + bend * (-sway * 0.45f * fromFootX + flutterY * reach);
}

// The tree picture's place: TREE_SCALE times the screen's size about its bottom right corner, pushed TREE_PAST_RIGHT
// past the screen's right edge and TREE_PAST_BOTTOM past its bottom, so its cut edges stay off the screen as it sways.
constexpr float TREE_SCALE = 1.06f;
constexpr float TREE_PAST_RIGHT = 95.0f;
constexpr float TREE_PAST_BOTTOM = 40.0f;

// The bending tree's grid: its points (row after row, TREE_COLUMNS + 1 a row) bent once a frame and drawn three times
// (the shadows, the tree and the light shafts' mask), as indexed triangles.
constexpr int TREE_POINTS = (TREE_COLUMNS + 1) * (TREE_ROWS + 1);

struct TreeVertex {
    float position[2];
    float texture[2];
};

std::array<TreeVertex, TREE_POINTS> treeGrid;
// The grid's cells as triangles: only those where the picture has some tree (the rest of it is keyed out), and for the
// shadows those and their neighbours (the shadow is a blurred mipmap); empty until MakeTreeIndices.
std::vector<uint16_t> treeIndices;
std::vector<uint16_t> shadowIndices;

// Which of the grid's cells show some of the tree: read from the picture's DXT5 alpha at the mipmap level with a block
// or more for each cell (a block's largest alpha, from its eight levels and the ones its texels use). All cells when the
// picture is not DXT5 or cannot be read.
std::vector<bool> FindTreeCells(GLuint texture)
{
    std::vector<bool> cells(static_cast<size_t>(TREE_COLUMNS * TREE_ROWS), true);
    glBindTexture(GL_TEXTURE_2D, texture);
    GLint format = 0;
    GLint width = 0;
    GLint height = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    if (format != GL_COMPRESSED_RGBA_S3TC_DXT5_EXT || width < 4 * TREE_COLUMNS || height < 4 * TREE_ROWS)
        return cells;
    int level = 0;
    while ((width >> (level + 1)) >= 4 * TREE_COLUMNS && (height >> (level + 1)) >= 4 * TREE_ROWS)
        level++;
    int blocksWide = (width >> level) / 4;
    int blocksHigh = (height >> level) / 4;
    std::vector<uint8_t> blocks(static_cast<size_t>(blocksWide * blocksHigh * 16));
    glGetCompressedTexImage(GL_TEXTURE_2D, level, blocks.data());
    std::vector<uint8_t> largest(static_cast<size_t>(blocksWide * blocksHigh));
    for (size_t block = 0; block < largest.size(); block++) {
        const uint8_t *bytes = &blocks[block * 16];
        int first = bytes[0];
        int second = bytes[1];
        std::array<int, 8> levels = {first, second, 0, 0, 0, 0, 0, 0};
        for (int step = 1; step < 7; step++) {
            if (first > second)
                levels[static_cast<size_t>(step + 1)] = ((7 - step) * first + step * second) / 7;
            else if (step < 5)
                levels[static_cast<size_t>(step + 1)] = ((5 - step) * first + step * second) / 5;
        }
        if (first <= second)
            levels[7] = 255;
        uint64_t indices = 0;
        for (int byte = 0; byte < 6; byte++)
            indices |= static_cast<uint64_t>(bytes[2 + byte]) << (8 * byte);
        int most = 0;
        for (int texel = 0; texel < 16; texel++)
            most = std::max(most, levels[static_cast<size_t>((indices >> (3 * texel)) & 7)]);
        largest[block] = static_cast<uint8_t>(most);
    }
    // A cell, with a block's margin round it, against the blocks under it (rows of blocks run down the picture).
    for (int row = 0; row < TREE_ROWS; row++) {
        for (int column = 0; column < TREE_COLUMNS; column++) {
            int left = std::max(0, column * blocksWide / TREE_COLUMNS - 1);
            int right = std::min(blocksWide - 1, ((column + 1) * blocksWide - 1) / TREE_COLUMNS + 1);
            int top = std::max(0, row * blocksHigh / TREE_ROWS - 1);
            int bottom = std::min(blocksHigh - 1, ((row + 1) * blocksHigh - 1) / TREE_ROWS + 1);
            bool tree = false;
            for (int y = top; y <= bottom && !tree; y++) {
                for (int x = left; x <= right && !tree; x++)
                    tree = largest[static_cast<size_t>(y * blocksWide + x)] > 2;
            }
            cells[static_cast<size_t>(row * TREE_COLUMNS + column)] = tree;
        }
    }
    return cells;
}

void AddCell(std::vector<uint16_t> &indices, int row, int column)
{
    auto corner = static_cast<uint16_t>(row * (TREE_COLUMNS + 1) + column);
    auto below = static_cast<uint16_t>(corner + TREE_COLUMNS + 1);
    for (uint16_t index : {corner, static_cast<uint16_t>(corner + 1), static_cast<uint16_t>(below + 1), corner, static_cast<uint16_t>(below + 1), below})
        indices.push_back(index);
}

void MakeTreeIndices(GLuint texture)
{
    std::vector<bool> cells = FindTreeCells(texture);
    treeIndices.clear();
    shadowIndices.clear();
    for (int row = 0; row < TREE_ROWS; row++) {
        for (int column = 0; column < TREE_COLUMNS; column++) {
            if (cells[static_cast<size_t>(row * TREE_COLUMNS + column)])
                AddCell(treeIndices, row, column);
            bool near = false;
            for (int y = std::max(0, row - 1); y <= std::min(TREE_ROWS - 1, row + 1); y++) {
                for (int x = std::max(0, column - 1); x <= std::min(TREE_COLUMNS - 1, column + 1); x++)
                    near = near || cells[static_cast<size_t>(y * TREE_COLUMNS + x)];
            }
            if (near)
                AddCell(shadowIndices, row, column);
        }
    }
}

void BendTree(double seconds)
{
    auto time = static_cast<float>(seconds);
    float sway = SwayAt(time);
    for (int row = 0; row <= TREE_ROWS; row++) {
        float v = static_cast<float>(row) / TREE_ROWS;
        float placedY = SCREEN_HEIGHT + TREE_PAST_BOTTOM - (1.0f - v) * SCREEN_HEIGHT * TREE_SCALE;
        for (int column = 0; column <= TREE_COLUMNS; column++) {
            float u = static_cast<float>(column) / TREE_COLUMNS;
            float placedX = SCREEN_WIDTH + TREE_PAST_RIGHT - (1.0f - u) * SCREEN_WIDTH * TREE_SCALE;
            TreeVertex &vertex = treeGrid[static_cast<size_t>(row * (TREE_COLUMNS + 1) + column)];
            BendInWind(placedX, placedY, time, sway, &vertex.position[0], &vertex.position[1]);
            vertex.texture[0] = u;
            vertex.texture[1] = v;
        }
    }
}

// The tree's grid as BendTree left it (the cells of indices), its texture bound and its colour and blending set by the
// caller, moved by offset.
void DrawTreeGrid(const std::vector<uint16_t> &indices, float offsetX, float offsetY)
{
    if (indices.empty())
        return;
    glPushMatrix();
    glTranslatef(offsetX, offsetY, 0.0f);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(TreeVertex), treeGrid.data()->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(TreeVertex), treeGrid.data()->texture);
    glDrawRangeElements(GL_TRIANGLES, 0, TREE_POINTS - 1, static_cast<GLsizei>(indices.size()), GL_UNSIGNED_SHORT, indices.data());
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glPopMatrix();
}

void DrawTree(GLuint texture, float visibility)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(visibility, visibility, visibility, visibility);
    DrawTreeGrid(treeIndices, 0.0f, 0.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- The leaves' shadows: the moon is high behind the tree, so the tree's shadow falls down and to the left across the
// hills and the text, soft (a smaller mipmap: the LOD bias), as the 1993 hills had the tree's shadow painted in

constexpr float SHADOW_OFFSET_X = -95.0f;
constexpr float SHADOW_OFFSET_Y = 75.0f;

void DrawLeafShadows(GLuint texture, float visibility)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 2.5f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.0f, 0.0f, 0.04f, 0.62f * visibility);
    DrawTreeGrid(shadowIndices, SHADOW_OFFSET_X, SHADOW_OFFSET_Y);
    glTexEnvf(GL_TEXTURE_FILTER_CONTROL, GL_TEXTURE_LOD_BIAS, 0.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

// --- Light shafts: moonlight from behind the tree's top right, through the gaps between its leaves, streaming toward
// the viewer: a glow with the tree drawn black over it, small, blurred out from the moon (render::BlurRadially), added

constexpr int SHAFT_WIDTH = 256;
constexpr int SHAFT_HEIGHT = 128;
constexpr float MOON_X = 900.0f;
constexpr float MOON_Y = 40.0f;

std::array<render::RenderTarget, 2> shaftTargets;

void DrawLightShafts(GLuint tree, float visibility)
{
    if (shaftTargets[0].framebuffer == 0 || shaftTargets[1].framebuffer == 0 || visibility <= 0.0f)
        return;
    render::BeginRenderTarget(shaftTargets[0]);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glScalef(1.0f / SCREEN_WIDTH, 1.0f / SCREEN_HEIGHT, 1.0f);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBindTexture(GL_TEXTURE_2D, dotTexture);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawSpot(MOON_X, MOON_Y, 640.0f, 1.0f, 1.0f, 1.0f, 1.0f);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, tree);
    glColor4f(0.0f, 0.0f, 0.0f, 1.0f);
    DrawTreeGrid(treeIndices, 0.0f, 0.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    GLuint shafts = render::BlurRadially(shaftTargets, MOON_X / SCREEN_WIDTH, MOON_Y / SCREEN_HEIGHT, 1.018f);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, shafts);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    float strength = 0.85f * visibility;
    glColor4f(0.45f * strength, 0.55f * strength, 0.8f * strength, 1.0f);
    render::DrawTexturedQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

void DrawBlack(float alpha)
{
    if (alpha <= 0.0f)
        return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.0f, 0.0f, 0.0f, alpha);
    render::DrawTexturedQuad(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
}

const render::Picture *forest = nullptr;
bool prepared = false;
bool textReady = false;
demo::preparation::Ticket preparedTicket = 0;  // the preparation's last step

}  // namespace

namespace parts {

void PrepareMntscrl()
{
    if (prepared)
        return;
    prepared = true;
    render::PreparePicture(FOREST_PICTURE);
    demo::preparation::RunInBackground([] {
        hillsTexels = MakeHills();
        cloudLuminance = MakeCloudTexels();
        textReady = MakeTextTexels();
        if (textReady)
            MakeTextMesh();
        MakeGroundMesh();
    });
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        hillsTexture = render::UploadCompressed(hillsTexels);
        hillsTexels = render::CompressedTexels{};
        cloudTexture = MakeCloudTexture(cloudLuminance);
        cloudLuminance = std::vector<uint8_t>();
        if (textReady)
            UploadText();
    });
}

void StartMntscrl()
{
    PrepareMntscrl();
    demo::preparation::Finish(preparedTicket);
    forest = &render::LoadPicture(FOREST_PICTURE);
    if (forest->texture != 0)
        MakeTreeIndices(forest->texture);
    dotTexture = render::MakeSoftDotTexture(64);
    for (render::RenderTarget &target : shaftTargets)
        target = render::CreateRenderTarget(SHAFT_WIDTH, SHAFT_HEIGHT);
}

void DrawMntscrl(const demo::PartTime &time)
{
    double seconds = time.seconds;
    float hills = Ease(seconds, SCROLL_START, HILLS_IN);
    bool hillsShown = hillsTexture != 0 && hills > 0.0f;
    // The hills cover the whole screen, and nothing here tests depth.
    if (!hillsShown) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    render::BeginScreenSpace();
    BendTree(seconds);
    if (hillsShown) {
        DrawHillsWithClouds(seconds, hills);
        DrawGround(seconds);
    }
    if (textReady && seconds >= SCROLL_START)
        DrawScroller((seconds - SCROLL_START) * COLUMNS_A_SECOND, hills);
    if (forest->texture != 0 && hills > 0.0f)
        DrawLeafShadows(forest->texture, hills);
    DrawLights(seconds, hills);
    float tree = Ease(seconds, 0.0, TREE_FADE);
    if (forest->texture != 0) {
        DrawTree(forest->texture, tree);
        DrawLightShafts(forest->texture, hills);
    }
    DrawBlack(Ease(seconds, FADE_OUT, FADE_OUT + FADE_OUT_LENGTH));
}

void StopMntscrl()
{
    glDeleteTextures(1, &hillsTexture);
    glDeleteTextures(1, &textTexture);
    glDeleteTextures(1, &textGlowTexture);
    glDeleteTextures(1, &dotTexture);
    glDeleteTextures(1, &cloudTexture);
    for (render::RenderTarget &target : shaftTargets)
        render::FreeRenderTarget(target);
    cloudTexture = 0;
    hillsTexture = 0;
    textTexture = 0;
    textGlowTexture = 0;
    dotTexture = 0;
    render::ReleasePicture(FOREST_PICTURE);
    prepared = false;
}

}  // namespace parts
