// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The surfaces (surface_textures.hpp). Each is painted into a canvas (256 x 256, a large hull's 512 x 512) of colour,
// glass or gloss, and height; the normal map is the height's slope (central differences, wrapping), so what stands out
// (frames, sills, mullions, greebles) catches the light on one side and shades on the other, and what is cut in
// (mortar, seams, panel lines) the other way round. The trees' leaf clusters are painted the same way, without normals.

#include "scene/surface_textures.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace scene {

float Random(uint32_t a, uint32_t b, uint32_t seed)
{
    uint32_t value = a * 374761393u + b * 668265263u + seed * 2246822519u;
    value = (value ^ (value >> 13)) * 1274126177u;
    value ^= value >> 16;
    return static_cast<float>(value & 0xffffff) / 16777215.0f;
}

namespace {

using xodk::math::Vector3;

constexpr int SIZE = 256;  // the side of most surfaces' textures

uint8_t ToByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// What a surface is painted into: its colour as the bytes uploaded (red, green, blue, glass or gloss), so no second
// copy is made, and its height.
struct Canvas {
    explicit Canvas(int side) : size(side), colour(static_cast<size_t>(side * side) * 4, 0), height(static_cast<size_t>(side * side), 0.5f) {}

    [[nodiscard]] Vector3 Colour(size_t texel) const
    {
        const uint8_t *bytes = &colour[texel * 4];
        return Vector3{bytes[0] / 255.0f, bytes[1] / 255.0f, bytes[2] / 255.0f};
    }

    [[nodiscard]] float Alpha(size_t texel) const
    {
        return colour[texel * 4 + 3] / 255.0f;
    }

    void SetColour(size_t texel, Vector3 rgb)
    {
        colour[texel * 4] = ToByte(rgb.x);
        colour[texel * 4 + 1] = ToByte(rgb.y);
        colour[texel * 4 + 2] = ToByte(rgb.z);
    }

    void SetAlpha(size_t texel, float alpha)
    {
        colour[texel * 4 + 3] = ToByte(alpha);
    }

    int size;
    std::vector<uint8_t> colour;
    std::vector<float> height;
};

void Paint(Canvas &canvas, int x, int y, Vector3 rgb, float alpha, float height)
{
    size_t texel = static_cast<size_t>(y * canvas.size + x);
    canvas.SetColour(texel, rgb);
    canvas.SetAlpha(texel, alpha);
    canvas.height[texel] = height;
}

// --- Noise

// Value noise over cells, wrapping every periodX cells across and periodY cells up.
float PeriodicNoise(float x, float y, int periodX, int periodY, uint32_t seed)
{
    auto cellX = static_cast<int>(std::floor(x));
    auto cellY = static_cast<int>(std::floor(y));
    float shareX = x - static_cast<float>(cellX);
    float shareY = y - static_cast<float>(cellY);
    shareX = shareX * shareX * (3.0f - 2.0f * shareX);
    shareY = shareY * shareY * (3.0f - 2.0f * shareY);
    auto corner = [&](int offsetX, int offsetY) {
        auto wrappedX = static_cast<uint32_t>(((cellX + offsetX) % periodX + periodX) % periodX);
        auto wrappedY = static_cast<uint32_t>(((cellY + offsetY) % periodY + periodY) % periodY);
        return Random(wrappedX, wrappedY, seed + static_cast<uint32_t>(periodX * 131 + periodY));
    };
    float top = corner(0, 0) + (corner(1, 0) - corner(0, 0)) * shareX;
    float bottom = corner(0, 1) + (corner(1, 1) - corner(0, 1)) * shareX;
    return top + (bottom - top) * shareY;
}

// Octaves of noise at texel (x, y) of a texture size texels across, the first periodX cells across it and periodY up,
// from 0 to 1.
float StretchedFractal(int x, int y, int periodX, int periodY, int octaves, uint32_t seed, int size)
{
    float sum = 0.0f;
    float weight = 0.5f;
    float total = 0.0f;
    for (int octave = 0; octave < octaves; octave++) {
        float scaleX = static_cast<float>(periodX) / static_cast<float>(size);
        float scaleY = static_cast<float>(periodY) / static_cast<float>(size);
        sum += PeriodicNoise(static_cast<float>(x) * scaleX, static_cast<float>(y) * scaleY, periodX, periodY, seed + static_cast<uint32_t>(octave)) * weight;
        total += weight;
        weight *= 0.5f;
        periodX *= 2;
        periodY *= 2;
    }
    return sum / total;
}

// The same, period cells each way.
float Fractal(int x, int y, int period, int octaves, uint32_t seed, int size)
{
    return StretchedFractal(x, y, period, period, octaves, seed, size);
}

Vector3 Times(Vector3 a, Vector3 b)
{
    return Vector3{a.x * b.x, a.y * b.y, a.z * b.z};
}

// --- Windows

// A window's glass: lit rooms glow warm (brighter toward the ceiling), dark ones show blinds and a faint sheen.
Vector3 GlassColour(bool lit, float up, float variation)
{
    if (lit) {
        float warmth = 0.75f + 0.25f * up;
        return Vector3{1.0f * warmth, (0.74f + 0.1f * variation) * warmth, (0.42f + 0.15f * variation) * warmth};
    }
    return Vector3{0.05f + 0.03f * variation, 0.07f + 0.03f * variation, 0.1f + 0.04f * variation};
}

// A window in a bay: within [left, right) x [bottom, top) of the bay's texel (x, y); the frame a lip of border texels.
// True when the texel is the window's (painted).
bool PaintWindow(Canvas &canvas, int x, int y, int bayX, int bayY, int left, int right, int bottom, int top, int border, Vector3 frame, bool lit,
                 float variation)
{
    if (bayX < left || bayX >= right || bayY < bottom || bayY >= top)
        return false;
    bool edge = bayX < left + border || bayX >= right - border || bayY < bottom + border || bayY >= top - border;
    if (edge) {
        Paint(canvas, x, y, frame, 0.0f, 0.78f);
        return true;
    }
    // A mullion down the middle of wide windows.
    if ((right - left) > 30 && std::abs(bayX - (left + right) / 2) < 1) {
        Paint(canvas, x, y, frame, 0.0f, 0.7f);
        return true;
    }
    float up = static_cast<float>(bayY - bottom) / static_cast<float>(top - bottom);
    Paint(canvas, x, y, GlassColour(lit, up, variation), 1.0f, 0.32f);
    return true;
}

// --- The surfaces

void PaintOffice(Canvas &canvas, Vector3 tint)
{
    constexpr int BAY = 64;
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            int bayX = x % BAY;
            int bayY = y % BAY;
            auto column = static_cast<uint32_t>(x / BAY);
            auto row = static_cast<uint32_t>(y / BAY);
            bool lit = Random(column, row, 11u) < 0.32f;
            if (PaintWindow(canvas, x, y, bayX, bayY, 10, 54, 14, 52, 3, Vector3{0.22f, 0.23f, 0.25f}, lit, Random(column, row, 12u)))
                continue;
            float grain = Fractal(x, y, 16, 4, 13u, SIZE);
            float rough = Fractal(x, y, 128, 2, 14u, SIZE);
            Vector3 wall = tint * (0.82f + 0.2f * grain);
            float height = 0.6f + 0.06f * grain + 0.12f * rough;
            if (bayY >= 9 && bayY < 14 && bayX >= 7 && bayX < 57) {
                wall = tint * 1.08f;
                height = 0.8f;
            }
            if (bayY < 2) {
                wall = wall * 0.75f;
                height = 0.45f;
            }
            Paint(canvas, x, y, wall, 0.0f, height);
        }
    }
}

