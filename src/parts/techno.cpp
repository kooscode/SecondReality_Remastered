// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// TECHNO remastered. The 1993 part (PSI's TECHNO/KOE.C, KOEA.ASM, KOEB.ASM; the port's techno.cpp) runs in five acts,
// each kept here at its second of the soundtrack:
//
// - Rings: thin rings of a zone plate (rings closer together outward) flow out of the centre, fade in and burn to
//   white. Here they fade in out of the white TUNNELI ends on, cyan and violet in turn, with a nearer and a farther
//   layer of them for depth, pulsing on the music's beat, glowing on through a bright haze, then flashing to white for
//   the moiré to fade in out of. The 1993 part lit one of the eight colours its rings cycled through, and faded the
//   palette to white.
// - Moiré: two ring patterns slide over each other on Lissajous paths, the second's lines rippling sideways more and more:
//   where the second's rings are set the first's colours run up, elsewhere down, cycling one step a frame, so the two
//   interfere. Here the first pattern is a 1024 x 1024 paletted texture (EXT_paletted_texture) drawn twice with two
//   palettes rewritten every frame, as the 1993 part rewrote its VGA palette, mixed per pixel by the second pattern
//   in NV_register_combiners, under a vignette and a glow.
// - Panels: the screen flashes white, then on four beats its four columns fall away, each with a flash. The 1993
//   columns were a flat pale blue grey; here each is a sheet of glowing coloured glass (cyan, magenta, amber, green)
//   with the moiré seen through it, and from the first beat they shatter one after another with a flash and a
//   shockwave, blasting tumbling shards across the screen and towards the viewer that gravity then pulls down, each
//   starting when the one before is three quarters gone, all gone by the bars.
// - Bars: 21 rotating bars whose spacing bounces, spin faster and faster, then circle and slide off. Here, instead of
//   sliding off to a black screen, they turn on until the troll's picture slides in and pushes them out. The 1993 part kept
//   the last four frames' bars in the VGA's four bit planes, lit by how many covered a pixel, flashing on every beat.
//   Here the four frames' bars add up into a target that a palette lights (NV_texture_shader's dependent read) from
//   lavender to pink, with a glass highlight along each bar and a short chromatic flash on the beats.
// - The troll slides in from the right, slams to a stop with a shake and a flash, and holds; here the remastered
//   picture as a scene of depth layers (troll_scene.cpp): it slides in with a motion blur, lands with a light burst
//   behind it, a shockwave, a zoom blur, a jolt of the camera and snow kicked up, then holds in a growing snowstorm
//   under the stars and an aurora, the camera drifting slowly in. PANICEND switches it off (panic_end.cpp).

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "parts/troll_scene.hpp"
#include "render/afterglow.hpp"
#include "render/text.hpp"
#include "render/vertex_batch.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr double TAU = 2.0 * std::numbers::pi;

// Whether the afterglow's targets were made (the troll's landing flash is added in its pass then).
bool glowReady = false;

// --- The 1993 script: seconds since the part began, measured on the 1993 demo (the port's headless build)

constexpr double RINGS_START = 0.245;
constexpr double MOIRE_START = 3.924;
constexpr double MOIRE_END = 18.035;   // the moiré flashes to white over four frames
constexpr std::array PANEL_DROPS = {18.878, 19.391, 19.847, 20.318};
constexpr double BARS_START = 20.775;  // the bars' tick 0
constexpr double DOIT2_TICK = 420.0;   // the bars' second and third acts start at these ticks
constexpr double DOIT3_TICK = 1260.0;
constexpr double BARS_END = 48.726;
constexpr double TROLL_SLIDE_START = 49.452;
constexpr double TROLL_IMPACT = 50.196;

// The beats the bars flash on (every eighth row of the music).
constexpr std::array BAR_FLASHES = {
    20.775, 21.189, 21.659, 22.116, 22.572, 23.043, 23.500, 23.957, 24.427, 24.884, 25.340, 25.811, 26.268, 26.725, 27.195, 27.652,
    28.108, 28.579, 29.036, 29.493, 29.963, 30.420, 30.877, 31.347, 31.804, 32.275, 32.731, 33.188, 33.659, 34.115, 34.572, 35.043,
    35.500, 35.956, 36.427, 36.883, 37.340, 37.811, 38.268, 38.724, 39.195, 39.652, 40.108, 40.579, 41.036, 41.492, 41.963, 42.420,
    42.876, 43.347, 43.804, 44.260, 44.731, 45.188, 45.659, 46.115, 46.572, 47.042, 47.499, 47.956, 48.427,
};

// Ticks (the 1993 part's 70 Hz frames) since a time in the part.
double TicksSince(double seconds, double since)
{
    return (seconds - since) * demo::VGA_HZ;
}

// The 1993 part's sine table read at a fractional index (1024 to a turn, 255 high).
float Sine1024(double index)
{
    return static_cast<float>(255.0 * std::sin(TAU * index / 1024.0));
}

void DrawRectangle(float left, float top, float right, float bottom)
{
    glVertex2f(left, top);
    glVertex2f(right, top);
    glVertex2f(right, bottom);
    glVertex2f(left, bottom);
}

// A colour over the whole screen, blended as set by the caller.
void FillScreen(float red, float green, float blue, float alpha)
{
    glDisable(GL_TEXTURE_2D);
    glColor4f(red, green, blue, alpha);
    glBegin(GL_QUADS);
    DrawRectangle(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT);
    glEnd();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// --- The ring textures

// The ring patterns' textures cover 2 x RING_REACH of the 1993 screen's pixels each way around their centre; a 1993
// pixel is RING_SCALE pixels here, so the 1280 x 720 screen shows 427 x 240 of them (the 1993 screen showed 320 x 200).
constexpr int RING_TEXTURE_SIZE = 1024;
constexpr float RING_REACH = 341.33f;
constexpr float RING_SCALE = 3.0f;

// The zone plate (TECH_CIRCLE.BIN's eight-colour rings): the ring index, in eighths of a ring, at radius r in 1993
// pixels; fitted to the 1993 picture, whose rings narrow from 26 pixels at the centre to 9 at its edge.
float ZonePlateIndex(float radius)
{
    return 0.302f * radius + 0.00106f * radius * radius;
}

// A square texture of RING_TEXTURE_SIZE texels a side, symmetric about its middle both ways: value gives a texel of
// its top left quarter from its offset (dx, dy) from the middle, in 1993 pixels, and the other quarters mirror it.
template <typename Value>
std::vector<uint8_t> MakeSymmetricTexels(Value value)
{
    constexpr int HALF = RING_TEXTURE_SIZE / 2;
    std::vector<uint8_t> texels(static_cast<size_t>(RING_TEXTURE_SIZE * RING_TEXTURE_SIZE));
    float texel = 2.0f * RING_REACH / RING_TEXTURE_SIZE;
    for (int y = 0; y < HALF; y++) {
        float dy = (static_cast<float>(y) + 0.5f) * texel - RING_REACH;
        for (int x = 0; x < HALF; x++) {
            float dx = (static_cast<float>(x) + 0.5f) * texel - RING_REACH;
            uint8_t texelValue = value(dx, dy, texel);
            int mirrorX = RING_TEXTURE_SIZE - 1 - x;
            int mirrorY = RING_TEXTURE_SIZE - 1 - y;
            texels[static_cast<size_t>(y * RING_TEXTURE_SIZE + x)] = texelValue;
            texels[static_cast<size_t>(y * RING_TEXTURE_SIZE + mirrorX)] = texelValue;
            texels[static_cast<size_t>(mirrorY * RING_TEXTURE_SIZE + x)] = texelValue;
            texels[static_cast<size_t>(mirrorY * RING_TEXTURE_SIZE + mirrorX)] = texelValue;
        }
    }
    return texels;
}

// The texture's index for a texel: where in its ring (0 to 255) the zone plate is.
std::vector<uint8_t> MakeZonePlateIndices()
{
    return MakeSymmetricTexels([](float dx, float dy, float) {
        float rings = ZonePlateIndex(std::sqrt(dx * dx + dy * dy)) / 8.0f;
        return static_cast<uint8_t>(static_cast<int>((rings - std::floor(rings)) * 256.0f) & 255);
    });
}

// The second pattern (TECH_CIRCLE2.BIN): rings 24 pixels apart, set for their first 12 from radius 11; the edges
// smoothed over a texel.
std::vector<uint8_t> MakeLineRings()
{
    return MakeSymmetricTexels([](float dx, float dy, float texel) {
        float place = (std::sqrt(dx * dx + dy * dy) - 11.0f) / 24.0f;
        place -= std::floor(place);
        // The distance to the nearest edge in pixels, positive inside a set ring.
        float inside = place < 0.5f ? std::min(place, 0.5f - place) * 24.0f : -std::min(place - 0.5f, 1.0f - place) * 24.0f;
        float cover = std::clamp(0.5f + inside / texel, 0.0f, 1.0f);
        return static_cast<uint8_t>(cover * 255.0f);
    });
}

// A dark rim: 1 in the middle of the screen, falling to 0.35 in the corners.
std::vector<uint8_t> MakeVignette()
{
    constexpr int SIZE = 64;
    std::vector<uint8_t> texels(SIZE * SIZE);
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float dx = (static_cast<float>(x) + 0.5f) / SIZE * 2.0f - 1.0f;
            float dy = (static_cast<float>(y) + 0.5f) / SIZE * 2.0f - 1.0f;
            float distance = std::sqrt(dx * dx * 0.8f + dy * dy * 0.6f);
            float level = 1.0f - 0.65f * std::clamp((distance - 0.35f) / 0.75f, 0.0f, 1.0f);
            texels[static_cast<size_t>(y * SIZE + x)] = static_cast<uint8_t>(level * level * 255.0f);
        }
    }
    return texels;
}

