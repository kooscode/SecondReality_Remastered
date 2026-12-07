// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// PLZPART remastered: the plasma and the plasma cube. The 1993 part (WILDF's PLZPART, the port's plzpart.cpp) comes out of
// a white screen into a full-screen sine plasma, two plasmas interlaced, each pixel's colour the sum of two sine waves
// whose phases are warped by two more; three times the plasma drops off the bottom of the screen and comes back in a new
// palette with new phases (red and blue, then blue, green and white, then grey), the third time it does not come back.
// Here each drop is a dissolve from the old plasma into the new one, the last into black.
// Then a cube flies in from below, its faces painted with flowing sine patterns in three palettes and shaded by a light
// that swings around it, turns along a spline for half a minute and goes dark as the light moves behind it.
//
// Here the plasma fills the 16:9 screen at 1280 x 720 on a fine grid whose vertices carry each plasma's two phases as
// texture coordinates into a texture of every pair's colour, so the GPU paints the palette smoothly between them; the two
// plasmas are mixed in the register combiners, and the plasma is lit as a glossy liquid surface (its value as height)
// with a specular sheen, and glows. The cube is lit per vertex by the 1993 light, its faces carry the same patterns live,
// it glows, and it floats in deep space within a soft halo of its own colours: a nebula on a sky box (a cube map its
// gloss reflects too), drawn a row a frame through the plasma, and stars in layers drifting past each other. It flies
// farther off than in 1993, sweeping in arcs about its 1993 path and coming close on two brief passes, and at the end
// the camera swings round toward MINVBALL's balls (scene/turn_between_parts.hpp), the cube sliding away and space
// fading out. The timing, palettes, phases, spline, turns and light are the 1993 part's, measured on it (the port's
// headless build).

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>
#include <xodk.hpp>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/halo_glow.hpp"
#include "render/sprites.hpp"
#include "render/text.hpp"
#include "scene/nebula_sky.hpp"
#include "scene/turn_between_parts.hpp"

namespace {

using xodk::math::Vector3;

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr float PI = std::numbers::pi_v<float>;

// A colour, 0 to 1 a channel.
struct Colour {
    float red;
    float green;
    float blue;
};

// The 1993 palettes' ramp (PLZPART's PTAU): from 0 at step 0 up to 1 at step 64, a half cosine.
float Ramp(float step)
{
    return 0.5f - 0.5f * std::cos(PI * step / 64.0f);
}

// Ticks of the 1993 part's 70 Hz clock from since to seconds.
double TicksBetween(double since, double seconds)
{
    return (seconds - since) * demo::VGA_HZ;
}

// --- The 1993 script

// Seconds into the part. The plasma comes out of white from PLASMA_START over 128 ticks; at each drop's start the 1993
// plasma fell off the screen and came back in its next palette (here it dissolves into it: PlasmaAt). After the third
// drop the screen stays black until the cube.
constexpr double PLASMA_START = 1.094;
constexpr double FADE_FROM_WHITE_TICKS = 128.0;
constexpr std::array<double, 3> DROP_STARTS = {15.016, 29.784, 37.168};
constexpr double CUBE_START = 38.764;

// --- The plasma's waves

// The 1993 part's three tables (PSINI, LSINI16 and LSINI4) are sums of sines over 4096 steps a turn: the colour each
// phase adds, and the two warps of the phases. Each harmonic is a number of turns over the table and an amplitude.
constexpr int WAVE_STEPS = 4096;

struct Harmonic {
    float turns;
    float amplitude;
};

constexpr Harmonic COLOUR_WAVE[] = {{1.0f, 55.0f}, {6.0f, 5.0f}};
constexpr Harmonic WIDE_WARP[] = {{1.0f, 880.0f}, {4.0f, 80.0f}, {17.0f, 48.0f}};
constexpr Harmonic NARROW_WARP[] = {{1.0f, 440.0f}, {5.0f, 64.0f}, {15.0f, 16.0f}};

// The three waves sampled over one turn, and once more at the end so a lookup can read its next step.
std::vector<float> colourWave;
std::vector<float> wideWarp;
std::vector<float> narrowWarp;

std::vector<float> SampleWave(float mean, std::span<const Harmonic> harmonics)
{
    std::vector<float> wave(WAVE_STEPS + 1);
    for (int step = 0; step <= WAVE_STEPS; step++) {
        float value = mean;
        for (const Harmonic &harmonic : harmonics)
            value += harmonic.amplitude * std::sin(2.0f * PI * harmonic.turns * static_cast<float>(step) / WAVE_STEPS);
        wave[static_cast<size_t>(step)] = value;
    }
    return wave;
}

// value (of size below 16384) in 256ths, rounded: adding 1.5 x 2^23 leaves them in a float's low bits, where the
// processor's x87 unit would otherwise switch its rounding mode for each conversion (which costs most of a plasma
// frame's thousands of reads).
int ToFixedPoint(float value)
{
    float shifted = value * 256.0f + 12582912.0f;
    return static_cast<int>(std::bit_cast<uint32_t>(shifted) & 0x7FFFFFu) - 0x400000;
}

// A wave at any phase (in steps, wrapping at a turn), between its two nearest samples.
float ReadWave(const std::vector<float> &wave, float phase)
{
    int fixed = ToFixedPoint(phase);
    auto step = static_cast<size_t>((fixed >> 8) & (WAVE_STEPS - 1));
    float share = static_cast<float>(fixed & 255) * (1.0f / 256.0f);
    return wave[step] + (wave[step + 1] - wave[step]) * share;
}

// --- The plasma's phases

// One plasma's four phases (the 1993 part's k1-k4 or l1-l4), in wave steps.
struct PlasmaPhases {
    float phases[4];
};

// How far each phase moves a tick, for the two plasmas (COPPER.ASM's moveplz).
constexpr float FIRST_PLASMA_SPEEDS[4] = {-3.0f, -2.0f, 1.0f, 2.0f};
constexpr float SECOND_PLASMA_SPEEDS[4] = {-1.0f, -2.0f, 2.0f, 3.0f};

// The phases each plasma starts from, at the part's start and after the first two drops (PLZ.C's inittable): the first
// plasma's four, then the second's.
constexpr float STARTING_PHASES[3][8] = {
    {3500.0f, 2300.0f, 3900.0f, 3670.0f, 1000.0f, 2000.0f, 3000.0f, 4000.0f},
    {1500.0f, 2300.0f, 3900.0f, 1670.0f, 1000.0f, 2000.0f, 4000.0f, 4000.0f},
    {3500.0f, 3300.0f, 2900.0f, 2670.0f, 3500.0f, 1000.0f, 3000.0f, 1000.0f},
};

// The first or second plasma's phases ticks after they started from STARTING_PHASES[start].
PlasmaPhases PhasesAt(int start, bool second, double ticks)
{
    const float *speeds = second ? SECOND_PLASMA_SPEEDS : FIRST_PLASMA_SPEEDS;
    PlasmaPhases result{};
    for (int index = 0; index < 4; index++) {
        double phase = STARTING_PHASES[start][index + (second ? 4 : 0)] + speeds[index] * ticks;
        result.phases[index] = static_cast<float>(phase - WAVE_STEPS * std::floor(phase / WAVE_STEPS));
    }
    return result;
}

// The two phases of one plasma at a point of the 1993 screen: column (0 to 84, four pixels each) and row (0 to 280).
// The first is the colour wave's phase warped along a diagonal by the wide warp, the second warped by the narrow one
// (ASMYT.ASM's plzline).
void PhasesOfPoint(const PlasmaPhases &plasma, float column, float row, float &first, float &second)
{
    first = 40.0f * column + ReadWave(wideWarp, row + plasma.phases[1] - 4.0f * column + 320.0f) + plasma.phases[0];
    second = ReadWave(narrowWarp, row + plasma.phases[3] + 48.0f * column) + 2.0f * row + plasma.phases[2] - 4.0f * column + 320.0f;
}

// --- The plasma's palettes

// The three palettes the plasma shows (PLZ.C's init_plz: "RGB", "RB-black" and "white"), 256 colours each: index 0 is
// black, then four runs of 64 between the ramp's ends.
constexpr int PALETTE_COUNT = 3;

std::array<Colour, 256> MakePlasmaPalette(int palette)
{
    std::array<Colour, 256> colours{};
    for (int index = 1; index < 256; index++) {
        int run = index / 64;
        float rising = Ramp(static_cast<float>(index % 64));
        float falling = Ramp(static_cast<float>(63 - index % 64));
        Colour &colour = colours[static_cast<size_t>(index)];
        if (palette == 0) {
            const Colour runs[4] = {{rising, 0.0f, 0.0f}, {falling, 0.0f, 0.0f}, {0.0f, 0.0f, rising}, {rising, 0.0f, falling}};
            colour = runs[run];
        } else if (palette == 1) {
            const Colour runs[4] = {{rising, 0.0f, 0.0f}, {falling, 0.0f, rising}, {0.0f, rising, falling}, {rising, 1.0f, rising}};
            colour = runs[run];
        } else {
            // The 1993 grey stopped at half brightness; here it is silver, the sheen above it white.
            const float greys[4] = {0.0f, rising, falling, 0.0f};
            float grey = 0.62f * greys[run];
            colour = {grey * 0.92f, grey * 0.97f, grey};
        }
    }
    return colours;
}

// --- The pair texture

// A texture of every pair of phases' colour: across, the first phase over a turn; down, the second; the colour is the
// palette's at the sum of the colour wave at both, read between its entries. The plasma's vertices carry their phases
// as coordinates into it, so its colours stay smooth however far apart the vertices are.
constexpr int PAIR_TEXTURE_SIZE = 256;

// The pair texture's texels for palette (RGBA). Any thread, once the waves are sampled.
std::vector<GLubyte> MakePairTexels(int palette)
{
    std::array<Colour, 256> colours = MakePlasmaPalette(palette);
    std::vector<float> waveAtTexel(PAIR_TEXTURE_SIZE);
    for (int texel = 0; texel < PAIR_TEXTURE_SIZE; texel++)
        waveAtTexel[static_cast<size_t>(texel)] = ReadWave(colourWave, (static_cast<float>(texel) + 0.5f) * WAVE_STEPS / PAIR_TEXTURE_SIZE);
    std::vector<GLubyte> pixels(static_cast<size_t>(PAIR_TEXTURE_SIZE * PAIR_TEXTURE_SIZE * 4));
    for (int down = 0; down < PAIR_TEXTURE_SIZE; down++) {
        for (int across = 0; across < PAIR_TEXTURE_SIZE; across++) {
            float index = std::clamp(waveAtTexel[static_cast<size_t>(across)] + waveAtTexel[static_cast<size_t>(down)], 0.0f, 254.99f);
            auto entry = static_cast<size_t>(index);
            float share = index - static_cast<float>(entry);
            const Colour &low = colours[entry];
            const Colour &high = colours[entry + 1];
            GLubyte *pixel = &pixels[static_cast<size_t>((down * PAIR_TEXTURE_SIZE + across) * 4)];
            pixel[0] = static_cast<GLubyte>(255.0f * (low.red + (high.red - low.red) * share));
            pixel[1] = static_cast<GLubyte>(255.0f * (low.green + (high.green - low.green) * share));
            pixel[2] = static_cast<GLubyte>(255.0f * (low.blue + (high.blue - low.blue) * share));
            pixel[3] = 255;
        }
    }
    return pixels;
}

GLuint UploadPairTexture(const std::vector<GLubyte> &pixels)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, PAIR_TEXTURE_SIZE, PAIR_TEXTURE_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return texture;
}