void PaintGlassTower(Canvas &canvas, Vector3 tint)
{
    constexpr int PANE = 32;
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            int paneX = x % PANE;
            int paneY = y % PANE;
            if (paneX < 2 || paneY < 2) {
                Paint(canvas, x, y, Vector3{0.5f, 0.53f, 0.58f}, 0.0f, 0.75f);
                continue;
            }
            auto column = static_cast<uint32_t>(x / PANE);
            auto row = static_cast<uint32_t>(y / PANE);
            bool lit = Random(column, row, 21u) < 0.14f;
            float up = static_cast<float>(paneY) / PANE;
            Vector3 dark = Times(tint, Vector3{0.16f, 0.2f, 0.26f}) * (0.8f + 0.4f * Random(column, row, 23u));
            Vector3 glass = lit ? GlassColour(true, up, Random(column, row, 22u)) : dark;
            Paint(canvas, x, y, glass, 1.0f, 0.5f);
        }
    }
}

void PaintBrick(Canvas &canvas, Vector3 tint)
{
    constexpr int BAY = 64;
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            int bayX = x % BAY;
            int bayY = y % BAY;
            auto column = static_cast<uint32_t>(x / BAY);
            auto row = static_cast<uint32_t>(y / BAY);
            bool lit = Random(column, row, 31u) < 0.28f;
            if (PaintWindow(canvas, x, y, bayX, bayY, 18, 46, 18, 52, 2, Vector3{0.86f, 0.85f, 0.82f}, lit, Random(column, row, 32u)))
                continue;
            if (bayY >= 14 && bayY < 18 && bayX >= 16 && bayX < 48) {
                Paint(canvas, x, y, Vector3{0.78f, 0.75f, 0.7f}, 0.0f, 0.85f);
                continue;
            }
            int course = y / 8;
            int offset = (course % 2) * 8;
            int brickX = (x + offset) % 16;
            int brickY = y % 8;
            if (brickX == 0 || brickY == 0) {
                Paint(canvas, x, y, Vector3{0.6f, 0.58f, 0.54f}, 0.0f, 0.25f);
                continue;
            }
            auto brick = static_cast<uint32_t>((x + offset) / 16);
            float tone = 0.78f + 0.32f * Random(brick, static_cast<uint32_t>(course), 33u);
            float grain = Fractal(x, y, 32, 2, 34u, SIZE);
            float rough = Fractal(x, y, 128, 2, 35u, SIZE);
            // The brick's edges rounded over two texels, its face pitted.
            int edge = std::min({brickX, 16 - brickX, brickY, 8 - brickY});
            float bevel = std::min(static_cast<float>(edge), 2.0f) / 2.0f;
            float height = 0.45f + 0.2f * bevel + 0.06f * grain + 0.1f * rough;
            Paint(canvas, x, y, tint * (tone * (0.9f + 0.15f * grain)), 0.0f, height);
        }
    }
}

void PaintConcrete(Canvas &canvas, Vector3 tint)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            int storeyY = y % 64;
            // Ribbon windows along each storey, a mullion every 32 texels.
            if (storeyY >= 38 && storeyY < 56) {
                if (x % 32 < 2 || storeyY < 40 || storeyY >= 54) {
                    Paint(canvas, x, y, Vector3{0.3f, 0.31f, 0.33f}, 0.0f, 0.7f);
                    continue;
                }
                bool lit = Random(static_cast<uint32_t>(x / 32), static_cast<uint32_t>(y / 64), 41u) < 0.24f;
                float up = static_cast<float>(storeyY - 40) / 14.0f;
                Paint(canvas, x, y, GlassColour(lit, up, Random(static_cast<uint32_t>(x / 32), 0u, 42u)), 1.0f, 0.4f);
                continue;
            }
            bool seam = x % 128 < 2 || storeyY < 2;
            float grain = Fractal(x, y, 16, 4, 43u, SIZE);
            float stain = Fractal(x, y, 4, 2, 44u, SIZE);
            Vector3 wall = tint * (0.78f + 0.18f * grain + 0.12f * stain);
            float pits = Fractal(x, y, 128, 2, 45u, SIZE);
            Paint(canvas, x, y, seam ? wall * 0.7f : wall, 0.0f, seam ? 0.3f : 0.6f + 0.06f * grain + 0.12f * pits);
        }
    }
}

void PaintMetal(Canvas &canvas, Vector3 tint)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            int panelX = x % 64;
            int panelY = y % 32;
            bool seam = panelX < 1 || panelY < 1;
            bool rivet = (panelX == 4 || panelX == 60 || panelY == 4 || panelY == 28) && (x % 6 == 3) && (y % 6 == 3);
            auto panel = static_cast<uint32_t>(x / 64 + 7 * (y / 32));
            float tone = 0.85f + 0.2f * Random(panel, 0u, 51u);
            float brush = Fractal(x, y / 8, 64, 2, 52u, SIZE);
            float ripple = Fractal(x, y / 4, 128, 2, 53u, SIZE);
            float height = seam ? 0.3f : (rivet ? 0.9f : 0.6f + 0.06f * ripple);
            Paint(canvas, x, y, tint * (tone * (0.9f + 0.12f * brush) * (seam ? 0.6f : 1.0f)), 0.0f, height);
        }
    }
}

void PaintRoof(Canvas &canvas, Vector3 tint)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float gravel = Fractal(x, y, 64, 3, 61u, SIZE);
            float patch = Fractal(x, y, 4, 2, 62u, SIZE);
            Vector3 colour = tint * (0.65f + 0.25f * gravel + 0.2f * patch);
            float stones = Fractal(x, y, 128, 2, 64u, SIZE);
            float height = 0.5f + 0.1f * gravel + 0.2f * stones;
            if (x % 64 < 3 || y % 128 < 3) {
                colour = tint * 0.55f;
                height = 0.65f;
            }
            // Vents: a few raised boxes.
            int cellX = x % 128;
            int cellY = y % 128;
            auto cell = static_cast<uint32_t>(x / 128 + 2 * (y / 128));
            int ventX = 20 + static_cast<int>(Random(cell, 1u, 63u) * 80.0f);
            int ventY = 20 + static_cast<int>(Random(cell, 2u, 63u) * 80.0f);
            if (cellX >= ventX && cellX < ventX + 16 && cellY >= ventY && cellY < ventY + 12) {
                bool rim = cellX == ventX || cellX == ventX + 15 || cellY == ventY || cellY == ventY + 11;
                colour = Vector3{0.55f, 0.56f, 0.58f} * (rim ? 0.8f : 1.0f);
                height = rim ? 0.85f : 0.95f;
            }
            Paint(canvas, x, y, colour, 0.0f, height);
        }
    }
}