GLuint MakeTexture(int size, GLenum internalFormat, GLenum format, const std::vector<uint8_t> &texels, GLenum wrap)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, size, size, 0, format, GL_UNSIGNED_BYTE, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return texture;
}

// The zone plate twice (one palette each: where the second pattern is clear, and where it is set), the second
// pattern, and the vignette.
std::array<GLuint, 2> zonePlates = {};
GLuint lineRings = 0;
GLuint vignette = 0;
// Their texels, worked out by the preparation (demo/preparation.hpp) until they are textures.
std::vector<uint8_t> zonePlateTexels;
std::vector<uint8_t> lineRingTexels;
std::vector<uint8_t> vignetteTexels;

void MakeRingTexels()
{
    zonePlateTexels = MakeZonePlateIndices();
    lineRingTexels = MakeLineRings();
    vignetteTexels = MakeVignette();
}

void MakeRingTextures()
{
    const std::vector<uint8_t> &indices = zonePlateTexels;
    std::vector<uint8_t> blackPalette(256 * 4, 0);
    for (GLuint &zonePlate : zonePlates) {
        glGenTextures(1, &zonePlate);
        glBindTexture(GL_TEXTURE_2D, zonePlate);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glColorTableEXT(GL_TEXTURE_2D, GL_RGBA8, 256, GL_RGBA, GL_UNSIGNED_BYTE, blackPalette.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_COLOR_INDEX8_EXT, RING_TEXTURE_SIZE, RING_TEXTURE_SIZE, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, indices.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
    lineRings = MakeTexture(RING_TEXTURE_SIZE, GL_LUMINANCE8, GL_LUMINANCE, lineRingTexels, GL_CLAMP_TO_EDGE);
    vignette = MakeTexture(64, GL_LUMINANCE8, GL_LUMINANCE, vignetteTexels, GL_CLAMP_TO_EDGE);
    zonePlateTexels = std::vector<uint8_t>();
    lineRingTexels = std::vector<uint8_t>();
    vignetteTexels = std::vector<uint8_t>();
}

void FreeRingTextures()
{
    glDeleteTextures(2, zonePlates.data());
    glDeleteTextures(1, &lineRings);
    glDeleteTextures(1, &vignette);
    zonePlates = {};
    lineRings = 0;
    vignette = 0;
}

// --- The palettes

// A colour, 0 to 1 a channel.
struct Colour {
    float red;
    float green;
    float blue;
};

Colour Mix(Colour from, Colour to, float share)
{
    return Colour{from.red + (to.red - from.red) * share, from.green + (to.green - from.green) * share, from.blue + (to.blue - from.blue) * share};
}

// A colour along a ramp of three: dark at 0, middle at 0.6, light at 1.
Colour Ramp(Colour dark, Colour middle, Colour light, float level)
{
    if (level < 0.6f)
        return Mix(dark, middle, level / 0.6f);
    return Mix(middle, light, (level - 0.6f) / 0.4f);
}

using Palette = std::array<uint8_t, 256 * 4>;

void Store(Palette &palette, int entry, Colour colour)
{
    uint8_t *texel = &palette[static_cast<size_t>(entry * 4)];
    texel[0] = static_cast<uint8_t>(std::clamp(colour.red, 0.0f, 1.0f) * 255.0f);
    texel[1] = static_cast<uint8_t>(std::clamp(colour.green, 0.0f, 1.0f) * 255.0f);
    texel[2] = static_cast<uint8_t>(std::clamp(colour.blue, 0.0f, 1.0f) * 255.0f);
    texel[3] = 255;
}

void UploadPalette(GLuint texture, const Palette &palette)
{
    glBindTexture(GL_TEXTURE_2D, texture);
    glColorTableEXT(GL_TEXTURE_2D, GL_RGBA8, 256, GL_RGBA, GL_UNSIGNED_BYTE, palette.data());
}

// Where in its eight-step cycle (0 to 1) palette entry sits after ticks: the 1993 part moved its colours one step a
// frame, so the rings run outward.
float CyclePlace(int entry, double ticks)
{
    double place = entry / 256.0 - ticks / 8.0;
    return static_cast<float>(place - std::floor(place));
}

// The rings act's fader at ticks since it began: the 1993 palette fader rose 2 a frame to 512, scaling the colours up
// to 256 and adding to them past it, so the rings faded in over 128 frames and burnt to white by frame 160.
double RingsFader(double ticks)
{
    return std::clamp(2.0 * ticks, 0.0, 512.0);
}

// The white the fader adds over the whole screen, 0 to 1.
float RingsWhite(double ticks)
{
    return static_cast<float>(std::clamp((RingsFader(ticks) - 256.0) / 63.0, 0.0, 1.0));
}

// The rings act's palettes: one lit step of the eight, with a white core, faded in and brightened by pulse (0 to 1, the
// beat): cyan in the first, where the second pattern is clear, violet in the second, where it is set, so neighbouring
// rings alternate; haze is white added to every colour (in the palettes rather than a pass over the screen).
void SetRingsPalettes(double ticks, float pulse, float haze)
{
    float scale = static_cast<float>(std::min(RingsFader(ticks), 256.0) / 256.0) * (1.0f + 0.45f * pulse);
    Palette palette;
    Palette violet;
    for (int entry = 0; entry < 256; entry++) {
        float place = CyclePlace(entry, ticks);
        // The lit step, centred on its 16th of the cycle, soft on both sides.
        float distance = std::fabs(place - 1.0f / 16.0f);
        distance = std::min(distance, 1.0f - distance);
        float lit = std::exp(-distance * distance / (0.045f * 0.045f));
        float core = std::exp(-distance * distance / (0.018f * 0.018f));
        Colour colour{0.05f * lit + 0.6f * core, 0.55f * lit + 0.4f * core, 0.8f * lit + 0.2f * core};
        Colour second{0.55f * lit + 0.55f * core, 0.12f * lit + 0.45f * core, 0.85f * lit + 0.3f * core};
        Store(palette, entry, Colour{colour.red * scale + haze, colour.green * scale + haze, colour.blue * scale + haze});
        Store(violet, entry, Colour{second.red * scale + haze, second.green * scale + haze, second.blue * scale + haze});
    }
    UploadPalette(zonePlates[0], palette);
    UploadPalette(zonePlates[1], violet);
}

// The moiré act's two palettes. Where the second pattern is clear the 1993 colours ran down a step at a time (60 to 0
// of 63, then back through 30); where it is set, up (0 to 60, then back through 30). Here the first runs through
// magenta to a pink white, the second through violet blue to an ice white, and the hues drift slowly.
void SetMoirePalettes(double ticks, double seconds)
{
    float drift = static_cast<float>(0.5 + 0.5 * std::sin(seconds * 0.45));
    Colour downDark{0.03f, 0.0f, 0.05f};
    Colour downMiddle = Mix(Colour{0.78f, 0.12f, 0.55f}, Colour{0.85f, 0.25f, 0.35f}, drift);
    Colour downLight{1.0f, 0.88f, 0.97f};
    Colour upDark{0.0f, 0.0f, 0.06f};
    Colour upMiddle = Mix(Colour{0.32f, 0.22f, 0.92f}, Colour{0.15f, 0.45f, 0.95f}, drift);
    Colour upLight{0.82f, 0.95f, 1.0f};
    Palette down;
    Palette up;
    for (int entry = 0; entry < 256; entry++) {
        float place = CyclePlace(entry, ticks);
        float shifted = place - 1.0f / 8.0f;
        shifted -= std::floor(shifted);
        float downLevel = shifted < 0.875f ? 1.0f - shifted / 0.875f : (shifted - 0.875f) / 0.125f;
        float upLevel = place < 0.75f ? place / 0.75f : 1.0f - (place - 0.75f) / 0.25f;
        Store(down, entry, Ramp(downDark, downMiddle, downLight, std::pow(downLevel, 1.3f)));
        Store(up, entry, Ramp(upDark, upMiddle, upLight, std::pow(upLevel, 1.3f)));
    }
    UploadPalette(zonePlates[0], down);
    UploadPalette(zonePlates[1], up);
}

// --- Drawing the rings

// Where the two patterns' centres are, against the screen's centre in 1993 pixels, and how far each line of the
// second ripples sideways.
struct RingPlacement {
    float firstX;
    float firstY;
    float secondX;
    float secondY;
    double rippleTicks;  // the ripple's phase in frames
    float ripplePower;   // 0 to 1
};

// The moiré act at ticks since it began: the 1993 screen start circled 5/1024 of a turn a frame, the second pattern
// 7/1024 from 211; after five seconds the ripple's strength rose by a fifteenth every 16 frames.
RingPlacement MoirePlacement(double ticks)
{
    double firstTurn = 5.0 * ticks;
    double secondTurn = 211.0 + 7.0 * ticks;
    float power = static_cast<float>(std::clamp((ticks - 350.0) / 16.0, 0.0, 15.0) / 15.0);
    return RingPlacement{Sine1024(firstTurn) / 4.0f, Sine1024(firstTurn + 256.0) / 4.0f, Sine1024(secondTurn) / 4.0f,
                         Sine1024(secondTurn + 256.0) / 4.0f, ticks, power};
}

// Texture coordinates of a pattern at offset (x, y) 1993 pixels from its centre.
float RingCoordinate(float offset)
{
    return 0.5f + offset / (2.0f * RING_REACH);
}

// One combiner stage: spare0 = first palette x (1 - second pattern) + second palette x second pattern; the final
// combiner multiplies by the vignette.
void BeginRingCombiners()
{
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 1);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_TEXTURE2_ARB, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_TEXTURE2_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_TEXTURE3_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    const std::array<GLuint, 4> textures = {zonePlates[0], zonePlates[1], lineRings, vignette};
    for (int unit = 0; unit < 4; unit++) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, textures[static_cast<size_t>(unit)]);
        glEnable(GL_TEXTURE_2D);
    }
}