// --- The plasma's surface

// The grid the plasma is drawn on, over the 1993 plasma's 84 columns and 280 rows stretched to the screen.
constexpr int GRID_COLUMNS = 112;
constexpr int GRID_ROWS = 63;
constexpr float PLASMA_COLUMNS = 84.0f;
constexpr float PLASMA_ROWS = 280.0f;
// How steep the plasma's value stands as a height: the larger, the deeper its folds look.
constexpr float SURFACE_DEPTH = 900.0f;
// Where the light comes from: up and to the left, towards the viewer (screen space, y down).
constexpr Vector3 SURFACE_LIGHT = {-0.42f, -0.58f, 0.70f};

// A vertex of the grid: where it is on the screen, both plasmas' phases there, and its light.
struct PlasmaVertex {
    float position[2];
    float firstPhases[2];   // the first plasma's phases, in turns
    float secondPhases[2];  // the second plasma's
    GLubyte shade[4];       // how lit the surface is
    float sheen[3];         // its specular highlight
};

// This frame's grids, one for each plasma on the screen (two while one dissolves into the next): built once a frame
// into buffer objects and drawn from them twice, into the glow's source and onto the screen.
std::array<std::vector<PlasmaVertex>, 2> plasmaGrids;
std::array<GLuint, 2> plasmaBuffers = {};
// The palette each grid was last lit for (-1 for none), and the frames built, for lighting the two plasmas of a
// dissolve in turn.
std::array<int, 2> plasmaGridPalettes = {-1, -1};
unsigned plasmaFrames = 0;
std::vector<float> plasmaHeights;          // the plasma's value at each vertex, 0 to 1, as the surface's height
std::vector<GLushort> plasmaStrip;         // the grid as one triangle strip
GLuint pairTextures[PALETTE_COUNT] = {};   // each palette's texture of every pair of phases

// One strip over the whole grid, rows joined by repeated vertices.
void MakePlasmaStrip()
{
    plasmaStrip.clear();
    for (int row = 0; row < GRID_ROWS; row++) {
        if (row > 0)
            plasmaStrip.push_back(static_cast<GLushort>(row * (GRID_COLUMNS + 1)));
        for (int column = 0; column <= GRID_COLUMNS; column++) {
            plasmaStrip.push_back(static_cast<GLushort>(row * (GRID_COLUMNS + 1) + column));
            plasmaStrip.push_back(static_cast<GLushort>((row + 1) * (GRID_COLUMNS + 1) + column));
        }
        if (row + 1 < GRID_ROWS)
            plasmaStrip.push_back(static_cast<GLushort>((row + 1) * (GRID_COLUMNS + 1) + GRID_COLUMNS));
    }
}