void PaintPaving(Canvas &canvas, Vector3 tint)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            int offset = (y / 32) % 2 * 16;
            bool joint = (x + offset) % 32 < 1 || y % 32 < 1;
            auto slab = static_cast<uint32_t>((x + offset) / 32 + 13 * (y / 32));
            float tone = 0.85f + 0.2f * Random(slab, 0u, 71u);
            float grain = Fractal(x, y, 32, 3, 72u, SIZE);
            float rough = Fractal(x, y, 128, 2, 73u, SIZE);
            Vector3 colour = tint * (tone * (0.88f + 0.15f * grain));
            // Each slab's edges rounded over three texels, its face worn; a slab here and there tilted a little.
            int slabX = (x + offset) % 32;
            int slabY = y % 32;
            int edge = std::min({slabX, 32 - slabX, slabY, 32 - slabY});
            float bevel = std::min(static_cast<float>(edge), 3.0f) / 3.0f;
            float tilt = (Random(slab, 1u, 74u) - 0.5f) * 0.004f * static_cast<float>(slabX - 16);
            float height = 0.35f + 0.2f * bevel + 0.05f * grain + 0.08f * rough + tilt;
            Paint(canvas, x, y, joint ? colour * 0.6f : colour, 0.0f, joint ? 0.2f : height);
        }
    }
}

// Worn tarmac, the same all over, so it can cover any street of the city without seams or markings in the wrong
// places.
void PaintAsphalt(Canvas &canvas, Vector3 tint)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float grain = Fractal(x, y, 64, 3, 81u, SIZE);
            float wear = Fractal(x, y, 8, 2, 82u, SIZE);
            float stones = Fractal(x, y, 128, 2, 83u, SIZE);
            Vector3 colour = tint * (0.75f + 0.3f * grain + 0.15f * wear);
            Paint(canvas, x, y, colour, 0.0f, 0.5f + 0.08f * grain + 0.1f * stones);
        }
    }
}

// A street's middle line: s along it, one dash and the gap after it in each repeat (the dash a little over half), the
// gap the street's tarmac (the look's tint is the paint's: the tarmac's darker grey is in the texels).
void PaintRoadPaint(Canvas &canvas, Vector3 tint)
{
    constexpr float DASH = 0.525f;
    constexpr float TARMAC = 0.3f;
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float wear = Fractal(x, y, 16, 3, 121u, SIZE);
            float grain = Fractal(x, y, 64, 3, 81u, SIZE);
            bool dash = (static_cast<float>(x) + 0.5f) / SIZE < DASH;
            float tone = dash ? 0.82f + 0.12f * wear : TARMAC * (0.75f + 0.3f * grain);
            Paint(canvas, x, y, tint * tone, 0.0f, dash ? 0.56f : 0.5f + 0.08f * grain);
        }
    }
}

// --- Ships' plating

// A rectangle of texels: [left, right) x [bottom, top).
struct Area {
    int left;
    int bottom;
    int right;
    int top;
};

// How far texel (x, y) is inside area: 0 on its outermost texels.
int Inside(const Area &area, int x, int y)
{
    return std::min({x - area.left, area.right - 1 - x, y - area.bottom, area.top - 1 - y});
}

// Splits area again and again, mostly across its longer side, at multiples of step from its corner, until no piece is
// wider or taller than largest; a smaller piece is kept whole keep of the time. No piece is under smallest across.
void Subdivide(Area area, int largest, int smallest, int step, float keep, uint32_t seed, std::vector<Area> &pieces)
{
    std::vector<Area> pending{area};
    uint32_t count = 0;
    while (!pending.empty()) {
        Area piece = pending.back();
        pending.pop_back();
        count++;
        int width = piece.right - piece.left;
        int height = piece.top - piece.bottom;
        bool splitsAcross = width >= 2 * smallest;
        bool splitsUp = height >= 2 * smallest;
        bool tooBig = (width > largest && splitsAcross) || (height > largest && splitsUp);
        if (!tooBig && (!(splitsAcross || splitsUp) || Random(count, 0u, seed) < keep)) {
            pieces.push_back(piece);
            continue;
        }
        // Mostly across the longer side; now and then the other way, for long strips.
        bool longer = width > height || (width == height && Random(count, 1u, seed) < 0.5f);
        bool across = splitsAcross && (!splitsUp || (Random(count, 3u, seed) < 0.75f ? longer : !longer));
        if (width > largest && splitsAcross)
            across = true;
        else if (height > largest && splitsUp)
            across = false;
        int extent = across ? width : height;
        int offset = smallest + static_cast<int>(Random(count, 2u, seed) * static_cast<float>(extent - 2 * smallest));
        offset = std::clamp((offset + step / 2) / step * step, smallest, extent - smallest);
        if (across) {
            pending.push_back(Area{piece.left, piece.bottom, piece.left + offset, piece.top});
            pending.push_back(Area{piece.left + offset, piece.bottom, piece.right, piece.top});
        } else {
            pending.push_back(Area{piece.left, piece.bottom, piece.right, piece.bottom + offset});
            pending.push_back(Area{piece.left, piece.bottom + offset, piece.right, piece.top});
        }
    }
}

// What a section of plating is: plain plates, heavy armour plates with bevelled edges, plates with vent slots, or a
// trench sunk into the hull and crowded with machinery.
enum class Section : uint8_t {
    PLATES,
    ARMOUR,
    VENTS,
    TRENCH,
};

// The canvas's texel at (x, y), wrapping round its edges.
size_t Wrapped(const Canvas &canvas, int x, int y)
{
    int size = canvas.size;
    return static_cast<size_t>(((y % size + size) % size) * size + (x % size + size) % size);
}

void Darken(Canvas &canvas, int x, int y, float share)
{
    size_t texel = Wrapped(canvas, x, y);
    canvas.SetColour(texel, canvas.Colour(texel) * share);
}

// A box of machinery in a trench: raised to height, its colour, a dark lip along its lower and right edges.
void PaintBox(Canvas &canvas, Area box, Vector3 colour, float height)
{
    for (int y = box.bottom; y < box.top; y++) {
        for (int x = box.left; x < box.right; x++) {
            size_t texel = Wrapped(canvas, x, y);
            bool lip = y == box.bottom || x == box.right - 1;
            Vector3 shade = lip ? colour * 0.7f : colour;
            canvas.SetColour(texel, shade);
            canvas.SetAlpha(texel, 0.35f);
            canvas.height[texel] = lip ? height - 0.03f : height;
        }
    }
}