void EndRingCombiners()
{
    for (int unit = 3; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glDisable(GL_TEXTURE_2D);
    }
    glDisable(GL_REGISTER_COMBINERS_NV);
}

// The screen in bands RING_BAND pixels tall, so each band's edge can move the second pattern sideways.
constexpr int RING_BAND = 8;

// The rings' strip of bands over the screen, the combiners set by the caller.
void DrawRingStrip(const RingPlacement &placement)
{
    glBegin(GL_QUAD_STRIP);
    for (int y = 0; y <= static_cast<int>(SCREEN_HEIGHT); y += RING_BAND) {
        float screenY = static_cast<float>(y);
        float rowY = (screenY - SCREEN_HEIGHT / 2.0f) / RING_SCALE;
        // The 1993 ripple: line n of the screen moved sideways by sin(7 a frame + 9 a line) / 8 of the sine's 255.
        double line = 100.0 + rowY;
        float ripple = Sine1024(7.0 * placement.rippleTicks + 9.0 * (line + 1.0)) / 8.0f * placement.ripplePower;
        for (int side = 0; side < 2; side++) {
            float screenX = side == 0 ? 0.0f : SCREEN_WIDTH;
            float rowX = (screenX - SCREEN_WIDTH / 2.0f) / RING_SCALE;
            float firstS = RingCoordinate(rowX + placement.firstX);
            float firstT = RingCoordinate(rowY + placement.firstY);
            glMultiTexCoord2f(GL_TEXTURE0, firstS, firstT);
            glMultiTexCoord2f(GL_TEXTURE1, firstS, firstT);
            glMultiTexCoord2f(GL_TEXTURE2, RingCoordinate(rowX + placement.secondX + ripple), RingCoordinate(rowY + placement.secondY));
            glMultiTexCoord2f(GL_TEXTURE3, screenX / SCREEN_WIDTH, screenY / SCREEN_HEIGHT);
            glVertex2f(screenX, screenY);
        }
    }
    glEnd();
}

void DrawRings(const RingPlacement &placement)
{
    BeginRingCombiners();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    DrawRingStrip(placement);
    EndRingCombiners();
}

// --- The panels

// The panels' glass: a colour each, from the left.
constexpr std::array<Colour, 4> GLASS_COLOURS = {Colour{0.3f, 0.9f, 1.0f}, Colour{1.0f, 0.32f, 0.8f}, Colour{1.0f, 0.68f, 0.22f},
                                                 Colour{0.38f, 1.0f, 0.52f}};
constexpr float PANEL_WIDTH = SCREEN_WIDTH / 4.0f;

// The shattering: the first panel on the 1993 first beat, each blasting apart and falling for COLLAPSE_SECONDS, the next starting when the one
// before is three quarters through, the last done just before the bars start.
constexpr double FIRST_SHATTER = PANEL_DROPS[0];
constexpr double COLLAPSE_SECONDS = (BARS_START - 0.02 - FIRST_SHATTER) / 3.25;
constexpr double SHATTER_STAGGER = 0.75 * COLLAPSE_SECONDS;

// When panel column starts to shatter.
double ShatterStart(size_t column)
{
    return FIRST_SHATTER + SHATTER_STAGGER * static_cast<double>(column);
}

// A number 0 to 1 fixed by item and which: a shard's jitter, spin and scatter.
float ShardRandom(int item, int which)
{
    uint32_t value = static_cast<uint32_t>(item) * 2654435761u + static_cast<uint32_t>(which) * 40503u + 977u;
    value ^= value >> 15;
    value *= 2246822519u;
    value ^= value >> 13;
    return static_cast<float>(value & 0xFFFF) / 65535.0f;
}

// A panel's fracture: a grid of points over it, jittered, each cell split into two triangles along an alternating
// diagonal: the shards, in the panel's own pixels (0 to PANEL_WIDTH across, 0 to the screen's height down).
constexpr int FRACTURE_COLUMNS = 4;
constexpr int FRACTURE_ROWS = 10;
constexpr int SHARDS = FRACTURE_COLUMNS * FRACTURE_ROWS * 2;

struct Shard {
    std::array<std::array<float, 2>, 3> corners;  // in the panel's pixels
    std::array<float, 2> centre;
    std::array<float, 3> axis;      // the axis it tumbles about, of length 1
    float spin;                     // radians a second
    std::array<float, 3> velocity;  // the blast's, pixels a second: across, down, towards the viewer
    float delay;                    // seconds after the panel's start it breaks loose
};

std::array<std::array<Shard, SHARDS>, 4> shards;

void MakeShards()
{
    for (size_t column = 0; column < shards.size(); column++) {
        std::array<std::array<std::array<float, 2>, FRACTURE_COLUMNS + 1>, FRACTURE_ROWS + 1> points;
        for (int row = 0; row <= FRACTURE_ROWS; row++) {
            for (int across = 0; across <= FRACTURE_COLUMNS; across++) {
                int id = static_cast<int>(column) * 1000 + row * 10 + across;
                float x = PANEL_WIDTH * static_cast<float>(across) / FRACTURE_COLUMNS;
                float y = SCREEN_HEIGHT * static_cast<float>(row) / FRACTURE_ROWS;
                // The panel's outline stays straight: only inner points move, up to 0.45 of a cell, so shards come
                // large and small.
                if (across > 0 && across < FRACTURE_COLUMNS)
                    x += (ShardRandom(id, 1) - 0.5f) * 0.9f * PANEL_WIDTH / FRACTURE_COLUMNS;
                if (row > 0 && row < FRACTURE_ROWS)
                    y += (ShardRandom(id, 2) - 0.5f) * 0.9f * SCREEN_HEIGHT / FRACTURE_ROWS;
                points[static_cast<size_t>(row)][static_cast<size_t>(across)] = {x, y};
            }
        }
        size_t next = 0;
        for (size_t row = 0; row < FRACTURE_ROWS; row++) {
            for (size_t across = 0; across < FRACTURE_COLUMNS; across++) {
                const auto &topLeft = points[row][across];
                const auto &topRight = points[row][across + 1];
                const auto &bottomLeft = points[row + 1][across];
                const auto &bottomRight = points[row + 1][across + 1];
                bool flip = (row + across) % 2 == 1;
                using Triangle = std::array<std::array<float, 2>, 3>;
                const std::array<Triangle, 2> halves = {flip ? Triangle{topLeft, topRight, bottomLeft} : Triangle{topLeft, topRight, bottomRight},
                                                        flip ? Triangle{topRight, bottomRight, bottomLeft} : Triangle{topLeft, bottomRight, bottomLeft}};
                for (const auto &half : halves) {
                    Shard &shard = shards[column][next];
                    int id = static_cast<int>(column) * 1000 + static_cast<int>(next);
                    shard.corners = half;
                    shard.centre = {(half[0][0] + half[1][0] + half[2][0]) / 3.0f, (half[0][1] + half[1][1] + half[2][1]) / 3.0f};
                    float ax = ShardRandom(id, 3) - 0.5f;
                    float ay = ShardRandom(id, 4) - 0.5f;
                    float az = 0.3f * (ShardRandom(id, 5) - 0.5f);
                    float length = std::max(std::sqrt(ax * ax + ay * ay + az * az), 0.01f);
                    shard.axis = {ax / length, ay / length, az / length};
                    shard.spin = (8.0f + 16.0f * ShardRandom(id, 6)) * (ShardRandom(id, 7) < 0.5f ? -1.0f : 1.0f);
                    // The blast: out from the panel's middle in every direction, across the whole screen, many towards
                    // the viewer.
                    float outX = shard.centre[0] - PANEL_WIDTH / 2.0f + (ShardRandom(id, 8) - 0.5f) * PANEL_WIDTH;
                    float outY = shard.centre[1] - SCREEN_HEIGHT / 2.0f + (ShardRandom(id, 10) - 0.5f) * 200.0f;
                    float outLength = std::max(std::sqrt(outX * outX + outY * outY), 1.0f);
                    float speed = 1100.0f + 2300.0f * ShardRandom(id, 11);
                    shard.velocity = {outX / outLength * speed, outY / outLength * speed * 0.7f - 250.0f, (ShardRandom(id, 12) - 0.15f) * 2200.0f};
                    // The break runs out from the panel's middle in a few hundredths of a second.
                    shard.delay = 0.05f * std::min(outLength / 360.0f, 1.0f) + 0.015f * ShardRandom(id, 9);
                    next++;
                }
            }
        }
    }
}