// The plasma's vertices into plasmaVertices for the two plasmas' phases, moved down by drop pixels, its light times
// brightness, its sheen times sheenStrength; without relight only the phases, the light kept from the last build.
void BuildPlasma(std::vector<PlasmaVertex> &plasmaVertices, const PlasmaPhases &first, const PlasmaPhases &second, float drop, float brightness,
                 float sheenStrength, bool relight)
{
    constexpr int width = GRID_COLUMNS + 1;
    plasmaVertices.resize(static_cast<size_t>(width * (GRID_ROWS + 1)));
    plasmaHeights.resize(plasmaVertices.size());
    for (int row = 0; row <= GRID_ROWS; row++) {
        float plasmaRow = PLASMA_ROWS * static_cast<float>(row) / GRID_ROWS;
        for (int column = 0; column <= GRID_COLUMNS; column++) {
            float plasmaColumn = PLASMA_COLUMNS * static_cast<float>(column) / GRID_COLUMNS;
            size_t index = static_cast<size_t>(row * width + column);
            PlasmaVertex &vertex = plasmaVertices[index];
            float phases[4];
            PhasesOfPoint(first, plasmaColumn, plasmaRow, phases[0], phases[1]);
            PhasesOfPoint(second, plasmaColumn, plasmaRow, phases[2], phases[3]);
            vertex.position[0] = SCREEN_WIDTH * static_cast<float>(column) / GRID_COLUMNS;
            vertex.position[1] = SCREEN_HEIGHT * static_cast<float>(row) / GRID_ROWS + drop;
            vertex.firstPhases[0] = phases[0] / WAVE_STEPS;
            vertex.firstPhases[1] = phases[1] / WAVE_STEPS;
            vertex.secondPhases[0] = phases[2] / WAVE_STEPS;
            vertex.secondPhases[1] = phases[3] / WAVE_STEPS;
            if (!relight)
                continue;
            float sum = 0.0f;
            for (float phase : phases)
                sum += ReadWave(colourWave, phase);
            plasmaHeights[index] = sum / 500.0f;
        }
    }
    if (!relight)
        return;
    Vector3 light = xodk::math::Normalize(SURFACE_LIGHT);
    Vector3 halfway = xodk::math::Normalize(light + Vector3{0.0f, 0.0f, 1.0f});
    constexpr float cellWidth = static_cast<float>(SCREEN_WIDTH) / GRID_COLUMNS;
    constexpr float cellHeight = static_cast<float>(SCREEN_HEIGHT) / GRID_ROWS;
    for (int row = 0; row <= GRID_ROWS; row++) {
        int above = std::max(row - 1, 0);
        int below = std::min(row + 1, GRID_ROWS);
        for (int column = 0; column <= GRID_COLUMNS; column++) {
            int left = std::max(column - 1, 0);
            int right = std::min(column + 1, GRID_COLUMNS);
            float slopeAcross = (plasmaHeights[static_cast<size_t>(row * width + right)] - plasmaHeights[static_cast<size_t>(row * width + left)]) /
                                (cellWidth * static_cast<float>(right - left));
            float slopeDown = (plasmaHeights[static_cast<size_t>(below * width + column)] - plasmaHeights[static_cast<size_t>(above * width + column)]) /
                              (cellHeight * static_cast<float>(below - above));
            Vector3 normal = xodk::math::Normalize(Vector3{-slopeAcross * SURFACE_DEPTH, -slopeDown * SURFACE_DEPTH, 1.0f});
            float diffuse = std::clamp(0.84f + 0.75f * (xodk::math::Dot(normal, light) - light.z), 0.3f, 1.0f) * brightness;
            float facing = std::max(xodk::math::Dot(normal, halfway), 0.0f);
            // facing^32, by squaring.
            float sheen = facing * facing;
            sheen *= sheen;
            sheen *= sheen;
            sheen *= sheen;
            sheen *= sheen;
            sheen *= sheenStrength * brightness;
            PlasmaVertex &vertex = plasmaVertices[static_cast<size_t>(row * width + column)];
            auto shade = static_cast<GLubyte>(255.0f * diffuse);
            vertex.shade[0] = shade;
            vertex.shade[1] = shade;
            vertex.shade[2] = shade;
            vertex.shade[3] = 255;
            vertex.sheen[0] = sheen;
            vertex.sheen[1] = sheen * 0.96f;
            vertex.sheen[2] = sheen * 0.9f;
        }
    }
}

// The combiners mix the two plasmas as the 1993 screen's interlace looked from a distance: their average, brightened
// where they differ (by a quarter of the difference), as light mixes; times the shade, plus the sheen.
void SetUpPlasmaCombiners()
{
    const GLfloat quarter[4] = {0.25f, 0.25f, 0.25f, 0.25f};
    const GLfloat half[4] = {0.5f, 0.5f, 0.5f, 0.5f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 5);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, quarter);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, half);
    // Stage 0: spare0 = first - second; stage 1: spare1 = second - first (signed).
    const GLenum stages[2] = {GL_COMBINER0_NV, GL_COMBINER1_NV};
    const GLenum plasmas[2] = {GL_TEXTURE0_ARB, GL_TEXTURE1_ARB};
    const GLenum differences[2] = {GL_SPARE0_NV, GL_SPARE1_NV};
    for (int stage = 0; stage < 2; stage++) {
        glCombinerInputNV(stages[stage], GL_RGB, GL_VARIABLE_A_NV, plasmas[stage], GL_UNSIGNED_IDENTITY_NV, GL_RGB);
        glCombinerInputNV(stages[stage], GL_RGB, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
        glCombinerInputNV(stages[stage], GL_RGB, GL_VARIABLE_C_NV, plasmas[1 - stage], GL_SIGNED_NEGATE_NV, GL_RGB);
        glCombinerInputNV(stages[stage], GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
        glCombinerOutputNV(stages[stage], GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, differences[stage], GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    // Stage 2: spare0 = (the positive parts of both differences) x a quarter.
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER2_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Stage 3: spare1 = the average.
    glCombinerInputNV(GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER3_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Stage 4: spare0 = the brightening + the average.
    glCombinerInputNV(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER4_NV, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER4_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Final: spare0 x shade + sheen, opaque.
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
}

// Draws grid (built into its buffer) with the pair texture of palette (the caller sets the projection).
void DrawPlasmaSurface(size_t grid, int palette)
{
    const std::vector<PlasmaVertex> &plasmaVertices = plasmaGrids[grid];
    if (plasmaVertices.empty())
        return;
    auto field = [](size_t offset) {
        return reinterpret_cast<const void *>(offset);
    };
    glBindBuffer(GL_ARRAY_BUFFER, plasmaBuffers[grid]);
    GLuint texture = pairTextures[palette];
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, texture);
    glEnable(GL_TEXTURE_2D);
    SetUpPlasmaCombiners();
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(PlasmaVertex), field(offsetof(PlasmaVertex, position)));
    glEnableClientState(GL_COLOR_ARRAY);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(PlasmaVertex), field(offsetof(PlasmaVertex, shade)));
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glSecondaryColorPointer(3, GL_FLOAT, sizeof(PlasmaVertex), field(offsetof(PlasmaVertex, sheen)));
    glClientActiveTexture(GL_TEXTURE0);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2, GL_FLOAT, sizeof(PlasmaVertex), field(offsetof(PlasmaVertex, firstPhases)));
    glClientActiveTexture(GL_TEXTURE1);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2, GL_FLOAT, sizeof(PlasmaVertex), field(offsetof(PlasmaVertex, secondPhases)));
    glDrawRangeElements(GL_TRIANGLE_STRIP, 0, static_cast<GLuint>(plasmaVertices.size() - 1), static_cast<GLsizei>(plasmaStrip.size()),
                        GL_UNSIGNED_SHORT, plasmaStrip.data());
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glClientActiveTexture(GL_TEXTURE0);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glActiveTexture(GL_TEXTURE1);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
}