// A pipe along a trench: rounded across (its height a half circle), a collar every so often.
void PaintPipe(Canvas &canvas, int from, int to, int middle, int width, bool across, Vector3 colour)
{
    for (int along = from; along < to; along++) {
        bool collar = (along - from) % 28 < 2;
        for (int side = -width / 2; side <= width / 2; side++) {
            int x = across ? along : middle + side;
            int y = across ? middle + side : along;
            size_t texel = Wrapped(canvas, x, y);
            float round = std::sqrt(std::max(0.0f, 1.0f - std::pow(2.0f * static_cast<float>(side) / static_cast<float>(width + 1), 2.0f)));
            canvas.height[texel] = 0.44f + 0.16f * round + (collar ? 0.04f : 0.0f);
            Vector3 shade = colour * (collar ? 0.8f : 1.0f);
            canvas.SetColour(texel, shade);
            canvas.SetAlpha(texel, 0.6f);
        }
    }
}

void PaintTrench(Canvas &canvas, const Area &section, Vector3 metal, uint32_t number)
{
    Area floor{section.left + 6, section.bottom + 6, section.right - 6, section.top - 6};
    for (int y = floor.bottom; y < floor.top; y++) {
        for (int x = floor.left; x < floor.right; x++) {
            size_t texel = Wrapped(canvas, x, y);
            Vector3 shade = metal * 0.5f;
            canvas.SetColour(texel, shade);
            canvas.SetAlpha(texel, 0.2f);
            canvas.height[texel] = 0.34f;
        }
    }
    int width = floor.right - floor.left;
    int height = floor.top - floor.bottom;
    int boxes = width * height / 90;
    for (int box = 0; box < boxes; box++) {
        auto index = static_cast<uint32_t>(box);
        int boxWidth = 3 + static_cast<int>(Random(index, number, 301u) * 15.0f);
        int boxHeight = 3 + static_cast<int>(Random(index, number, 302u) * 9.0f);
        if (Random(index, number, 303u) < 0.5f)
            std::swap(boxWidth, boxHeight);
        boxWidth = std::min(boxWidth, width - 1);
        boxHeight = std::min(boxHeight, height - 1);
        int left = floor.left + static_cast<int>(Random(index, number, 304u) * static_cast<float>(width - boxWidth));
        int bottom = floor.bottom + static_cast<int>(Random(index, number, 305u) * static_cast<float>(height - boxHeight));
        float tone = 0.55f + 0.4f * Random(index, number, 306u);
        PaintBox(canvas, Area{left, bottom, left + boxWidth, bottom + boxHeight}, metal * tone, 0.4f + 0.2f * Random(index, number, 307u));
    }
    // Two or three pipes along the trench.
    bool across = width >= height;
    int span = across ? height : width;
    int pipes = 2 + static_cast<int>(Random(number, 0u, 308u) * 2.0f);
    for (int pipe = 0; pipe < pipes; pipe++) {
        int pipeWidth = 3 + 2 * static_cast<int>(Random(number, static_cast<uint32_t>(pipe), 309u) * 2.0f);
        int middle = (across ? floor.bottom : floor.left) + pipeWidth + static_cast<int>(Random(number, static_cast<uint32_t>(pipe), 310u) *
                                                                                         static_cast<float>(span - 2 * pipeWidth));
        PaintPipe(canvas, across ? floor.left : floor.bottom, across ? floor.right : floor.top, middle, pipeWidth, across, metal * 0.82f);
    }
}

// Slots across a plate (along its longer side), inset from its edges.
void PaintVentSlots(Canvas &canvas, const Area &plate)
{
    int width = plate.right - plate.left;
    int height = plate.top - plate.bottom;
    bool along = width >= height;
    for (int y = plate.bottom + 4; y < plate.top - 4; y++) {
        for (int x = plate.left + 4; x < plate.right - 4; x++) {
            int across = along ? y - plate.bottom : x - plate.left;
            if (across % 4 != 0)
                continue;
            size_t texel = Wrapped(canvas, x, y);
            canvas.height[texel] -= 0.1f;
            canvas.SetAlpha(texel, 0.1f);
            Darken(canvas, x, y, 0.3f);
        }
    }
}

// A hatch cut into a plate: a thin groove round a rectangle inside it, with two small hinges.
void PaintHatch(Canvas &canvas, const Area &plate)
{
    Area hatch{plate.left + 4, plate.bottom + 4, plate.right - 4, plate.top - 4};
    for (int y = hatch.bottom; y < hatch.top; y++) {
        for (int x = hatch.left; x < hatch.right; x++) {
            if (Inside(hatch, x, y) != 0)
                continue;
            size_t texel = Wrapped(canvas, x, y);
            canvas.height[texel] -= 0.05f;
            Darken(canvas, x, y, 0.62f);
        }
    }
}

// Fasteners: small raised dots along a plate's edges, a little in from them.
void PaintFasteners(Canvas &canvas, const Area &plate)
{
    for (int y = plate.bottom; y < plate.top; y++) {
        for (int x = plate.left; x < plate.right; x++) {
            int inside = Inside(plate, x, y);
            bool onLine = inside == 2 && (x + y) % 7 == 0;
            if (!onLine)
                continue;
            canvas.height[Wrapped(canvas, x, y)] += 0.05f;
            Darken(canvas, x, y, 0.82f);
        }
    }
}

// A marking painted on the plating, faded and worn through where noise says.
void PaintMarking(Canvas &canvas, const Area &area, Vector3 paint, float strength, uint32_t seed)
{
    for (int y = area.bottom; y < area.top; y++) {
        for (int x = area.left; x < area.right; x++) {
            float wear = Fractal(x, y, 48, 3, seed, canvas.size);
            if (wear > 0.6f)
                continue;
            size_t texel = Wrapped(canvas, x, y);
            float share = strength * std::clamp((0.6f - wear) * 8.0f, 0.0f, 1.0f);
            Vector3 metal = canvas.Colour(texel);
            Vector3 painted = metal + (paint - metal) * share;
            canvas.SetColour(texel, painted);
            canvas.SetAlpha(texel, canvas.Alpha(texel) * 0.6f);
        }
    }
}