// The moiré's texture coordinates at a point of the screen as the rings draw it there (DrawRings), on units 0 to 2.
void SetRingCoordinates(const RingPlacement &placement, float x, float y)
{
    float rowY = (y - SCREEN_HEIGHT / 2.0f) / RING_SCALE;
    double line = 100.0 + rowY;
    float ripple = Sine1024(7.0 * placement.rippleTicks + 9.0 * (line + 1.0)) / 8.0f * placement.ripplePower;
    float rowX = (x - SCREEN_WIDTH / 2.0f) / RING_SCALE;
    float firstS = RingCoordinate(rowX + placement.firstX);
    float firstT = RingCoordinate(rowY + placement.firstY);
    glMultiTexCoord2f(GL_TEXTURE0, firstS, firstT);
    glMultiTexCoord2f(GL_TEXTURE1, firstS, firstT);
    glMultiTexCoord2f(GL_TEXTURE2, RingCoordinate(rowX + placement.secondX + ripple), RingCoordinate(rowY + placement.secondY));
}

// The rings' combiners (BeginRingCombiners) with the final colour times the vertex colour too: the glass's tint and
// light; added to the screen.
void BeginGlassRings()
{
    BeginRingCombiners();
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_TEXTURE3_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_E_TIMES_F_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
}

void EndGlassRings()
{
    glDisable(GL_BLEND);
    EndRingCombiners();
}

// Behind the panels: a deep violet dusk, lighter at the bottom.
void DrawPanelBackdrop()
{
    glDisable(GL_TEXTURE_2D);
    glBegin(GL_QUADS);
    glColor4f(0.01f, 0.0f, 0.03f, 1.0f);
    glVertex2f(0.0f, 0.0f);
    glVertex2f(SCREEN_WIDTH, 0.0f);
    glColor4f(0.06f, 0.02f, 0.1f, 1.0f);
    glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT);
    glVertex2f(0.0f, SCREEN_HEIGHT);
    glEnd();
}

// The white the moiré ends on, fading off the glass before the first beat.
float PanelWhite(double seconds)
{
    return static_cast<float>(1.0 - std::clamp((seconds - MOIRE_END - 4.0 / demo::VGA_HZ) / 0.35, 0.0, 1.0));
}

// The glass's colour over the moiré: the moiré mostly tinted, a little of its own colour left.
Colour GlassTint(size_t column, float light)
{
    Colour tint = Mix(Colour{1.0f, 1.0f, 1.0f}, GLASS_COLOURS[column], 0.7f);
    return Colour{tint.red * light, tint.green * light, tint.blue * light};
}

// A whole panel, before it shatters: the moiré through its glass, a soft glow inside its edges and its bright edges.
void DrawWholePanel(size_t column, const RingPlacement &placement, float white)
{
    float left = PANEL_WIDTH * static_cast<float>(column);
    float right = left + PANEL_WIDTH;
    Colour tint = GlassTint(column, 0.95f);
    BeginGlassRings();
    glBegin(GL_QUADS);
    // In bands, so the rings' ripple follows the rows.
    for (int row = 0; row < static_cast<int>(SCREEN_HEIGHT); row += RING_BAND) {
        float top = static_cast<float>(row);
        float bottom = top + RING_BAND;
        const float band[4][2] = {{left, top}, {right, top}, {right, bottom}, {left, bottom}};
        for (const auto &corner : band) {
            glColor4f(tint.red, tint.green, tint.blue, 1.0f);
            SetRingCoordinates(placement, corner[0], corner[1]);
            glMultiTexCoord2f(GL_TEXTURE3, corner[0] / SCREEN_WIDTH, corner[1] / SCREEN_HEIGHT);
            glVertex2f(corner[0], corner[1]);
        }
    }
    glEnd();
    EndGlassRings();
    // The glow inside its edges and the edges themselves, in its colour, lighter.
    Colour glass = GLASS_COLOURS[column];
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    constexpr float GLOW = 46.0f;
    for (int side = 0; side < 2; side++) {
        float edge = side == 0 ? left : right;
        float inner = side == 0 ? left + GLOW : right - GLOW;
        render::SetBatchColour(glass.red * 0.5f, glass.green * 0.5f, glass.blue * 0.5f, 1.0f);
        render::AddBatchVertex(edge, 0.0f, 0.0f, 0.0f);
        render::AddBatchVertex(edge, SCREEN_HEIGHT, 0.0f, 0.0f);
        render::SetBatchColour(0.0f, 0.0f, 0.0f, 1.0f);
        render::AddBatchVertex(inner, SCREEN_HEIGHT, 0.0f, 0.0f);
        render::AddBatchVertex(inner, 0.0f, 0.0f, 0.0f);
        Colour line = Mix(glass, Colour{1.0f, 1.0f, 1.0f}, 0.45f);
        float x = side == 0 ? left + 1.5f : right - 1.5f;
        render::SetBatchColour(line.red * 0.9f, line.green * 0.9f, line.blue * 0.9f, 1.0f);
        render::AddBatchVertex(x - 1.5f, 0.0f, 0.0f, 0.0f);
        render::AddBatchVertex(x + 1.5f, 0.0f, 0.0f, 0.0f);
        render::AddBatchVertex(x + 1.5f, SCREEN_HEIGHT, 0.0f, 0.0f);
        render::AddBatchVertex(x - 1.5f, SCREEN_HEIGHT, 0.0f, 0.0f);
    }
    // The white the moiré ended on, still on the glass.
    if (white > 0.0f) {
        render::SetBatchColour(white, white, white, 1.0f);
        render::AddBatchVertex(left, 0.0f, 0.0f, 0.0f);
        render::AddBatchVertex(right, 0.0f, 0.0f, 0.0f);
        render::AddBatchVertex(right, SCREEN_HEIGHT, 0.0f, 0.0f);
        render::AddBatchVertex(left, SCREEN_HEIGHT, 0.0f, 0.0f);
    }
    render::DrawBatch(GL_QUADS);
    glDisable(GL_BLEND);
}

// Where a shard's corners are, since seconds after its panel began to shatter: blasted out with its velocity, pulled
// down by gravity, tumbling about its axis, and seen in perspective (nearer the viewer, larger and farther from the
// screen's middle). Also how much of its face turns to the light (0 to 1) and how near it is (1 at the glass).
struct ShardPose {
    std::array<std::array<float, 2>, 3> corners;
    float facing;
};

// The viewer's distance from the glass in pixels: a shard this much nearer would fill the eye.
constexpr float VIEWER_DISTANCE = 900.0f;

ShardPose PoseShard(const Shard &shard, float left, float since)
{
    constexpr float GRAVITY = 2400.0f;
    float loose = std::max(since - shard.delay, 0.0f);
    std::array<float, 3> centre = {left + shard.centre[0] + shard.velocity[0] * loose,
                                   shard.centre[1] + shard.velocity[1] * loose + 0.5f * GRAVITY * loose * loose, shard.velocity[2] * loose};
    // The tumble: Rodrigues' rotation of each corner about the axis.
    float angle = shard.spin * loose;
    float cosine = std::cos(angle);
    float sine = std::sin(angle);
    const std::array<float, 3> &k = shard.axis;
    ShardPose pose;
    for (size_t corner = 0; corner < 3; corner++) {
        std::array<float, 3> v = {shard.corners[corner][0] - shard.centre[0], shard.corners[corner][1] - shard.centre[1], 0.0f};
        float dot = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
        std::array<float, 3> cross = {k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0]};
        std::array<float, 3> turned;
        for (size_t axis = 0; axis < 3; axis++)
            turned[axis] = v[axis] * cosine + cross[axis] * sine + k[axis] * dot * (1.0f - cosine);
        float nearness = VIEWER_DISTANCE / std::max(VIEWER_DISTANCE - centre[2] - turned[2], 150.0f);
        pose.corners[corner] = {SCREEN_WIDTH / 2.0f + (centre[0] + turned[0] - SCREEN_WIDTH / 2.0f) * nearness,
                                SCREEN_HEIGHT / 2.0f + (centre[1] + turned[1] - SCREEN_HEIGHT / 2.0f) * nearness};
    }
    // The face's normal starts towards the viewer (0, 0, 1); its z after turning says how much it faces the screen.
    float normalZ = cosine + k[2] * k[2] * (1.0f - cosine);
    pose.facing = std::fabs(normalZ);
    return pose;
}