// A flat colour over the whole screen, blended by its alpha.
void CoverScreen(float red, float green, float blue, float alpha)
{
    if (alpha <= 0.0f)
        return;
    render::BeginScreenSpace();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(red, green, blue, std::min(alpha, 1.0f));
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glVertex2f(SCREEN_WIDTH, 0.0f);
    glEnd();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
}

// --- The plasma's script

// How strong the sheen is over each palette: less over the silver, which is bright already.
constexpr float SHEEN_BY_PALETTE[PALETTE_COUNT] = {0.65f, 0.6f, 0.4f};

// The 1993 plasma dropped off the bottom of the screen at each drop and came back in its new palette; here the old
// plasma dissolves into the new one instead, over CROSS_TICKS from the drop's start (the user's wish), and the last
// drop dissolves into the black before the cube.
constexpr double CROSS_TICKS = 96.0;

// One plasma on the screen: its palette and starting phases, the ticks since they started, and how bright it is.
struct PlasmaLayer {
    int palette = 0;
    double ticks = 0.0;
    float brightness = 1.0f;
};

// What the screen shows at a moment: up to two plasmas (the old and the new one during a dissolve) and how much of the
// white the first comes out of is left.
struct PlasmaMoment {
    std::array<PlasmaLayer, 2> layers{};
    int layerCount = 0;
    float white = 0.0f;
};

PlasmaMoment PlasmaAt(double seconds)
{
    PlasmaMoment moment;
    if (seconds < PLASMA_START) {
        moment.white = 1.0f;
        return moment;
    }
    moment.white = static_cast<float>(std::clamp(1.0 - TicksBetween(PLASMA_START, seconds) / FADE_FROM_WHITE_TICKS, 0.0, 1.0));
    PlasmaLayer current{0, TicksBetween(0.0, seconds), 1.0f};
    for (size_t drop = 0; drop < DROP_STARTS.size(); drop++) {
        double ticks = TicksBetween(DROP_STARTS[drop], seconds);
        if (ticks < 0.0)
            break;
        double linear = std::clamp(ticks / CROSS_TICKS, 0.0, 1.0);
        auto share = static_cast<float>(linear * linear * (3.0 - 2.0 * linear));
        bool last = drop + 1 == DROP_STARTS.size();
        PlasmaLayer next{static_cast<int>(drop) + 1, ticks, share};
        if (share >= 1.0f) {
            if (last)
                return moment;
            current = next;
            continue;
        }
        current.brightness = 1.0f - share;
        moment.layers[0] = current;
        moment.layerCount = 1;
        if (!last) {
            moment.layers[1] = next;
            moment.layerCount = 2;
        }
        return moment;
    }
    moment.layers[0] = current;
    moment.layerCount = 1;
    return moment;
}

// The grids of the moment's plasmas. While two are on the screen (a dissolve) each is lit every other frame, its light
// a frame old in between (which does not show), as building both in full does not fit in a frame.
void BuildLayers(const PlasmaMoment &moment)
{
    plasmaFrames++;
    for (int index = 0; index < moment.layerCount; index++) {
        const PlasmaLayer &layer = moment.layers[static_cast<size_t>(index)];
        PlasmaPhases first = PhasesAt(layer.palette, false, layer.ticks);
        PlasmaPhases second = PhasesAt(layer.palette, true, layer.ticks);
        std::vector<PlasmaVertex> &grid = plasmaGrids[static_cast<size_t>(index)];
        int &litFor = plasmaGridPalettes[static_cast<size_t>(index)];
        bool relight = moment.layerCount == 1 || litFor != layer.palette || plasmaFrames % 2 == static_cast<unsigned>(index);
        BuildPlasma(grid, first, second, 0.0f, layer.brightness, SHEEN_BY_PALETTE[layer.palette], relight);
        litFor = layer.palette;
        GLuint &buffer = plasmaBuffers[static_cast<size_t>(index)];
        if (buffer == 0)
            glGenBuffers(1, &buffer);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(grid.size() * sizeof(PlasmaVertex)), grid.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
}

// The moment's plasmas as BuildLayers built them, the second added over the first (each already scaled by its
// brightness, so the sum dissolves one into the other).
void DrawLayers(const PlasmaMoment &moment)
{
    for (int index = 0; index < moment.layerCount; index++) {
        if (index > 0) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE);
        }
        DrawPlasmaSurface(static_cast<size_t>(index), moment.layers[static_cast<size_t>(index)].palette);
        glDisable(GL_BLEND);
    }
}

void DrawPlasma(double seconds)
{
    PlasmaMoment moment = PlasmaAt(seconds);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (moment.layerCount > 0) {
        BuildLayers(moment);
        render::BeginScreenSpace();
        render::halo::BeginSource();
        DrawLayers(moment);
        render::halo::EndSource();
        DrawLayers(moment);
        render::halo::AddToScreen(0.6f, 0.8f);
    }
    CoverScreen(1.0f, 1.0f, 1.0f, moment.white);
}

// --- The cube's flight

// The 1993 part's key frames (PLZPART's RATA.INC), one every 64 ticks: the cube's position across and down and its
// distance (its corners are 125 from its centre), its turns about x, y and z, and the light's tilt from straight down
// and its turn about the view (1024 a turn). After the last key the cube rests with the light behind it.
constexpr int CUBE_KEY_VALUES = 8;
constexpr float CUBE_KEYS[][CUBE_KEY_VALUES] = {
    {0, 2000, 500, 0, 400, 600, 0, 0},       {0, 2000, 500, 100, 500, 700, 0, 0},     {0, 2000, 500, 200, 600, 800, 0, 0},
    {0, 2000, 500, 300, 700, 700, 0, 0},     {0, 2000, 500, 400, 800, 600, 0, 0},     {0, -150, 500, 500, 700, 500, 0, 0},
    {0, 0, 500, 600, 600, 400, 0, 0},        {0, 0, 500, 700, 500, 300, 0, 0},        {0, 0, 500, 800, 400, 200, 32, 0},
    {0, 0, 500, 700, 300, 100, 64, 0},       {0, 0, 500, 600, 200, 0, 96, 0},         {0, 0, 450, 500, 100, 100, 128, 0},
    {0, 0, 400, 400, 0, 200, 160, 0},        {0, 0, 350, 300, 100, 300, 192, 0},      {0, 0, 300, 200, 200, 400, 224, 0},
    {0, 0, 300, 100, 300, 500, 256, 0},      {0, 0, 300, 0, 400, 600, 256, 0},        {0, 0, 300, 100, 500, 700, 256, 0},
    {0, 0, 300, 200, 600, 800, 256, 0},      {0, 0, 300, 300, 700, 700, 256, 0},      {0, 0, 300, 400, 800, 600, 256, 0},
    {0, 0, 300, 500, 700, 500, 256, 0},      {0, 0, 300, 600, 600, 400, 256, 0},      {0, 0, 300, 700, 500, 300, 256, 0},
    {0, 0, 300, 800, 400, 200, 256, 0},      {0, 0, 300, 700, 300, 100, 256, 0},      {0, 0, 300, 600, 200, 0, 256, 0},
    {0, 0, 300, 500, 100, 100, 256, 0},      {0, 0, 300, 400, 0, 200, 256, 0},        {0, 0, 300, 300, 100, 300, 256, 0},
    {0, 0, 300, 200, 200, 400, 256, 0},      {0, 0, 300, 100, 300, 500, 256, 0},      {0, 0, 350, 0, 400, 400, 0, 128},
    {0, 0, 400, 100, 300, 300, 64, 256},     {0, 0, 450, 200, 200, 200, 128, 384},    {0, 0, 500, 100, 100, 100, 192, 512},
    {0, 0, 500, 0, 0, 0, 256, 512},
};
constexpr int CUBE_KEY_COUNT = static_cast<int>(std::size(CUBE_KEYS));
// The flight starts at the fifth key and moves one key a CUBE_TICKS_PER_KEY ticks.
constexpr double CUBE_FIRST_KEY = 4.0;
constexpr double CUBE_TICKS_PER_KEY = 64.0;
constexpr float KEY_ANGLE = 2.0f * PI / 1024.0f;