// A ship's plating, as a large model's is built up: the texture split into big sections (plates, armour, vents, or a
// trench of machinery) with deep seams between them, each split again into plates with fine panel lines, some
// raised, some with hatches, slots or fasteners; a few worn markings; then grime, streaks and grain over everything,
// the gloss (alpha) lower where it is dirty. Grey metal, the tint barely varied from plate to plate.
void PaintHull(Canvas &canvas, Vector3 tint)
{
    int size = canvas.size;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++)
            Paint(canvas, x, y, tint, 0.55f, 0.5f);
    }
    std::vector<Area> sections;
    Subdivide(Area{0, 0, size, size}, 288, 48, 16, 0.4f, 201u, sections);
    std::vector<Area> markable;
    for (size_t index = 0; index < sections.size(); index++) {
        const Area &section = sections[index];
        auto number = static_cast<uint32_t>(index);
        float kind = Random(number, 0u, 202u);
        Section type = kind < 0.12f ? Section::TRENCH : (kind < 0.24f ? Section::VENTS : (kind < 0.5f ? Section::ARMOUR : Section::PLATES));
        float hue = Random(number, 1u, 202u) - 0.5f;
        Vector3 metal = Times(tint, Vector3{1.0f + 0.03f * hue, 1.0f, 1.0f - 0.03f * hue}) * (0.95f + 0.08f * Random(number, 2u, 202u));
        if (type == Section::TRENCH) {
            PaintTrench(canvas, section, metal, number);
        } else {
            bool armour = type == Section::ARMOUR;
            std::vector<Area> plates;
            Area inner{section.left + 2, section.bottom + 2, section.right - 2, section.top - 2};
            Subdivide(inner, armour ? 128 : 80, armour ? 40 : 14, 2, armour ? 0.5f : 0.3f, 203u + number, plates);
            for (size_t plateIndex = 0; plateIndex < plates.size(); plateIndex++) {
                const Area &plate = plates[plateIndex];
                auto plateNumber = static_cast<uint32_t>(plateIndex);
                // Most plates within a few percent of each other; one in eight distinctly darker or lighter.
                float tone = 0.965f + 0.07f * Random(number, plateNumber, 204u);
                float odd = Random(number, plateNumber, 208u);
                if (odd < 0.08f)
                    tone *= 0.86f;
                else if (odd < 0.12f)
                    tone *= 1.08f;
                float gloss = 0.4f + 0.35f * Random(number, plateNumber, 205u);
                float raise = armour ? 0.05f : (Random(number, plateNumber, 206u) < 0.3f ? 0.025f : 0.0f);
                int bevel = armour ? 3 : 1;
                for (int y = plate.bottom; y < plate.top; y++) {
                    for (int x = plate.left; x < plate.right; x++) {
                        int inside = Inside(plate, x, y);
                        Vector3 colour = metal * tone;
                        float height = 0.5f + raise * std::min(1.0f, static_cast<float>(inside) / static_cast<float>(bevel));
                        float shine = gloss;
                        if (inside == 0) {
                            colour = colour * 0.66f;
                            height = 0.44f;
                            shine = 0.12f;
                        } else if (inside == 1) {
                            colour = colour * 0.92f;
                        }
                        Paint(canvas, x, y, colour, shine, height);
                    }
                }
                int plateWidth = plate.right - plate.left;
                int plateHeight = plate.top - plate.bottom;
                float detail = Random(number, plateNumber, 207u);
                if (type == Section::VENTS && plateWidth >= 14 && plateHeight >= 14 && detail < 0.7f)
                    PaintVentSlots(canvas, plate);
                else if (plateWidth >= 22 && plateHeight >= 22 && detail < 0.16f)
                    PaintHatch(canvas, plate);
                else if (detail < 0.3f)
                    PaintFasteners(canvas, plate);
            }
            if (section.right - section.left >= 128)
                markable.push_back(section);
        }
        // The seams between sections: deep, dark, and shadowing a few texels round them.
        for (int y = section.bottom; y < section.top; y++) {
            for (int x = section.left; x < section.right; x++) {
                int inside = Inside(section, x, y);
                if (inside > 5)
                    continue;
                size_t texel = Wrapped(canvas, x, y);
                if (inside < 1) {
                    Vector3 colour = metal * 0.5f;
                    Paint(canvas, x, y, colour, 0.08f, 0.36f);
                    continue;
                }
                Darken(canvas, x, y, 0.86f + 0.025f * static_cast<float>(inside - 1));
                canvas.height[texel] = std::max(canvas.height[texel], 0.5f);
            }
        }
    }
    // A worn dark band across one wide section and a small faded red marking with pale ticks on another.
    if (!markable.empty()) {
        const Area &band = markable[0];
        int bottom = band.bottom + (band.top - band.bottom) / 3;
        PaintMarking(canvas, Area{band.left + 10, bottom, band.right - 10, bottom + 9}, tint * 0.42f, 0.85f, 211u);
        PaintMarking(canvas, Area{band.left + 10, bottom + 11, band.right - 10, bottom + 12}, tint * 1.2f, 0.6f, 212u);
        const Area &tag = markable[markable.size() / 2];
        int left = tag.right - 48;
        int top = tag.top - 14;
        PaintMarking(canvas, Area{left, top - 7, left + 30, top}, Vector3{0.46f, 0.2f, 0.16f}, 0.75f, 213u);
        for (int tick = 0; tick < 4; tick++)
            PaintMarking(canvas, Area{left + tick * 5, top - 13, left + tick * 5 + 3, top - 9}, Vector3{0.8f, 0.78f, 0.68f}, 0.6f, 214u);
    }
    // Weathering: grime in broad patches, streaks running down, fine grain; the gloss lower where dirty.
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            size_t texel = static_cast<size_t>(y * size + x);
            float grime = Fractal(x, y, 6, 3, 221u, size);
            float streak = std::max(0.0f, StretchedFractal(x, y, 64, 3, 3, 222u, size) - 0.5f) * 2.0f;
            float grain = Fractal(x, y, 128, 2, 223u, size);
            float dirt = std::clamp(grime * grime * 1.4f + streak * 0.6f, 0.0f, 1.0f);
            float shade = (1.0f - 0.18f * dirt) * (0.97f + 0.06f * grain);
            canvas.SetColour(texel, canvas.Colour(texel) * shade);
            canvas.SetAlpha(texel, canvas.Alpha(texel) * (1.0f - 0.55f * dirt));
            canvas.height[texel] += 0.008f * (grain - 0.5f);
        }
    }
}

// Bark: ridges running up the trunk between dark furrows, a little lichen.
void PaintBark(Canvas &canvas, Vector3 tint)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float ridges = StretchedFractal(x, y, 16, 2, 3, 231u, SIZE);
            float cracks = StretchedFractal(x, y, 32, 8, 2, 232u, SIZE);
            float lichen = Fractal(x, y, 4, 3, 233u, SIZE);
            float ridge = std::clamp((ridges - 0.35f) * 2.5f, 0.0f, 1.0f) * (0.7f + 0.3f * cracks);
            Vector3 colour = tint * (0.45f + 0.7f * ridge);
            if (lichen > 0.62f)
                colour = colour + (Vector3{0.42f, 0.46f, 0.32f} - colour) * std::min((lichen - 0.62f) * 4.0f, 0.5f);
            Paint(canvas, x, y, colour, 0.0f, 0.3f + 0.5f * ridge);
        }
    }
}