// The break's flash and shockwave: the panel lit white an instant, and a ring of its light rushing out over the screen.
void DrawShockwave(size_t column, float since)
{
    constexpr float SHOCK_SECONDS = 0.4f;
    if (since > SHOCK_SECONDS)
        return;
    float left = PANEL_WIDTH * static_cast<float>(column);
    Colour glass = Mix(GLASS_COLOURS[column], Colour{1.0f, 1.0f, 1.0f}, 0.4f);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    // A blink, gone in a few frames (the glow spreads it).
    float flash = 0.6f * std::exp(-since * 32.0f);
    render::SetBatchColour(flash, flash, flash, 1.0f);
    render::AddBatchVertex(left, 0.0f, 0.0f, 0.0f);
    render::AddBatchVertex(left + PANEL_WIDTH, 0.0f, 0.0f, 0.0f);
    render::AddBatchVertex(left + PANEL_WIDTH, SCREEN_HEIGHT, 0.0f, 0.0f);
    render::AddBatchVertex(left, SCREEN_HEIGHT, 0.0f, 0.0f);
    render::DrawBatch(GL_QUADS);
    // The ring: soft inside and out, brightest on its line.
    constexpr int SEGMENTS = 48;
    float share = since / SHOCK_SECONDS;
    float radius = 900.0f * (1.0f - (1.0f - share) * (1.0f - share));
    float width = 30.0f + 50.0f * share;
    float level = 0.8f * (1.0f - share);
    float centreX = left + PANEL_WIDTH / 2.0f;
    float centreY = SCREEN_HEIGHT / 2.0f;
    const std::array<float, 3> radii = {std::max(radius - width, 0.0f), radius, radius + width};
    const std::array<float, 3> levels = {0.0f, level, 0.0f};
    for (size_t band = 0; band < 2; band++) {
        for (int segment = 0; segment <= SEGMENTS; segment++) {
            float angle = 6.2831853f * static_cast<float>(segment) / SEGMENTS;
            for (size_t edge = band; edge < band + 2; edge++) {
                float bright = levels[edge];
                render::SetBatchColour(glass.red * bright, glass.green * bright, glass.blue * bright, 1.0f);
                render::AddBatchVertex(centreX + std::cos(angle) * radii[edge], centreY + std::sin(angle) * radii[edge] * 0.8f, 0.0f, 0.0f);
            }
        }
        render::DrawBatch(GL_TRIANGLE_STRIP);
    }
    glDisable(GL_BLEND);
}

// A panel's shards, since seconds into its shattering: the moiré on each (where it was in the sheet), tinted by the
// glass and lit as it turns, a flash as it breaks, fading as it falls; then their bright edges.
void DrawShards(size_t column, const RingPlacement &placement, float since)
{
    float left = PANEL_WIDTH * static_cast<float>(column);
    auto collapse = static_cast<float>(COLLAPSE_SECONDS);
    float fade = 1.0f - std::clamp((since - 0.6f * collapse) / (0.4f * collapse), 0.0f, 1.0f);
    fade *= fade;
    if (fade <= 0.0f)
        return;
    float flash = 0.6f * std::exp(-since * 24.0f);
    DrawShockwave(column, since);
    std::array<ShardPose, SHARDS> poses;
    for (size_t shard = 0; shard < SHARDS; shard++)
        poses[shard] = PoseShard(shards[column][shard], left, since);
    BeginGlassRings();
    glBegin(GL_TRIANGLES);
    for (size_t shard = 0; shard < SHARDS; shard++) {
        const ShardPose &pose = poses[shard];
        float light = fade * (0.7f + 0.7f * pose.facing * pose.facing) + flash;
        Colour tint = GlassTint(column, std::min(light, 1.6f) * 0.85f);
        for (size_t corner = 0; corner < 3; corner++) {
            const auto &from = shards[column][shard].corners[corner];
            const auto &to = pose.corners[corner];
            glColor4f(std::min(tint.red, 1.0f), std::min(tint.green, 1.0f), std::min(tint.blue, 1.0f), 1.0f);
            SetRingCoordinates(placement, left + from[0], from[1]);
            glMultiTexCoord2f(GL_TEXTURE3, std::clamp(to[0] / SCREEN_WIDTH, 0.0f, 1.0f), std::clamp(to[1] / SCREEN_HEIGHT, 0.0f, 1.0f));
            glVertex2f(to[0], to[1]);
        }
    }
    glEnd();
    EndGlassRings();
    // The edges: the glass's colour, lighter, brightest on a shard turned to catch the light.
    Colour glass = Mix(GLASS_COLOURS[column], Colour{1.0f, 1.0f, 1.0f}, 0.45f);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (size_t shard = 0; shard < SHARDS; shard++) {
        const ShardPose &pose = poses[shard];
        float level = fade * (0.55f + 0.75f * (1.0f - pose.facing)) + flash;
        render::SetBatchColour(glass.red * level, glass.green * level, glass.blue * level, 1.0f);
        for (size_t corner = 0; corner < 3; corner++) {
            const auto &from = pose.corners[corner];
            const auto &to = pose.corners[(corner + 1) % 3];
            render::AddBatchVertex(from[0], from[1], 0.0f, 0.0f);
            render::AddBatchVertex(to[0], to[1], 0.0f, 0.0f);
        }
    }
    glLineWidth(1.5f);
    render::DrawBatch(GL_LINES);
    glDisable(GL_BLEND);
}

void DrawPanels(double seconds)
{
    DrawPanelBackdrop();
    RingPlacement placement = MoirePlacement(TicksSince(seconds, MOIRE_START));
    float white = PanelWhite(seconds);
    for (size_t column = 0; column < shards.size(); column++) {
        double since = seconds - ShatterStart(column);
        if (since < 0.0)
            DrawWholePanel(column, placement, white);
        else
            DrawShards(column, placement, static_cast<float>(since));
    }
    render::BeginScreenSpace();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// --- The bars

// The bars at one 1993 frame: their angle (1024 to a turn), their spacing against the widest, their centre in 1993
// pixels, and how far they have slid off to the right (0 to 320).
struct BarFrame {
    float turn;
    float spacing;
    float centreX;
    float centreY;
    float slide;
};

// Every 1993 frame of the bars, from the first: the three acts (KOE.C's doit1, doit2 and doit3) one after another.
std::vector<BarFrame> barFrames;

void SimulateBars()
{
    barFrames.clear();
    // First act: a slow turn, the spacing bouncing off a quarter as if under gravity.
    int turn = 45;
    int bounce = 0;
    int spacing = 50;
    for (int frame = 0; frame < 420; frame++) {
        barFrames.push_back(BarFrame{static_cast<float>(turn), static_cast<float>(spacing) / 100.0f, 160.0f, 100.0f, 0.0f});
        turn += 2;
        spacing += bounce;
        if (spacing < 25) {
            spacing -= bounce;
            bounce = -bounce;
        }
        bounce--;
    }
    // Second act: the turn speeds up every frame, the spacing bounces off nothing.
    turn = 50;
    int speed = 10;
    bounce = 0;
    spacing = 100 * 64;
    for (int frame = 0; frame < 840; frame++) {
        barFrames.push_back(BarFrame{static_cast<float>(turn), static_cast<float>(spacing / 64) / 100.0f, 160.0f, 100.0f, 0.0f});
        turn += speed / 10;
        spacing += bounce;
        if (spacing < 0) {
            spacing -= bounce;
            bounce = -bounce;
        }
        bounce--;
        speed++;
    }
    // Third act: as the second, the centre circling. The 1993 view then panned off them, faster and faster, to a black
    // screen before the troll; here they turn on until the troll's picture pushes them out (DrawAct).
    turn = 45;
    speed = 10;
    bounce = 0;
    spacing = 100 * 64;
    int circle = 0;
    for (int count = 980; count > 0; count--) {
        float reach = circle < 32 ? static_cast<float>(circle) / 8.0f : 0.25f;
        float centreX = Sine1024(circle) * reach + 160.0f;
        float centreY = Sine1024(circle + 256) * reach + 100.0f;
        circle += 17;
        barFrames.push_back(BarFrame{static_cast<float>(turn), static_cast<float>(spacing / 64) / 100.0f, centreX, centreY, 0.0f});
        turn += speed / 10;
        spacing += bounce;
        if (spacing < 0) {
            spacing -= bounce;
            bounce = -bounce;
        }
        bounce--;
        speed++;
    }
}

// The bars between two 1993 frames.
BarFrame BarsAt(double frame)
{
    double clamped = std::clamp(frame, 0.0, static_cast<double>(barFrames.size() - 1));
    auto first = static_cast<size_t>(clamped);
    size_t second = std::min(first + 1, barFrames.size() - 1);
    auto share = static_cast<float>(clamped - static_cast<double>(first));
    const BarFrame &from = barFrames[first];
    const BarFrame &to = barFrames[second];
    return BarFrame{from.turn + (to.turn - from.turn) * share, from.spacing + (to.spacing - from.spacing) * share,
                    from.centreX + (to.centreX - from.centreX) * share, from.centreY + (to.centreY - from.centreY) * share,
                    from.slide + (to.slide - from.slide) * share};
}

// The bar's cross-section: soft edges and a brighter core, so each bar reads as a tube of light.
GLuint barProfile = 0;

GLuint MakeBarProfile()
{
    constexpr int SIZE = 64;
    std::vector<uint8_t> texels(SIZE * SIZE);
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float across = (static_cast<float>(x) + 0.5f) / SIZE * 2.0f - 1.0f;
            float edge = std::clamp((1.0f - std::fabs(across)) / 0.12f, 0.0f, 1.0f);
            float core = 0.78f + 0.22f * (1.0f - across * across);
            texels[static_cast<size_t>(y * SIZE + x)] = static_cast<uint8_t>(edge * edge * (3.0f - 2.0f * edge) * core * 255.0f);
        }
    }
    return MakeTexture(SIZE, GL_LUMINANCE8, GL_LUMINANCE, texels, GL_CLAMP_TO_EDGE);
}

// The 1993 frame drawn 1993 pixel (x, y) at: 3 pixels across and 3.6 down here, the VGA's tall pixels kept.
float BarScreenX(float x)
{
    return SCREEN_WIDTH / 2.0f + (x - 160.0f) * 3.0f;
}

float BarScreenY(float y)
{
    return SCREEN_HEIGHT / 2.0f + (y - 100.0f) * 3.6f;
}