// Where the cube is: its position (the 1993 view's axes: x right, y down, z away from the viewer), its turns and the
// light's angles in radians.
struct CubePose {
    Vector3 position;
    float turnX;
    float turnY;
    float turnZ;
    float lightTilt;
    float lightTurn;
};

// The pose ticks into the flight: the keys blended four at a time with the 1993 spline's weights (SPLINE.INC), quarter
// waves that pass each key smoothly on to the next.
CubePose CubePoseAt(double ticks)
{
    double position = CUBE_FIRST_KEY + ticks / CUBE_TICKS_PER_KEY;
    auto key = static_cast<int>(std::floor(position));
    float share = static_cast<float>(position - std::floor(position));
    float sine = std::sin(0.5f * PI * share);
    float cosine = std::cos(0.5f * PI * share);
    const float weights[4] = {0.25f * (1.0f - sine), 0.25f * (1.0f + cosine), 0.25f * (1.0f + sine), 0.25f * (1.0f - cosine)};
    float values[CUBE_KEY_VALUES] = {};
    for (int step = 0; step < 4; step++) {
        const float *keyValues = CUBE_KEYS[std::clamp(key + step, 0, CUBE_KEY_COUNT - 1)];
        for (int value = 0; value < CUBE_KEY_VALUES; value++)
            values[value] += weights[step] * keyValues[value];
    }
    return CubePose{{values[0], values[1], values[2]}, values[3] * KEY_ANGLE, values[4] * KEY_ANGLE, values[5] * KEY_ANGLE,
                    values[6] * KEY_ANGLE, values[7] * KEY_ANGLE};
}

// The cube's turn as the three rows of a matrix (VECT.C's count_const): turns about z, then y, then x.
struct Turn {
    Vector3 rows[3];
};

Turn TurnOf(const CubePose &pose)
{
    float sineX = std::sin(pose.turnX);
    float cosineX = std::cos(pose.turnX);
    float sineY = std::sin(pose.turnY);
    float cosineY = std::cos(pose.turnY);
    float sineZ = std::sin(pose.turnZ);
    float cosineZ = std::cos(pose.turnZ);
    Turn turn;
    turn.rows[0] = {cosineY * cosineZ, cosineY * sineZ, -sineY};
    turn.rows[1] = {sineX * sineY * cosineZ - cosineX * sineZ, sineX * sineY * sineZ + cosineX * cosineZ, cosineY * sineX};
    turn.rows[2] = {cosineX * sineY * cosineZ + sineX * sineZ, cosineX * sineY * sineZ - sineX * cosineZ, cosineY * cosineX};
    return turn;
}

Vector3 Apply(const Turn &turn, Vector3 point)
{
    return {xodk::math::Dot(turn.rows[0], point), xodk::math::Dot(turn.rows[1], point), xodk::math::Dot(turn.rows[2], point)};
}

// Where the light comes from, in the 1993 view's axes: straight down at no tilt, swinging behind the cube as it tilts.
Vector3 LightOf(const CubePose &pose)
{
    float sineTilt = std::sin(pose.lightTilt);
    return {-sineTilt * std::sin(pose.lightTurn), -std::cos(pose.lightTilt), -sineTilt * std::cos(pose.lightTurn)};
}

// --- The cube's faces

// The patterns on the faces (PLZFILL.C's initvect): a sine of the height and of a sine across, in one of three 64-colour
// palettes, each row shifted sideways by a sine that rolls down the face a row a tick. The face spans the pattern's
// columns 64 to 190 and rows 4 to 60; the pattern's phase (a turn every 512) is the vertices' texture coordinate into
// a texture of the palette over one turn of the sine.
constexpr int FACE_PALETTES = 3;
constexpr int FACE_TEXTURE_WIDTH = 512;
constexpr int FACE_TEXTURE_HEIGHT = 4;

Colour FacePaletteColour(int palette, float index)
{
    float step = std::clamp(index, 0.0f, 63.99f);
    float low = std::min(step, 32.0f) / 32.0f;
    float high = std::max(step - 32.0f, 0.0f) / 32.0f;
    if (palette == 0)
        return {high, high, step < 32.0f ? low : 1.0f};  // black, blue, white
    if (palette == 1)
        return {step < 32.0f ? low : 1.0f, high, 0.0f};  // black, red, yellow
    return {step < 32.0f ? low * 0.5f : 0.5f - high * 0.5f, high, step < 32.0f ? low * 0.333f : 0.333f};  // black, purple, green
}