void PaintChrome(Canvas &canvas, Vector3 tint)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float brush = Fractal(x / 16, y, 128, 2, 111u, SIZE);
            Paint(canvas, x, y, tint * (0.5f + 0.08f * brush), 0.55f, 0.5f);
        }
    }
}

// --- Leaves

constexpr int LEAF_SIZE = 512;                  // the leaf clusters' texture: four clusters, two by two
constexpr int CLUSTER_SIZE = LEAF_SIZE / 2;

// A twig from the cluster's middle outward: a line of bark width texels wide, into colour and alpha.
void PaintTwig(std::vector<uint8_t> &texels, int cellX, int cellY, float angle, float length, float width)
{
    float middle = CLUSTER_SIZE / 2.0f;
    for (float along = 0.0f; along < length; along += 0.5f) {
        float x = middle + std::cos(angle) * along;
        float y = middle + std::sin(angle) * along;
        float half = width * (1.0f - 0.6f * along / length) / 2.0f;
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                int texelX = static_cast<int>(x) + dx;
                int texelY = static_cast<int>(y) + dy;
                float distance = std::hypot(static_cast<float>(texelX) + 0.5f - x, static_cast<float>(texelY) + 0.5f - y);
                float cover = std::clamp(half + 0.5f - distance, 0.0f, 1.0f);
                if (cover <= 0.0f || texelX < 0 || texelY < 0 || texelX >= CLUSTER_SIZE || texelY >= CLUSTER_SIZE)
                    continue;
                size_t texel = static_cast<size_t>((cellY * CLUSTER_SIZE + texelY) * LEAF_SIZE + cellX * CLUSTER_SIZE + texelX) * 4;
                if (ToByte(cover) < texels[texel + 3])
                    continue;
                texels[texel] = ToByte(0.13f);
                texels[texel + 1] = ToByte(0.12f);
                texels[texel + 2] = ToByte(0.09f);
                texels[texel + 3] = ToByte(cover);
            }
        }
    }
}

// One cluster of leaves in cell (cellX, cellY): twigs, then several hundred leaves round them, those drawn first (behind)
// darker, each leaf lighter toward its tip and along its midrib, its edge soft.
void PaintCluster(std::vector<uint8_t> &texels, int cellX, int cellY, uint32_t seed)
{
    float middle = CLUSTER_SIZE / 2.0f;
    for (uint32_t twig = 0; twig < 3; twig++)
        PaintTwig(texels, cellX, cellY, 6.283f * Random(twig, seed, 401u), middle * (0.4f + 0.25f * Random(twig, seed, 402u)), 2.5f);
    constexpr int LEAVES = 560;
    for (int leaf = 0; leaf < LEAVES; leaf++) {
        auto number = static_cast<uint32_t>(leaf);
        float angle = 6.283f * Random(number, seed, 403u);
        float distance = middle * 0.8f * std::pow(Random(number, seed, 404u), 0.6f);
        float baseX = middle + std::cos(angle) * distance;
        float baseY = middle + std::sin(angle) * distance;
        // Pointing outward, turned at random.
        float heading = angle + (Random(number, seed, 405u) - 0.5f) * 1.8f;
        float length = 10.0f + 8.0f * Random(number, seed, 406u);
        float width = length * (0.36f + 0.1f * Random(number, seed, 407u));
        float depth = 0.55f + 0.45f * static_cast<float>(leaf) / LEAVES;
        // Leaves at the cluster's rim lighter and yellower, as light shines through them there.
        float hue = std::min(Random(number, seed, 408u) * 0.8f + 0.35f * distance / middle, 1.0f);
        Vector3 dark{0.13f, 0.28f, 0.07f};
        Vector3 light{0.45f, 0.62f, 0.17f};
        Vector3 colour = (dark + (light - dark) * hue) * depth;
        float alongX = std::cos(heading);
        float alongY = std::sin(heading);
        int reach = static_cast<int>(length) + 2;
        for (int dy = -reach; dy <= reach; dy++) {
            for (int dx = -reach; dx <= reach; dx++) {
                int texelX = static_cast<int>(baseX) + dx;
                int texelY = static_cast<int>(baseY) + dy;
                if (texelX < 2 || texelY < 2 || texelX >= CLUSTER_SIZE - 2 || texelY >= CLUSTER_SIZE - 2)
                    continue;
                float offsetX = static_cast<float>(texelX) + 0.5f - baseX;
                float offsetY = static_cast<float>(texelY) + 0.5f - baseY;
                float along = offsetX * alongX + offsetY * alongY;
                float across = -offsetX * alongY + offsetY * alongX;
                if (along < -1.0f || along > length + 1.0f)
                    continue;
                float share = std::clamp(along / length, 0.0f, 1.0f);
                float halfWidth = width * 0.5f * std::pow(std::max(std::sin(3.1416f * share), 0.0f), 0.7f);
                float cover = std::clamp(halfWidth - std::fabs(across) + 0.5f, 0.0f, 1.0f);
                if (cover <= 0.0f)
                    continue;
                size_t texel = static_cast<size_t>((cellY * CLUSTER_SIZE + texelY) * LEAF_SIZE + cellX * CLUSTER_SIZE + texelX) * 4;
                float vein = std::fabs(across) < 0.6f ? 1.18f : 1.0f;
                Vector3 shade = colour * ((0.8f + 0.35f * share) * vein * (0.92f + 0.16f * across / std::max(halfWidth, 1.0f)));
                const float under[3] = {texels[texel] / 255.0f, texels[texel + 1] / 255.0f, texels[texel + 2] / 255.0f};
                texels[texel] = ToByte(under[0] + (shade.x - under[0]) * cover);
                texels[texel + 1] = ToByte(under[1] + (shade.y - under[1]) * cover);
                texels[texel + 2] = ToByte(under[2] + (shade.z - under[2]) * cover);
                texels[texel + 3] = std::max(texels[texel + 3], ToByte(cover));
            }
        }
    }
}

// How many of a level's texels (RGBA bytes) pass the alpha test (0.5) when their alpha is scaled by scale.
float Coverage(const std::vector<uint8_t> &texels, float scale)
{
    size_t passing = 0;
    for (size_t texel = 3; texel < texels.size(); texel += 4) {
        if (static_cast<float>(texels[texel]) * scale > 127.5f)
            passing++;
    }
    return static_cast<float>(passing) / static_cast<float>(texels.size() / 4);
}