// The 1993 boxes(): bars along the turn's direction, 2 spacing apart across it, each one spacing wide; 21 here (the
// 1993 part drew 11) so the wide screen is full. Their length is half as long again to reach its corners. Adds the
// strip of each bar from acrossFrom to acrossTo of its half width (-1 to 1 for all of it), the profile across it, to the
// vertex batch as quads.
void DrawBarSet(const BarFrame &bars, float acrossFrom, float acrossTo)
{
    float sine = Sine1024(bars.turn);
    float cosine = Sine1024(bars.turn + 256.0f);
    // Half a bar along its length (KOE.C's h / 16, with 6/5 across for the tall pixels) and across its width (v / 16).
    float alongX = sine * 1.2f * 1.5f;
    float alongY = cosine * 1.5f;
    float acrossX = cosine * 1.2f * bars.spacing / 16.0f;
    float acrossY = -sine * bars.spacing / 16.0f;
    float slideX = bars.slide / 320.0f * 2400.0f;
    const float corners[4][2] = {{-1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    for (int bar = -20; bar <= 20; bar += 2) {
        float centreX = bars.centreX + acrossX * 2.0f * static_cast<float>(bar);
        float centreY = bars.centreY + acrossY * 2.0f * static_cast<float>(bar);
        for (const auto &corner : corners) {
            float across = acrossFrom + (acrossTo - acrossFrom) * corner[1];
            float x = centreX + alongX * corner[0] + acrossX * across;
            float y = centreY + alongY * corner[0] + acrossY * across;
            render::AddBatchVertex(BarScreenX(x) + slideX, BarScreenY(y), corner[1], 0.5f);
        }
    }
}

// The beat's flash at seconds: 1 on the beat, gone 10 frames later, falling fast (the 1993 part brightened its
// palette for 15 frames; here a short chromatic flash).
float BarFlash(double seconds)
{
    double latest = -1.0;
    for (double flash : BAR_FLASHES) {
        if (seconds >= flash)
            latest = flash;
    }
    if (latest < 0.0)
        return 0.0f;
    auto left = static_cast<float>(std::clamp(1.0 - TicksSince(seconds, latest) / 10.0, 0.0, 1.0));
    return left * left;
}

// The bars are drawn in two steps, as the 1993 part lit its four bit planes by how many were set: first how much bar
// covers each pixel, a quarter for each of the four frames' bars, added up into bar light (a 1280 x 720 target of 16-bit
// R5G6B5, half the bytes to blend of 32-bit: the light is read from its 6-bit green); then the screen reads that through
// a palette (NV_texture_shader's dependent read at the light's green and blue; the palette runs along its width, with
// green), so where the bars cross the colour runs from lavender through violet to pink, and never burns to white however
// many cross.
GLuint barLightTexture = 0;
GLuint barLightFramebuffer = 0;
GLuint barPalette = 0;  // 256 x 4: the colour for each amount of bar light along it, rewritten every frame for the flash

void MakeBarLight()
{
    glGenTextures(1, &barLightTexture);
    glBindTexture(GL_TEXTURE_2D, barLightTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB5, static_cast<GLsizei>(SCREEN_WIDTH), static_cast<GLsizei>(SCREEN_HEIGHT), 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
                 nullptr);
    glGenFramebuffersEXT(1, &barLightFramebuffer);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, barLightFramebuffer);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, barLightTexture, 0);
    if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT) {
        glDeleteFramebuffersEXT(1, &barLightFramebuffer);
        barLightFramebuffer = 0;
    }
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glGenTextures(1, &barPalette);
    glBindTexture(GL_TEXTURE_2D, barPalette);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
}

void FreeBarLight()
{
    glDeleteFramebuffersEXT(1, &barLightFramebuffer);
    glDeleteTextures(1, &barLightTexture);
    glDeleteTextures(1, &barPalette);
    barLightFramebuffer = 0;
    barLightTexture = 0;
    barPalette = 0;
}

// A colour's hue turned by turn (1 a whole turn; negative runs red, magenta, blue, cyan, green, yellow), about the grey
// axis, its saturation raised by saturation.
Colour TurnHue(Colour colour, float turn, float saturation)
{
    float angle = static_cast<float>(TAU) * turn;
    float cosine = std::cos(angle);
    float sine = std::sin(angle) / std::sqrt(3.0f);
    float same = cosine + (1.0f - cosine) / 3.0f;
    float ahead = (1.0f - cosine) / 3.0f - sine;
    float behind = (1.0f - cosine) / 3.0f + sine;
    Colour turned{colour.red * same + colour.green * ahead + colour.blue * behind, colour.red * behind + colour.green * same + colour.blue * ahead,
                  colour.red * ahead + colour.green * behind + colour.blue * same};
    float grey = (turned.red + turned.green + turned.blue) / 3.0f;
    return Colour{std::clamp(grey + (turned.red - grey) * saturation, 0.0f, 1.0f), std::clamp(grey + (turned.green - grey) * saturation, 0.0f, 1.0f),
                  std::clamp(grey + (turned.blue - grey) * saturation, 0.0f, 1.0f)};
}

// The bars' colours go once round the colour wheel in the bars' 28 seconds, from the 1993 pink through violet, blue,
// teal, green and gold back towards pink: the hue turn at seconds into the part.
float BarHueTurn(double seconds)
{
    double share = std::clamp((seconds - BARS_START) / (BARS_END - BARS_START), 0.0, 1.0);
    return static_cast<float>(-share);
}

// The colour of an amount of bar light (one frame's bar about a quarter): the 1993 lavender at one, violet, pink, a
// pale pink where all four cross, its hue turned by hueTurn. On a beat the dim parts turn ice blue and the bright
// ones warm, a little brighter.
Colour BarLightColour(float light, float flash, float hueTurn)
{
    constexpr std::array<Colour, 5> STEPS = {
        Colour{0.0f, 0.0f, 0.0f},
        Colour{0.34f, 0.27f, 0.48f},
        Colour{0.55f, 0.38f, 0.68f},
        Colour{0.80f, 0.48f, 0.76f},
        Colour{0.9f, 0.62f, 0.86f},
    };
    float place = std::clamp(light / 0.23f, 0.0f, 4.0f);
    auto step = std::min(static_cast<size_t>(place), size_t{3});
    float share = place - static_cast<float>(step);
    share = share * share * (3.0f - 2.0f * share);
    Colour colour = TurnHue(Mix(STEPS[step], STEPS[step + 1], share), hueTurn, 1.35f);
    Colour flashColour = Mix(Colour{0.25f, 0.65f, 1.0f}, Colour{1.0f, 0.7f, 0.62f}, std::clamp(place / 4.0f, 0.0f, 1.0f));
    float lit = std::min(place, 1.0f);
    colour = Mix(colour, Colour{flashColour.red * lit, flashColour.green * lit, flashColour.blue * lit}, 0.45f * flash);
    float boost = 1.0f + 0.15f * flash;
    return Colour{std::min(colour.red * boost, 0.97f), std::min(colour.green * boost, 0.97f), std::min(colour.blue * boost, 0.97f)};
}

void SetBarPalette(float flash, float hueTurn)
{
    std::array<uint8_t, 256 * 4 * 4> texels;
    for (int entry = 0; entry < 256; entry++) {
        Colour colour = BarLightColour(static_cast<float>(entry) / 255.0f, flash, hueTurn);
        for (int row = 0; row < 4; row++) {
            uint8_t *texel = &texels[static_cast<size_t>((row * 256 + entry) * 4)];
            texel[0] = static_cast<uint8_t>(colour.red * 255.0f);
            texel[1] = static_cast<uint8_t>(colour.green * 255.0f);
            texel[2] = static_cast<uint8_t>(colour.blue * 255.0f);
            texel[3] = 255;
        }
    }
    glBindTexture(GL_TEXTURE_2D, barPalette);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 4, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
}

// Every frame's bars at once, each frame's in the colour given for its age (newest first).
void DrawBarFrames(double seconds, const std::array<Colour, 4> &ages)
{
    double frame = TicksSince(seconds, BARS_START);
    double echo = frame >= DOIT3_TICK ? 4.0 : 8.0;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, barProfile);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int age = 3; age >= 0; age--) {
        double when = frame - echo * age;
        if (when < 0.0)
            continue;
        const Colour &colour = ages[static_cast<size_t>(age)];
        render::SetBatchColour(colour.red, colour.green, colour.blue, colour.green);
        DrawBarSet(BarsAt(when), -1.0f, 1.0f);
    }
    render::DrawBatch(GL_QUADS);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The glass's highlight: a thin bright line along each bar near its upper edge, and a fainter one along the other.
void DrawBarHighlights(double seconds, float strength)
{
    double frame = TicksSince(seconds, BARS_START);
    double echo = frame >= DOIT3_TICK ? 4.0 : 8.0;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, barProfile);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int age = 3; age >= 0; age--) {
        double when = frame - echo * age;
        if (when < 0.0)
            continue;
        float level = strength * std::pow(0.3f, static_cast<float>(age));
        BarFrame bars = BarsAt(when);
        render::SetBatchColour(0.3f * level, 0.25f * level, 0.34f * level, 1.0f);
        DrawBarSet(bars, -0.72f, -0.48f);
        render::SetBatchColour(0.16f * level, 0.14f * level, 0.22f * level, 1.0f);
        DrawBarSet(bars, 0.62f, 0.8f);
    }
    render::DrawBatch(GL_QUADS);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The bar light through the palette over the whole screen in one pass, writing every pixel; on a beat the red and blue