GLuint MakeFaceTexture()
{
    std::vector<GLubyte> pixels(static_cast<size_t>(FACE_TEXTURE_WIDTH * FACE_TEXTURE_HEIGHT * 4));
    for (int palette = 0; palette < FACE_TEXTURE_HEIGHT; palette++) {
        for (int texel = 0; texel < FACE_TEXTURE_WIDTH; texel++) {
            float phase = (static_cast<float>(texel) + 0.5f) / FACE_TEXTURE_WIDTH;
            Colour colour = FacePaletteColour(std::min(palette, FACE_PALETTES - 1), 32.0f + 31.75f * std::sin(2.0f * PI * phase));
            GLubyte *pixel = &pixels[static_cast<size_t>((palette * FACE_TEXTURE_WIDTH + texel) * 4)];
            pixel[0] = static_cast<GLubyte>(255.0f * colour.red);
            pixel[1] = static_cast<GLubyte>(255.0f * colour.green);
            pixel[2] = static_cast<GLubyte>(255.0f * colour.blue);
            pixel[3] = 255;
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, FACE_TEXTURE_WIDTH, FACE_TEXTURE_HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return texture;
}

// The pattern's phase at its column and row, ticks into the flight, in turns.
float FacePhase(float column, float row, double ticks)
{
    float roll = static_cast<float>(std::fmod(ticks, 64.0));
    float shifted = column + 42.33f * std::sin(2.0f * PI * (row + roll) / 64.0f);
    return (4.0f * row + 127.0f * std::sin(2.0f * PI * shifted / 256.0f)) / 512.0f;
}

// --- Space

// The cube floats in deep space (scene/nebula_sky.hpp): the nebula's clouds are emission-coloured from the cube's
// palettes (violet, blue and orange), thickest along a tilted band across the sky, which drifts slowly.
const scene::NebulaLook SPACE = {
    xodk::math::Normalize(Vector3{0.35f, 0.9f, -0.25f}), {0.75f, 0.16f, 0.65f}, {0.18f, 0.3f, 1.0f}, {1.0f, 0.45f, 0.12f}, 0, 1.4f, 4.0f, 30.0f,
    true, nullptr,
};

// The nebula, drawn and compressed ahead by the preparation's worker (demo/preparation.hpp), made the sky box between
// two frames of the plasma once it is done; a start inside the cube's section waits for it.
bool prepared = false;
demo::preparation::Ticket nebulaTicket = 0;
// The pair textures' texels until they are textures, and the step that makes them and the glow's targets.
std::array<std::vector<GLubyte>, PALETTE_COUNT> pairTexels;
demo::preparation::Ticket texturesTicket = 0;
bool glowReady = false;
std::vector<render::CompressedTexels> nebulaBlocks;

// Makes the sky box of the nebula when the worker has drawn it, or (wait) once it has.
void UploadNebula(bool wait)
{
    if (!wait && !demo::preparation::IsFinished(nebulaTicket))
        return;
    demo::preparation::Finish(nebulaTicket);
    scene::UploadCompressedNebula(nebulaBlocks);
    nebulaBlocks = std::vector<render::CompressedTexels>();
}

// --- The cube

// The cube's corners and faces (VECT.C): each face's corners in the order the pattern's corners (column 64, row 4),
// (190, 4), (190, 60) and (64, 60) are pinned to them, and its palette.
constexpr float CUBE_HALF_SIDE = 125.0f;
constexpr Vector3 CUBE_CORNERS[8] = {{125, 125, 125},   {125, -125, 125},   {-125, -125, 125}, {-125, 125, 125},
                                     {125, 125, -125},  {125, -125, -125},  {-125, -125, -125}, {-125, 125, -125}};

struct CubeFace {
    int corners[4];
    int palette;
};

constexpr CubeFace CUBE_FACES[6] = {{{1, 2, 3, 0}, 0}, {{7, 6, 5, 4}, 0}, {{0, 4, 5, 1}, 1}, {{1, 5, 6, 2}, 2}, {{2, 6, 7, 3}, 1}, {{3, 7, 4, 0}, 2}};
// Each face is a grid over its whole side whose lines crowd towards the edges, where the grid bends round onto a box with
// rounded edges and corners (CORNER_RADIUS), so the edges catch the light: EDGE_STEPS lines turn through the rounding,
// MIDDLE_STEPS squares cross the flat.
constexpr float CORNER_RADIUS = 20.0f;
constexpr int EDGE_STEPS = 3;
constexpr int MIDDLE_STEPS = 16;
constexpr int FACE_STEPS = 2 * EDGE_STEPS + MIDDLE_STEPS;
// The 1993 view's vertical field: the screen's half height at distance 1.
constexpr float VIEW_HALF_HEIGHT = 0.472f;

// The remaster's flight about the 1993 path: the cube kept CUBE_PULL_BACK times as far away along its 1993 direction
// (so it fills a fraction of the screen), sweeping in wide arcs across and up and down the frame and in and out of the
// distance, coming close only on two brief passes, when it swings in to the middle; the arcs grow in as it arrives
// from below, so its entrance is the 1993 one.
constexpr float CUBE_PULL_BACK = 1.75f;
constexpr float CLOSE_PULL_BACK = 1.05f;
constexpr double CLOSE_PASS_SECONDS[2] = {9.0, 20.0};
constexpr double CLOSE_PASS_WIDTH = 1.1;  // seconds: the passes' spread either side of their middle

Vector3 FlightOf(Vector3 position, double ticks)
{
    double seconds = ticks / demo::VGA_HZ;
    float close = 0.0f;
    for (double middle : CLOSE_PASS_SECONDS) {
        double off = (seconds - middle) / CLOSE_PASS_WIDTH;
        close = std::max(close, static_cast<float>(std::exp(-off * off)));
    }
    auto time = static_cast<float>(seconds);
    float arcs = (1.0f - close) * std::clamp((time - 1.0f) / 3.0f, 0.0f, 1.0f);
    float pullBack = CUBE_PULL_BACK + (CLOSE_PULL_BACK - CUBE_PULL_BACK) * close;
    pullBack *= 1.0f + 0.12f * arcs * std::sin(time * 0.41f + 0.8f);
    Vector3 flown = position * pullBack;
    // Across and down as shares of the view's half width and half height at the cube's distance.
    float across = 0.55f * arcs * std::sin(time * 0.47f + 0.3f) + 0.12f * arcs * std::sin(time * 1.13f);
    float down = 0.35f * arcs * std::sin(time * 0.71f + 1.1f);
    flown.x += across * flown.z * VIEW_HALF_HEIGHT * SCREEN_WIDTH / SCREEN_HEIGHT;
    flown.y += down * flown.z * VIEW_HALF_HEIGHT;
    return flown;
}

// The camera turned right by turn (radians) about the eye: a point of the 1993 view's axes as it then sees it.
Vector3 TurnView(Vector3 point, float turn)
{
    float sine = std::sin(turn);
    float cosine = std::cos(turn);
    return {point.x * cosine - point.z * sine, point.y, point.x * sine + point.z * cosine};
}

// A vertex of the cube in eye space, its pattern's phase and palette row, and its light.
struct CubeVertex {
    float position[3];
    float normal[3];
    float pattern[2];
    GLubyte light[4];  // the diffuse light, and in alpha how much of the nebula the gloss reflects
    float highlight[3];
};

std::vector<CubeVertex> cubeVertices;  // this frame's cube
Vector3 cubeCentre = {0.0f, 0.0f, 1.0f};  // where the cube is, in the 1993 view's axes
Colour cubeGlow = {0.0f, 0.0f, 0.0f};      // the average colour its lit faces show the viewer
GLuint haloTexture = 0;                    // a soft round glow, the halo behind it
std::vector<GLushort> cubeIndices;      // its triangles
GLuint faceTexture = 0;                 // the three palettes over a turn of the pattern's sine
// Where the grid's lines lie across a face, 0 to 1: through the rounding at even turns of the edge, then evenly.
std::array<float, FACE_STEPS + 1> faceLines;

void MakeFaceLines()
{
    constexpr float flat = CUBE_HALF_SIDE - CORNER_RADIUS;
    for (int line = 0; line <= EDGE_STEPS; line++) {
        float turn = 0.25f * PI * (1.0f - static_cast<float>(line) / EDGE_STEPS);
        float position = -flat - CORNER_RADIUS * std::tan(turn);
        float share = (position + CUBE_HALF_SIDE) / (2.0f * CUBE_HALF_SIDE);
        faceLines[static_cast<size_t>(line)] = share;
        faceLines[static_cast<size_t>(FACE_STEPS - line)] = 1.0f - share;
    }
    float flatStart = faceLines[EDGE_STEPS];
    for (int line = 1; line < MIDDLE_STEPS; line++)
        faceLines[static_cast<size_t>(EDGE_STEPS + line)] = flatStart + (1.0f - 2.0f * flatStart) * static_cast<float>(line) / MIDDLE_STEPS;
}

// A point of the cube's surface (|largest coordinate| = CUBE_HALF_SIDE) moved onto the rounded box, and the box's normal
// there.
void RoundOnto(Vector3 point, Vector3 &rounded, Vector3 &normal)
{
    constexpr float flat = CUBE_HALF_SIDE - CORNER_RADIUS;
    Vector3 inner = {std::clamp(point.x, -flat, flat), std::clamp(point.y, -flat, flat), std::clamp(point.z, -flat, flat)};
    normal = xodk::math::Normalize(point - inner);
    rounded = inner + normal * CORNER_RADIUS;
}

// The cube at ticks into the flight, seen with the camera turned right by cameraTurn (radians), in the GL's eye space
// (the 1993 view's y and z turned around), every face wound counter-clockwise seen from outside so the GL culls those
// facing away.
void BuildCube(double ticks, float cameraTurn)
{
    cubeVertices.clear();
    cubeIndices.clear();
    CubePose pose = CubePoseAt(ticks);
    Turn turn = TurnOf(pose);
    Vector3 light = LightOf(pose);
    constexpr int width = FACE_STEPS + 1;
    // Each palette's middle colour, for the halo.
    constexpr Colour paletteMiddles[FACE_PALETTES] = {{0.45f, 0.5f, 1.0f}, {1.0f, 0.5f, 0.1f}, {0.3f, 0.75f, 0.35f}};
    Vector3 position = FlightOf(pose.position, ticks);
    cubeCentre = TurnView(position, cameraTurn);
    cubeGlow = {0.0f, 0.0f, 0.0f};
    float glowWeight = 0.0f;
    for (const CubeFace &face : CUBE_FACES) {
        Vector3 corners[4];
        Vector3 centre = {0.0f, 0.0f, 0.0f};
        for (int corner = 0; corner < 4; corner++) {
            corners[corner] = CUBE_CORNERS[face.corners[corner]];
            centre += corners[corner] * 0.25f;
        }
        bool outward = xodk::math::Dot(xodk::math::Cross(corners[1] - corners[0], corners[3] - corners[0]), centre) > 0.0f;
        auto first = static_cast<GLushort>(cubeVertices.size());
        for (int down = 0; down <= FACE_STEPS; down++) {
            float along = faceLines[static_cast<size_t>(down)];
            for (int across = 0; across <= FACE_STEPS; across++) {
                float share = faceLines[static_cast<size_t>(across)];
                Vector3 top = xodk::math::Lerp(corners[0], corners[1], share);
                Vector3 bottom = xodk::math::Lerp(corners[3], corners[2], share);
                Vector3 rounded;
                Vector3 objectNormal;
                RoundOnto(xodk::math::Lerp(top, bottom, along), rounded, objectNormal);
                Vector3 view = Apply(turn, rounded) + position;
                Vector3 normal = Apply(turn, objectNormal);
                // The 1993 shade: half the light at a right angle, none facing away (VECT.C's sort_faces).
                float shade = std::max(0.5f + 0.5f * xodk::math::Dot(normal, light), 0.0f);
                float diffuse = 0.03f + 0.85f * std::pow(shade, 1.6f);
                float seen = std::max(xodk::math::Dot(normal, xodk::math::Normalize(-view)), 0.0f);
                const Colour &middle = paletteMiddles[face.palette];
                cubeGlow.red += middle.red * diffuse * seen;
                cubeGlow.green += middle.green * diffuse * seen;
                cubeGlow.blue += middle.blue * diffuse * seen;
                glowWeight += seen;
                float gloss = std::min(0.9f * std::sqrt(shade), 1.0f);
                Vector3 halfway = xodk::math::Normalize(light + xodk::math::Normalize(-view));
                float facing = std::max(xodk::math::Dot(normal, halfway), 0.0f);
                float highlight = xodk::math::Dot(normal, light) > 0.0f ? 0.6f * std::pow(facing, 70.0f) : 0.0f;
                view = TurnView(view, cameraTurn);
                normal = TurnView(normal, cameraTurn);
                CubeVertex vertex{};
                vertex.position[0] = view.x;
                vertex.position[1] = -view.y;
                vertex.position[2] = -view.z;
                vertex.normal[0] = normal.x;
                vertex.normal[1] = -normal.y;
                vertex.normal[2] = -normal.z;
                vertex.pattern[0] = FacePhase(64.0f + 126.0f * share, 4.0f + 56.0f * along, ticks);
                vertex.pattern[1] = (static_cast<float>(face.palette) + 0.5f) / FACE_TEXTURE_HEIGHT;
                auto level = static_cast<GLubyte>(255.0f * diffuse);
                vertex.light[0] = level;
                vertex.light[1] = level;
                vertex.light[2] = level;
                vertex.light[3] = static_cast<GLubyte>(255.0f * gloss);
                vertex.highlight[0] = highlight;
                vertex.highlight[1] = highlight * 0.95f;
                vertex.highlight[2] = highlight * 0.88f;
                cubeVertices.push_back(vertex);
            }
        }
        for (int down = 0; down < FACE_STEPS; down++) {
            for (int across = 0; across < FACE_STEPS; across++) {
                auto corner = static_cast<GLushort>(first + down * width + across);
                auto right = static_cast<GLushort>(corner + 1);
                auto below = static_cast<GLushort>(corner + width);
                auto diagonal = static_cast<GLushort>(corner + width + 1);
                if (outward) {
                    const GLushort square[6] = {corner, right, diagonal, corner, diagonal, below};
                    cubeIndices.insert(cubeIndices.end(), square, square + 6);
                } else {
                    const GLushort square[6] = {corner, diagonal, right, corner, below, diagonal};
                    cubeIndices.insert(cubeIndices.end(), square, square + 6);
                }
            }
        }
    }
    if (glowWeight > 0.0f) {
        cubeGlow.red /= glowWeight;
        cubeGlow.green /= glowWeight;
        cubeGlow.blue /= glowWeight;
    }
}

// The combiners: the pattern times the light, plus the nebula times the gloss, plus the highlight.
void SetUpCubeCombiners()
{
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 1);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
}

// The 1993 view's field over the 16:9 screen.
void SetUpCubeView()
{
    constexpr double nearest = 10.0;
    double top = nearest * VIEW_HALF_HEIGHT;
    double right = top * SCREEN_WIDTH / SCREEN_HEIGHT;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-right, right, -top, top, nearest, 5000.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    // The rounded box is convex: culling the faces turned away leaves no overlaps to sort.
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
}

// The cube's faces, their gloss reflecting the nebula as the sky stands seconds into the flight with the camera turned
// right by cameraTurn.
void DrawCubeFaces(const std::vector<CubeVertex> &vertices, double seconds, float cameraTurn)
{
    if (vertices.empty())
        return;
    const CubeVertex *first = vertices.data();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, faceTexture);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_CUBE_MAP, scene::NebulaTexture());
    glEnable(GL_TEXTURE_CUBE_MAP);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    scene::UnturnNebulaSky(cameraTurn, seconds);
    glMatrixMode(GL_MODELVIEW);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glTexGeni(GL_R, GL_TEXTURE_GEN_MODE, GL_REFLECTION_MAP);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glEnable(GL_TEXTURE_GEN_R);
    SetUpCubeCombiners();
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(CubeVertex), first->position);
    glEnableClientState(GL_NORMAL_ARRAY);
    glNormalPointer(GL_FLOAT, sizeof(CubeVertex), first->normal);
    glEnableClientState(GL_COLOR_ARRAY);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(CubeVertex), first->light);
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glSecondaryColorPointer(3, GL_FLOAT, sizeof(CubeVertex), first->highlight);
    glClientActiveTexture(GL_TEXTURE0);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2, GL_FLOAT, sizeof(CubeVertex), first->pattern);
    glDrawRangeElements(GL_TRIANGLES, 0, static_cast<GLuint>(vertices.size() - 1), static_cast<GLsizei>(cubeIndices.size()), GL_UNSIGNED_SHORT,
                        cubeIndices.data());
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glActiveTexture(GL_TEXTURE1);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glDisable(GL_TEXTURE_CUBE_MAP);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
}