// The next smaller level: colours averaged by their alpha (so the leaves' edges do not darken), alphas averaged.
std::vector<uint8_t> HalveLevel(const std::vector<uint8_t> &texels, int side)
{
    int half = side / 2;
    std::vector<uint8_t> smaller(static_cast<size_t>(half * half) * 4, 0);
    for (int y = 0; y < half; y++) {
        for (int x = 0; x < half; x++) {
            float sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int corner = 0; corner < 4; corner++) {
                size_t texel = static_cast<size_t>(((2 * y + corner / 2) * side + 2 * x + corner % 2) * 4);
                float alpha = texels[texel + 3];
                for (int channel = 0; channel < 3; channel++)
                    sum[channel] += static_cast<float>(texels[texel + static_cast<size_t>(channel)]) * alpha;
                sum[3] += alpha;
            }
            size_t target = static_cast<size_t>((y * half + x) * 4);
            for (int channel = 0; channel < 3; channel++)
                smaller[target + static_cast<size_t>(channel)] = static_cast<uint8_t>(sum[3] > 0.0f ? sum[channel] / sum[3] + 0.5f : 0.0f);
            smaller[target + 3] = static_cast<uint8_t>(sum[3] / 4.0f + 0.5f);
        }
    }
    return smaller;
}

// --- Upload

// True when bytes can be had with room to spare: the title is built without exceptions, so a texture whose painting
// would run out of memory is made plain instead, rather than ending the demo.
bool Affordable(size_t bytes)
{
    constexpr size_t SPARE = 2u * 1024u * 1024u;
    return xodk::runtime::memory::GetAvailableMemoryBytes() >= bytes + SPARE;
}

GLuint Upload(const std::vector<uint8_t> &texels, int size, GLint internalFormat, GLenum format, float anisotropy)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (anisotropy > 1.0f)
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, size, size, 0, format, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// How steep the canvas's heights make its normals.
float Relief(Surface surface)
{
    switch (surface) {
    case Surface::HULL:
        return 4.0f;
    case Surface::BARK:
        return 3.0f;
    case Surface::CHROME:
        return 0.0f;
    default:
        return 6.0f;
    }
}

// A surface of one colour, flat: what a surface is when there is no memory to paint it.
SurfaceTextures PlainSurface(Vector3 tint)
{
    constexpr int PLAIN = 4;
    std::vector<uint8_t> colour(PLAIN * PLAIN * 4);
    std::vector<uint8_t> normals(PLAIN * PLAIN * 4);
    for (size_t texel = 0; texel < PLAIN * PLAIN; texel++) {
        colour[texel * 4] = ToByte(tint.x);
        colour[texel * 4 + 1] = ToByte(tint.y);
        colour[texel * 4 + 2] = ToByte(tint.z);
        colour[texel * 4 + 3] = 0;
        normals[texel * 4] = 128;
        normals[texel * 4 + 1] = 128;
        normals[texel * 4 + 2] = 255;
        normals[texel * 4 + 3] = 255;
    }
    SurfaceTextures textures;
    textures.colour = Upload(colour, PLAIN, GL_RGBA8, GL_RGBA, 1.0f);
    textures.normals = Upload(normals, PLAIN, GL_RGBA8, GL_RGBA, 1.0f);
    return textures;
}

SurfaceTexels PaintSurface(Surface surface, Vector3 tint, int size)
{
    Canvas canvas(size);
    switch (surface) {
    case Surface::OFFICE:
        PaintOffice(canvas, tint);
        break;
    case Surface::GLASS_TOWER:
        PaintGlassTower(canvas, tint);
        break;
    case Surface::BRICK:
        PaintBrick(canvas, tint);
        break;
    case Surface::CONCRETE:
        PaintConcrete(canvas, tint);
        break;
    case Surface::METAL:
        PaintMetal(canvas, tint);
        break;
    case Surface::ROOF:
        PaintRoof(canvas, tint);
        break;
    case Surface::PAVING:
        PaintPaving(canvas, tint);
        break;
    case Surface::ASPHALT:
        PaintAsphalt(canvas, tint);
        break;
    case Surface::HULL:
        PaintHull(canvas, tint);
        break;
    case Surface::BARK:
        PaintBark(canvas, tint);
        break;
    case Surface::CHROME:
        PaintChrome(canvas, tint);
        break;
    case Surface::ROAD_PAINT:
        PaintRoadPaint(canvas, tint);
        break;
    }
    std::vector<uint8_t> normals(static_cast<size_t>(size * size) * 4);
    float relief = Relief(surface);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            size_t texel = static_cast<size_t>(y * size + x);
            float left = canvas.height[static_cast<size_t>(y * size + (x + size - 1) % size)];
            float right = canvas.height[static_cast<size_t>(y * size + (x + 1) % size)];
            float below = canvas.height[static_cast<size_t>(((y + size - 1) % size) * size + x)];
            float above = canvas.height[static_cast<size_t>(((y + 1) % size) * size + x)];
            Vector3 normal = xodk::math::Normalize(Vector3{(left - right) * relief, (below - above) * relief, 1.0f});
            normals[texel * 4] = ToByte(normal.x * 0.5f + 0.5f);
            normals[texel * 4 + 1] = ToByte(normal.y * 0.5f + 0.5f);
            normals[texel * 4 + 2] = ToByte(normal.z * 0.5f + 0.5f);
            normals[texel * 4 + 3] = 255;
        }
    }
    canvas.height = std::vector<float>();
    // Hulls are seen close and at grazing angles across large faces: their plating keeps its lines there, and their
    // normals stay uncompressed; the buildings' normals are DXT1 (an eighth of the memory, the blocks' error unseen on
    // walls at a distance).
    SurfaceTexels made;
    made.size = size;
    made.hull = surface == Surface::HULL;
    made.colour = render::CompressMipmapped(std::move(canvas.colour), size, size, true);
    if (made.hull) {
        made.normalLevels.push_back(std::move(normals));
        for (int side = size; side > 1; side /= 2)
            made.normalLevels.push_back(render::HalveLevel(made.normalLevels.back(), side, side));
    } else {
        made.compressedNormals = render::CompressMipmapped(std::move(normals), size, size, false);
    }
    return made;
}

// The compressed texels as a repeating texture, with anisotropic filtering when anisotropy is over 1.
GLuint UploadRepeating(const render::CompressedTexels &texels, float anisotropy)
{
    GLuint texture = render::UploadCompressed(texels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (anisotropy > 1.0f)
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy);
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// RGBA8 mipmap levels as a repeating texture.
GLuint UploadLevels(const std::vector<std::vector<uint8_t>> &levels, int size, float anisotropy)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (anisotropy > 1.0f)
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy);
    int side = size;
    for (size_t level = 0; level < levels.size(); level++) {
        glTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), GL_RGBA8, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, levels[level].data());
        side /= 2;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// The hull detail (MakeHullDetail): fine plates and grain, scaled to average a half.