// are drawn apart sideways: units 0 and 1 read the light moved right and its colour, units 2 and 3 the light moved
// left and its colour, and the register combiners take red from the first, blue from the second and green from both.
// Between the beats nothing is drawn apart, and units 0 and 1 do it alone.
void DrawBarLightThroughPalette(float flash)
{
    bool apart = flash > 0.02f;
    int units = apart ? 4 : 2;
    glEnable(GL_TEXTURE_SHADER_NV);
    for (int unit = 0; unit < units; unit += 2) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, barLightTexture);
        glEnable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, GL_TEXTURE_2D);
        glActiveTexture(GL_TEXTURE1 + static_cast<GLenum>(unit));
        glBindTexture(GL_TEXTURE_2D, barPalette);
        glEnable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, GL_DEPENDENT_GB_TEXTURE_2D_NV);
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_PREVIOUS_TEXTURE_INPUT_NV, GL_TEXTURE0_ARB + static_cast<GLenum>(unit));
    }
    for (int unit = units; unit < 4; unit++) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, GL_NONE);
    }
    const GLfloat fromFirst[4] = {1.0f, 0.5f, 0.0f, 1.0f};
    const GLfloat fromSecond[4] = {0.0f, 0.5f, 1.0f, 1.0f};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 1);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, fromFirst);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, fromSecond);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, apart ? GL_TEXTURE3_ARB : GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    // The split, in texture coordinates: up to 9 pixels each way.
    float split = apart ? 9.0f * flash / SCREEN_WIDTH : 0.0f;
    // In three strips: a linear texture's coordinates must stay within 0 to 1 (they wrap round), so the strips as wide
    // as the split at the screen's sides read from the light's edges.
    float edge = split * SCREEN_WIDTH;
    const std::array<float, 4> columns = {0.0f, edge, SCREEN_WIDTH - edge, SCREEN_WIDTH};
    glBegin(GL_QUADS);
    for (size_t strip = 0; strip < 3; strip++) {
        const float corners[4][2] = {{columns[strip], 0.0f}, {columns[strip + 1], 0.0f}, {columns[strip + 1], SCREEN_HEIGHT}, {columns[strip], SCREEN_HEIGHT}};
        for (const auto &corner : corners) {
            float across = corner[0] / SCREEN_WIDTH;
            float down = 1.0f - corner[1] / SCREEN_HEIGHT;
            glMultiTexCoord2f(GL_TEXTURE0, std::min(across + split, 1.0f), down);
            glMultiTexCoord2f(GL_TEXTURE2, std::max(across - split, 0.0f), down);
            glVertex2f(corner[0], corner[1]);
        }
    }
    glEnd();
    glDisable(GL_REGISTER_COMBINERS_NV);
    for (int unit = units - 1; unit >= 0; unit--) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
        glTexEnvi(GL_TEXTURE_SHADER_NV, GL_SHADER_OPERATION_NV, GL_NONE);
        glDisable(GL_TEXTURE_2D);
    }
    glDisable(GL_TEXTURE_SHADER_NV);
}

// The bars at seconds: the 1993 screen showed this frame's bars and those of 8, 16 and 24 frames ago (4, 8 and 12 in
// the third act, which flipped two pages at a time). For the glow, only their highlights.
// Keeps drawing to the screen's left (SCREEN_WIDTH - push of its width), in the viewport of the moment, while pushed.
void ClipToPushedBars(float push)
{
    if (push <= 0.0f)
        return;
    GLint viewport[4] = {};
    glGetIntegerv(GL_VIEWPORT, viewport);
    auto width = static_cast<GLsizei>(static_cast<float>(viewport[2]) * (SCREEN_WIDTH - push) / SCREEN_WIDTH);
    glScissor(viewport[0], viewport[1], std::max(width, 0), viewport[3]);
    glEnable(GL_SCISSOR_TEST);
}

// push: how far left the troll's picture, sliding in from the right, has pushed the bars (pixels).
void DrawBars(double seconds, bool forGlow, float push)
{
    float flash = BarFlash(seconds);
    glMatrixMode(GL_MODELVIEW);
    if (forGlow) {
        ClipToPushedBars(push);
        glPushMatrix();
        glTranslatef(-push, 0.0f, 0.0f);
        DrawBarHighlights(seconds, 1.0f + 0.5f * flash);
        glPopMatrix();
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    if (barLightFramebuffer == 0) {
        constexpr Colour DIM{0.12f, 0.09f, 0.15f};
        DrawBarFrames(seconds, {DIM, DIM, DIM, DIM});
        return;
    }
    constexpr Colour QUARTER{0.23f, 0.23f, 0.23f};
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, barLightFramebuffer);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    render::BeginScreenSpace();
    DrawBarFrames(seconds, {QUARTER, QUARTER, QUARTER, QUARTER});
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    render::BeginScreenSpace();
    SetBarPalette(flash, BarHueTurn(seconds));
    ClipToPushedBars(push);
    glPushMatrix();
    glTranslatef(-push, 0.0f, 0.0f);
    DrawBarLightThroughPalette(flash);
    DrawBarHighlights(seconds, 1.0f + 0.4f * flash);
    glPopMatrix();
    glDisable(GL_SCISSOR_TEST);
}

// --- The troll's entrance

// The picture's sideways shake after it lands: the 1993 ripple, sin(ripple) / step pixels, the step growing by a
// quarter a frame (from 8) and the ripple by step + 100.
std::array<float, 64> trollShake = {};

void SimulateTrollShake()
{
    int ripple = 0;
    int step = 8;
    for (float &shake : trollShake) {
        if (step > 1023)
            step = 1024;
        else
            step = step * 5 / 4;
        shake = Sine1024(ripple) / static_cast<float>(step);
        ripple += step + 100;
    }
}

// How far right of its place the picture is at seconds: off the screen until the slide, which speeds up until it lands
// (the 1993 pan grew a pixel a frame each frame); then the shake, four pixels here for each 1993 one.
float TrollOffset(double seconds)
{
    if (seconds < TROLL_SLIDE_START)
        return SCREEN_WIDTH;
    if (seconds < TROLL_IMPACT) {
        auto share = static_cast<float>((seconds - TROLL_SLIDE_START) / (TROLL_IMPACT - TROLL_SLIDE_START));
        return SCREEN_WIDTH * (1.0f - share * share);
    }
    double frame = TicksSince(seconds, TROLL_IMPACT);
    if (frame >= static_cast<double>(trollShake.size() - 1))
        return 0.0f;
    auto first = static_cast<size_t>(frame);
    auto share = static_cast<float>(frame - static_cast<double>(first));
    return 4.0f * (trollShake[first] + (trollShake[first + 1] - trollShake[first]) * share);
}

// The flash as it lands: the 1993 palette brightened by 45 of 63, a step less each frame for 16 frames.
float TrollFlash(double seconds)
{
    if (seconds < TROLL_IMPACT)
        return 0.0f;
    return static_cast<float>(std::clamp(45.0 - 3.0 * TicksSince(seconds, TROLL_IMPACT), 0.0, 45.0) / 63.0);
}

// How fast the picture moves left at seconds while it slides in, pixels a second.
float TrollSlideSpeed(double seconds)
{
    if (seconds < TROLL_SLIDE_START || seconds >= TROLL_IMPACT)
        return 0.0f;
    double duration = TROLL_IMPACT - TROLL_SLIDE_START;
    return static_cast<float>(2.0 * SCREEN_WIDTH * (seconds - TROLL_SLIDE_START) / (duration * duration));
}

void DrawTrollEntrance(double seconds, bool forGlow)
{
    parts::TrollView view;
    view.secondsSinceLanding = static_cast<float>(seconds - TROLL_IMPACT);
    view.slide = TrollOffset(seconds);
    view.slideSpeed = TrollSlideSpeed(seconds);
    view.forGlow = forGlow;
    // A jolt down and a roll of the camera as it lands, under the 1993 sideways shake.
    if (seconds >= TROLL_IMPACT) {
        float sinceImpact = view.secondsSinceLanding;
        view.shakeY = 14.0f * std::exp(-sinceImpact * 8.0f) * std::sin(sinceImpact * 52.0f);
        view.tilt = 0.8f * std::exp(-sinceImpact * 6.0f) * std::sin(sinceImpact * 38.0f);
    }
    parts::DrawTrollScene(view);
    // The landing's flash: added in the glow's pass when there is a glow (DrawTechno), else here.
    float flash = TrollFlash(seconds);
    if (flash > 0.0f && (forGlow || !glowReady)) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        FillScreen(flash, flash * 0.97f, flash * 0.95f, 1.0f);
        glDisable(GL_BLEND);
    }
}

// --- The acts

// How long the screen takes to fade from white to an act that comes out of it, in seconds: the rings out of TUNNELI's
// white, the moiré out of the rings' flash.
constexpr double WHITE_FADE_SECONDS = 0.6;
constexpr double MOIRE_FADE_SECONDS = 0.5;

// How long the rings take to brighten to white before the moiré.
constexpr double RINGS_FLASH_SECONDS = 0.25;

// White over the screen, fading out over fading seconds after an act's start (since: seconds since it), slower at its
// end.
void FadeFromWhite(double since, double fading = WHITE_FADE_SECONDS)
{
    double share = 1.0 - std::clamp(since / fading, 0.0, 1.0);
    auto left = static_cast<float>(share * share * (3.0 - 2.0 * share));
    if (left <= 0.0f)
        return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    FillScreen(1.0f, 1.0f, 1.0f, left);
    glDisable(GL_BLEND);
}