// --- The backdrop

// Space behind the cube, seconds into its flight, the camera turned right by cameraTurn, as bright as light (0 to 1).
void DrawSpace(double seconds, float cameraTurn, float light)
{
    if (!scene::NebulaReady())
        UploadNebula(true);
    if (light <= 0.0f)
        return;
    SetUpCubeView();
    glDisable(GL_CULL_FACE);
    scene::DrawNebulaSky(cameraTurn, seconds, light);
}

// A soft halo around the cube in the colours of its lit faces, HALO_REACH times its size and HALO_LIGHT bright, its
// light on the space around it.
constexpr float HALO_REACH = 2.6f;
constexpr float HALO_LIGHT = 0.3f;

void DrawHalo()
{
    render::BeginScreenSpace();
    glShadeModel(GL_SMOOTH);
    glEnable(GL_BLEND);
    // Where the cube's centre is on the screen.
    if (cubeCentre.z > 1.0f) {
        float halfHeight = SCREEN_HEIGHT / 2.0f;
        float x = SCREEN_WIDTH / 2.0f + cubeCentre.x / cubeCentre.z / (VIEW_HALF_HEIGHT * SCREEN_WIDTH / SCREEN_HEIGHT) * SCREEN_WIDTH / 2.0f;
        float y = halfHeight + cubeCentre.y / cubeCentre.z / VIEW_HALF_HEIGHT * halfHeight;
        float radius = HALO_REACH * 1.7f * CUBE_HALF_SIDE / cubeCentre.z / VIEW_HALF_HEIGHT * halfHeight;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, haloTexture);
        glEnable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glColor4f(cubeGlow.red * HALO_LIGHT, cubeGlow.green * HALO_LIGHT, cubeGlow.blue * HALO_LIGHT, 1.0f);
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 0.0f);
        glVertex2f(x - radius, y - radius);
        glTexCoord2f(1.0f, 0.0f);
        glVertex2f(x + radius, y - radius);
        glTexCoord2f(1.0f, 1.0f);
        glVertex2f(x + radius, y + radius);
        glTexCoord2f(0.0f, 1.0f);
        glVertex2f(x - radius, y + radius);
        glEnd();
        glDisable(GL_TEXTURE_2D);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
}