std::vector<uint8_t> PaintHullDetail()
{
    std::vector<Area> plates;
    Subdivide(Area{0, 0, SIZE, SIZE}, 64, 10, 2, 0.35f, 241u, plates);
    std::vector<float> value(static_cast<size_t>(SIZE * SIZE), 0.0f);
    for (size_t index = 0; index < plates.size(); index++) {
        const Area &plate = plates[index];
        float tone = 0.94f + 0.12f * Random(static_cast<uint32_t>(index), 0u, 242u);
        for (int y = plate.bottom; y < plate.top; y++) {
            for (int x = plate.left; x < plate.right; x++) {
                int inside = Inside(plate, x, y);
                float shade = inside == 0 ? 0.72f : (inside == 1 ? 0.93f : 1.0f);
                value[static_cast<size_t>(y * SIZE + x)] = tone * shade * (0.92f + 0.16f * Fractal(x, y, 64, 3, 243u, SIZE));
            }
        }
    }
    // Scaled so the average is a half: the combiners double it, so far away (in the smallest levels) it changes nothing.
    float sum = 0.0f;
    for (float texel : value)
        sum += texel;
    float scale = 0.5f / (sum / static_cast<float>(value.size()));
    std::vector<uint8_t> texels(value.size());
    for (size_t texel = 0; texel < value.size(); texel++)
        texels[texel] = ToByte(value[texel] * scale);
    return texels;
}

// The leaf clusters' texture: painted into one buffer of bytes, each smaller level halved from it in place.
render::CompressedTexels PaintLeafTexture()
{
    std::vector<uint8_t> texels(static_cast<size_t>(LEAF_SIZE * LEAF_SIZE) * 4, 0);
    for (int cell = 0; cell < 4; cell++)
        PaintCluster(texels, cell % 2, cell / 2, static_cast<uint32_t>(cell) + 1u);
    // The clear texels take the leaves' average colour, so filtering does not darken the leaves' edges.
    float sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (size_t texel = 0; texel < texels.size(); texel += 4) {
        for (size_t channel = 0; channel < 3; channel++)
            sum[channel] += static_cast<float>(texels[texel + channel]) * texels[texel + 3];
        sum[3] += texels[texel + 3];
    }
    for (size_t texel = 0; texel < texels.size(); texel += 4) {
        float clear = 1.0f - texels[texel + 3] / 255.0f;
        for (size_t channel = 0; channel < 3; channel++) {
            float colour = texels[texel + channel];
            texels[texel + channel] = static_cast<uint8_t>(colour + (sum[channel] / sum[3] - colour) * clear + 0.5f);
        }
    }
    std::vector<std::vector<uint8_t>> levels;
    // Each level made here, its alpha scaled so as many texels pass the alpha test as in the largest: averaged alone,
    // the leaves would thin out with distance.
    float coverage = Coverage(texels, 1.0f);
    int side = LEAF_SIZE;
    for (int level = 0; side >= 1; level++) {
        if (level == 0) {
            levels.push_back(texels);
        } else {
            float low = 0.5f;
            float high = 4.0f;
            float scale = 1.0f;
            for (int step = 0; step < 12; step++) {
                scale = (low + high) / 2.0f;
                if (Coverage(texels, scale) < coverage)
                    low = scale;
                else
                    high = scale;
            }
            std::vector<uint8_t> scaled = texels;
            for (size_t texel = 3; texel < scaled.size(); texel += 4)
                scaled[texel] = static_cast<uint8_t>(std::min(static_cast<float>(scaled[texel]) * scale + 0.5f, 255.0f));
            levels.push_back(std::move(scaled));
        }
        if (side == 1)
            break;
        texels = HalveLevel(texels, side);
        side /= 2;
    }
    return render::CompressLevels(levels, LEAF_SIZE, LEAF_SIZE, true);
}

// A texture of one texel: what a texture is when there is no memory to paint it.
GLuint PlainTexture(const uint8_t texel[4], GLint internalFormat, GLenum format)
{
    std::vector<uint8_t> texels(texel, texel + (format == GL_LUMINANCE ? 1 : 4));
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, 1, 1, 0, format, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

}  // namespace

SurfaceTexels PaintSurfaceTexels(Surface surface, Vector3 tint, int hullSize)
{
    int size = surface == Surface::HULL ? hullSize : SIZE;
    // The canvas (8 bytes a texel), the normals (4) and a level's copy while it is halved (4).
    if (!Affordable(static_cast<size_t>(size * size) * 16)) {
        xodk::debug::output::Print("surface %d: no memory, plain instead\n", static_cast<int>(surface));
        SurfaceTexels plain;
        plain.plainTint = tint;
        return plain;
    }
    return PaintSurface(surface, tint, size);
}

SurfaceTextures UploadSurface(const SurfaceTexels &texels)
{
    if (texels.size == 0)
        return PlainSurface(texels.plainTint);
    // Hulls are seen close and at grazing angles across large faces: their plating keeps its lines there, and their
    // normals stay uncompressed; the buildings' normals are DXT1 (an eighth of the memory, the blocks' error unseen on
    // walls at a distance).
    float anisotropy = texels.hull ? 4.0f : 1.0f;
    SurfaceTextures textures;
    textures.colour = UploadRepeating(texels.colour, anisotropy);
    if (texels.hull)
        textures.normals = UploadLevels(texels.normalLevels, texels.size, anisotropy);
    else
        textures.normals = UploadRepeating(texels.compressedNormals, anisotropy);
    return textures;
}

SurfaceTextures MakeSurface(Surface surface, Vector3 tint, int hullSize)
{
    return UploadSurface(PaintSurfaceTexels(surface, tint, hullSize));
}

void DeleteSurface(SurfaceTextures &textures)
{
    glDeleteTextures(1, &textures.colour);
    glDeleteTextures(1, &textures.normals);
    textures = SurfaceTextures{};
}

std::vector<uint8_t> PaintHullDetailTexels()
{
    if (!Affordable(SIZE * SIZE * 8)) {
        xodk::debug::output::Print("hull detail: no memory, plain instead\n");
        return {};
    }
    return PaintHullDetail();
}

GLuint UploadHullDetail(const std::vector<uint8_t> &texels)
{
    if (texels.empty()) {
        static const uint8_t HALF[4] = {128, 128, 128, 128};
        return PlainTexture(HALF, GL_LUMINANCE8, GL_LUMINANCE);
    }
    return Upload(texels, SIZE, GL_LUMINANCE8, GL_LUMINANCE, 1.0f);
}

GLuint MakeHullDetail()
{
    return UploadHullDetail(PaintHullDetailTexels());
}

render::CompressedTexels PaintLeafTexels()
{
    if (!Affordable(LEAF_SIZE * LEAF_SIZE * 10)) {
        xodk::debug::output::Print("leaves: no memory, plain instead\n");
        return {};
    }
    return PaintLeafTexture();
}

GLuint UploadLeafTexture(const render::CompressedTexels &texels)
{
    if (texels.levels.empty()) {
        static const uint8_t LEAF[4] = {50, 80, 25, 255};
        return PlainTexture(LEAF, GL_RGBA8, GL_RGBA);
    }
    GLuint texture = render::UploadCompressed(texels);
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

GLuint MakeLeafTexture()
{
    return UploadLeafTexture(PaintLeafTexels());
}

}  // namespace scene