// How white the rings burn at most: the 1993 rings burnt to a white screen; here they glow on through a bright haze
// until they flash to white for the moiré, so they stay on the screen. Half of it goes into each layer's palette (DrawRingsInDepth's three
// layers add up).
constexpr float RINGS_HAZE = 0.55f;

enum class Act : uint8_t {
    DARK,
    RINGS,
    MOIRE,
    PANELS,
    BARS,
    TROLL,
};

Act ActAt(double seconds)
{
    if (seconds < RINGS_START)
        return Act::DARK;
    if (seconds < MOIRE_START)
        return Act::RINGS;
    if (seconds < MOIRE_END + 4.0 / demo::VGA_HZ)
        return Act::MOIRE;
    if (seconds < BARS_START)
        return Act::PANELS;
    if (seconds < TROLL_IMPACT)
        return Act::BARS;
    return Act::TROLL;
}

// The music's beat (eight rows) before the bars, counted back from their first: how long since the last, in seconds,
// and the pulse it gives, 1 on the beat falling away quickly.
constexpr double BEAT_SECONDS = (BAR_FLASHES.back() - BAR_FLASHES.front()) / static_cast<double>(BAR_FLASHES.size() - 1);

float BeatPulse(double seconds)
{
    double since = std::fmod(seconds - BARS_START, BEAT_SECONDS);
    if (since < 0.0)
        since += BEAT_SECONDS;
    return static_cast<float>(std::exp(-since * 7.0));
}

// The rings act: the rings, and two more layers of them added, one nearer (larger, violet) and one farther (smaller,
// teal), each a little dimmer, swelling a little on the beat: rings in depth, flowing out of the white.
void DrawRingsInDepth(double seconds)
{
    const RingPlacement flat{0.0f, 0.0f, 0.0f, 0.0f, 0.0, 0.0f};
    DrawRings(flat);
    float pulse = BeatPulse(seconds);
    struct Layer {
        float scale;
        Colour tint;
    };
    const std::array<Layer, 2> layers = {Layer{1.55f, Colour{0.45f, 0.22f, 0.6f}}, Layer{0.64f, Colour{0.12f, 0.42f, 0.5f}}};
    BeginGlassRings();
    for (const Layer &layer : layers) {
        float scale = layer.scale * (1.0f + 0.03f * pulse);
        float light = 0.75f + 0.5f * pulse;
        glMatrixMode(GL_MODELVIEW);
        glPushMatrix();
        glTranslatef(SCREEN_WIDTH / 2.0f, SCREEN_HEIGHT / 2.0f, 0.0f);
        glScalef(scale, scale, 1.0f);
        glTranslatef(-SCREEN_WIDTH / 2.0f, -SCREEN_HEIGHT / 2.0f, 0.0f);
        glColor4f(std::min(layer.tint.red * light, 1.0f), std::min(layer.tint.green * light, 1.0f), std::min(layer.tint.blue * light, 1.0f), 1.0f);
        DrawRingStrip(flat);
        glPopMatrix();
    }
    EndGlassRings();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The act's picture; forGlow when drawn into the afterglow's capture.
void DrawAct(Act act, double seconds, bool forGlow)
{
    switch (act) {
    case Act::DARK:
        // TUNNELI ended on white (tunnel.cpp): the screen holds it until the rings.
        FillScreen(1.0f, 1.0f, 1.0f, 1.0f);
        break;
    case Act::RINGS: {
        DrawRingsInDepth(seconds);
        FadeFromWhite(seconds - RINGS_START);
        // The flash to white the moiré comes out of.
        auto flash = static_cast<float>(std::clamp((seconds - (MOIRE_START - RINGS_FLASH_SECONDS)) / RINGS_FLASH_SECONDS, 0.0, 1.0));
        if (flash > 0.0f) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            FillScreen(1.0f, 1.0f, 1.0f, flash * flash);
            glDisable(GL_BLEND);
        }
        break;
    }
    case Act::MOIRE: {
        DrawRings(MoirePlacement(TicksSince(seconds, MOIRE_START)));
        FadeFromWhite(seconds - MOIRE_START, MOIRE_FADE_SECONDS);
        // The 1993 flash to white over its last four frames.
        double whiteFrames = TicksSince(seconds, MOIRE_END);
        if (whiteFrames > 0.0) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            FillScreen(1.0f, 1.0f, 1.0f, static_cast<float>(std::clamp(whiteFrames / 4.0, 0.0, 1.0)));
            glDisable(GL_BLEND);
        }
        break;
    }
    case Act::PANELS:
        DrawPanels(seconds);
        break;
    case Act::BARS: {
        // From the slide's start the troll's picture comes in from the right, pushing the bars out to the left.
        float push = 0.0f;
        if (seconds >= TROLL_SLIDE_START) {
            DrawTrollEntrance(seconds, forGlow);
            push = SCREEN_WIDTH - TrollOffset(seconds);
        }
        DrawBars(seconds, forGlow, push);
        break;
    }
    case Act::TROLL:
        DrawTrollEntrance(seconds, forGlow);
        break;
    }
}

// The glow each act gets: what is brighter than threshold glows, tight and wide.
struct ActGlow {
    float threshold;
    float tight;
    float wide;
};

ActGlow GlowOf(Act act, double seconds)
{
    switch (act) {
    case Act::RINGS: {
        // Less as the rings' haze comes, so the rings stay seen in it.
        float haze = RingsWhite(TicksSince(seconds, RINGS_START));
        return ActGlow{0.0f, 0.9f - 0.65f * haze, 0.8f - 0.6f * haze};
    }
    case Act::MOIRE:
        return ActGlow{0.45f, 0.5f, 0.45f};
    case Act::PANELS:
        return ActGlow{0.35f, 0.65f, 0.75f};
    case Act::BARS: {
        // With the troll's picture coming in, his glow (the bars' highlights still pass it).
        if (seconds >= TROLL_SLIDE_START)
            return ActGlow{0.55f, 0.45f, 0.4f};
        float flash = BarFlash(seconds);
        return ActGlow{0.0f, 0.35f + 0.15f * flash, 0.35f + 0.15f * flash};
    }
    case Act::TROLL:
        return ActGlow{0.55f, 0.45f + TrollFlash(seconds), 0.4f + TrollFlash(seconds)};
    case Act::DARK:
        break;
    }
    return ActGlow{0.0f, 0.0f, 0.0f};
}

int framesShown = 0;  // since the part started
bool prepared = false;
demo::preparation::Ticket preparedTicket = 0;  // the preparation's last step

}  // namespace

namespace parts {

void PrepareTechno()
{
    if (prepared)
        return;
    prepared = true;
    PrepareTrollScene();
    demo::preparation::RunInBackground(MakeRingTexels);
    preparedTicket = demo::preparation::RunBetweenFrames(MakeRingTextures);
}

void StartTechno()
{
    PrepareTechno();
    demo::preparation::Finish(preparedTicket);
    barProfile = MakeBarProfile();
    framesShown = 0;
    SimulateBars();
    MakeShards();
    SimulateTrollShake();
    LoadTrollScene();
    glowReady = render::CreateAfterglow();
}

void DrawTechno(const demo::PartTime &time)
{
    double seconds = time.seconds;
    Act act = ActAt(seconds);
    // The bars' light target takes a moment to allocate: made once the first, dark frame is on the screen, in the dark.
    if (barLightTexture == 0 && (framesShown > 0 || act != Act::DARK))
        MakeBarLight();
    framesShown++;
    if (act == Act::RINGS)
        SetRingsPalettes(TicksSince(seconds, RINGS_START), BeatPulse(seconds), 0.5f * RINGS_HAZE * RingsWhite(TicksSince(seconds, RINGS_START)));
    if (act == Act::MOIRE || act == Act::PANELS)
        SetMoirePalettes(TicksSince(seconds, MOIRE_START), seconds - MOIRE_START);
    ActGlow glow = GlowOf(act, seconds);
    bool glowing = glowReady && glow.tight + glow.wide > 0.0f;
    if (glowing) {
        render::BeginAfterglowCapture();
        DrawAct(act, seconds, true);
        render::EndAfterglowCapture(glow.threshold);
    }
    // The bars' palette pass and the landed troll's mountains write every pixel, and nothing in the part tests depth.
    bool trollCovers = TrollSceneCoversScreen(static_cast<float>(seconds - TROLL_IMPACT));
    bool covered = (act == Act::BARS && barLightFramebuffer != 0 && (seconds < TROLL_SLIDE_START || trollCovers)) || (act == Act::TROLL && trollCovers);
    if (!covered) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    render::BeginScreenSpace();
    DrawAct(act, seconds, false);
    if (glowing && act == Act::TROLL) {
        float flash = TrollFlash(seconds);
        const float flashColour[3] = {flash, flash * 0.97f, flash * 0.95f};
        render::DrawAfterglowWithFlash(glow.tight, glow.wide, flashColour);
    } else if (glowing) {
        render::DrawAfterglow(glow.tight, glow.wide);
    }
}

void StopTechno()
{
    prepared = false;
    // The troll's scene and the afterglow stay for PANICEND, which frees them.
    FreeRingTextures();
    glDeleteTextures(1, &barProfile);
    barProfile = 0;
    FreeBarLight();
    barFrames.clear();
}

}  // namespace parts