// Space fades out over this many seconds before the part ends, as the camera turns away toward MINVBALL's dark floor.
constexpr double SPACE_FADE_SECONDS = 3.0;

// The cube seconds into the part (length seconds long), the camera turned right by cameraTurn (radians).
void DrawCube(double seconds, double length, float cameraTurn)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    double flight = seconds - CUBE_START;
    BuildCube(TicksBetween(CUBE_START, seconds), cameraTurn);
    render::halo::BeginSource();
    SetUpCubeView();
    DrawCubeFaces(cubeVertices, flight, cameraTurn);
    render::halo::EndSource();
    float spaceLight = std::clamp(static_cast<float>((length - seconds) / SPACE_FADE_SECONDS), 0.0f, 1.0f);
    DrawSpace(flight, cameraTurn, spaceLight * spaceLight * (3.0f - 2.0f * spaceLight));
    DrawHalo();
    SetUpCubeView();
    DrawCubeFaces(cubeVertices, flight, cameraTurn);
    glDisable(GL_CULL_FACE);
    render::halo::AddToScreen(0.75f, 0.55f);
}

}  // namespace

namespace parts {

void PreparePlasma()
{
    if (prepared)
        return;
    prepared = true;
    // The waves and the pair textures' texels on the worker, the textures and the glow's targets between frames.
    demo::preparation::RunInBackground([] {
        colourWave = SampleWave(63.5f, COLOUR_WAVE);
        wideWarp = SampleWave(1023.5f, WIDE_WARP);
        narrowWarp = SampleWave(511.5f, NARROW_WARP);
        for (int palette = 0; palette < PALETTE_COUNT; palette++)
            pairTexels[static_cast<size_t>(palette)] = MakePairTexels(palette);
    });
    demo::preparation::RunBetweenFrames([] {
        for (int palette = 0; palette < PALETTE_COUNT; palette++) {
            pairTextures[palette] = UploadPairTexture(pairTexels[static_cast<size_t>(palette)]);
            pairTexels[static_cast<size_t>(palette)] = std::vector<GLubyte>();
        }
        faceTexture = MakeFaceTexture();
    });
    texturesTicket = demo::preparation::RunBetweenFrames([] {
        glowReady = render::halo::Create();
    });
    nebulaTicket = demo::preparation::RunInBackground([] {
        std::vector<uint8_t> texels;
        scene::MakeNebulaTexels(SPACE, texels);
        nebulaBlocks = scene::CompressNebulaTexels(texels);
    });
}

void StartPlasma()
{
    PreparePlasma();
    demo::preparation::Finish(texturesTicket);
    if (!glowReady)
        xodk::debug::output::Print("plasma: no glow\n");
    MakePlasmaStrip();
    MakeFaceLines();
    scene::StartNebulaSky(SPACE);
    haloTexture = render::MakeSoftDotTexture(64);
}

void DrawPlasmaPart(const demo::PartTime &time)
{
    if (time.seconds < CUBE_START) {
        DrawPlasma(time.seconds);
        if (!scene::NebulaReady())
            UploadNebula(false);
        return;
    }
    // The first half of the camera's swing round to MINVBALL's balls ends with the part.
    double turnStart = time.length - scene::TURN_SECONDS / 2.0;
    DrawCube(time.seconds, time.length, scene::TurnBetweenParts(time.seconds - turnStart));
}

void StopPlasma()
{
    demo::preparation::Finish(nebulaTicket);
    nebulaBlocks = std::vector<render::CompressedTexels>();
    prepared = false;
    glDeleteTextures(PALETTE_COUNT, pairTextures);
    for (GLuint &texture : pairTextures)
        texture = 0;
    glDeleteTextures(1, &faceTexture);
    scene::StopNebulaSky();
    glDeleteTextures(1, &haloTexture);
    haloTexture = 0;
    faceTexture = 0;
    render::halo::Destroy();
    glowReady = false;
    for (std::vector<PlasmaVertex> &grid : plasmaGrids)
        grid = std::vector<PlasmaVertex>();
    glDeleteBuffers(static_cast<GLsizei>(plasmaBuffers.size()), plasmaBuffers.data());
    plasmaBuffers = {};
    plasmaGridPalettes = {-1, -1};
    cubeVertices.clear();
}

}  // namespace parts
